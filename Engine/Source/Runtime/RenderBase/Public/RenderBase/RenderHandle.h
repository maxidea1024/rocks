#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/SlotArray.h>
#include <Graphics/DeviceTypes.h>
#include <Platform/Sync.h>
#include <Meta/LaneTransfer.h>

namespace rocks::graphics {
class Device;
} // namespace rocks::graphics

namespace rocks::render {

// 게임 lane이 예약받는 렌더 자원 handle이다(Docs/Design/RenderBase 5.4절 handle 예약, 6.2절).
// 장치 handle이 아니라 RenderBase 표의 slot+generation이며, 렌더 lane이 실제 장치 자원을 만들어 이
// handle에 잇는다. 게임 lane은 생성 요청 때 바로 이 handle을 받아 프레임 packet에 담는다.
struct RenderHandle {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const RenderHandle&) const noexcept = default;
};

// 렌더 handle이 가리키는 장치 자원 종류다.
enum class RenderResourceKind : uint8 {
    Buffer,
    Texture,
    Pipeline
};

// 렌더 handle 상태다(6.2절 장치 자원 소유자 상태).
enum class RenderResourceState : uint8 {
    // 예약됐고 렌더 lane이 아직 장치 자원을 잇지 않았다.
    Pending,
    // 장치 자원이 이어졌다.
    Ready,
    // 생성이 실패했다(완료 통지로 알린다).
    Failed,
    // Retire 요청을 받았다. 새 사용은 막히고 GPU 완료 뒤 표에서 빠진다.
    Retired
};

// 렌더 handle의 Retire를 장치 해제 대신 받는 쪽이다(Docs/Design/RenderBase 7.4절 결정 R15).
// 장치 자원을 다른 소유자(렌더 그래프 자원 풀)가 계속 가지면서 handle로 빌려줄 때 BindBuffer·
// BindTexture에 넘긴다. 그 handle의 Retire는 ReleaseRetiredResource가 장치 Retire 대신 이 sink로
// 넘긴다.
//
// 사용 예(GraphResourcePool이 export한 history 텍스처):
//   handles.BindTexture(history, texture, &pool);   // pool : RenderRetireSink
//   ... 다음 프레임들이 import로 읽는다 ...
//   lane.Retire(history);   // lease가 풀린 뒤 pool.OnRenderRetire(...) — 장치 해제가 아니라 풀
//   반납
//
// 스레드·수명: 렌더 lane(장치 소유 스레드)에서 불린다. sink는 이어 준 handle이 모두 Retire되거나
// DetachRetireSink로 떼어질 때까지 살아야 한다.
class RenderRetireSink {
public:
    // handle의 Retire가 왔다. device는 handle에 이어져 있던 장치 handle slot(kind 종류), lastUse는
    // 그 자원을 마지막으로 쓸 수 있는 제출의 완료 지점이다(기록 중이 아닐 때 부르므로 그때까지의
    // 마지막 제출). 받은 쪽이 그 장치 자원의 수명을 정한다.
    virtual void OnRenderRetire(RenderHandle handle, RenderResourceKind kind, SlotHandle device,
                                graphics::GpuFencePoint lastUse) noexcept = 0;

protected:
    ~RenderRetireSink() = default;
};

// 렌더 handle의 사용 lease다(계획 11.2절 RenderResourceLease,
// Docs/Design/RenderBase 6.2·7.4절). 렌더 그래프 import처럼 장치 자원을 기록에 쓰겠다고
// 승인받은 동안 잡는다. lease가 남은 handle을 Retire하면 새 lease는 막히고, 장치 Retire는 마지막
// lease가 풀린 뒤로 미뤄진다(그 사이 기록이 stale handle을 쓰지 않는다). GPU 사용 뒤 해제는 장치
// 내부 last-use 집계(GX7)가 맡는다.
struct RenderResourceLease {
    RenderHandle handle;
    RenderResourceKind kind = RenderResourceKind::Buffer;
    // lease를 얻을 때의 장치 handle이다(slot+generation).
    SlotHandle device;

    bool IsValid() const noexcept {
        return !handle.IsNull();
    }
};

// RenderHandle → 장치 handle 표다(5.4절 "RenderBase 표가 RenderHandle → 장치 handle을 잇는다").
// 장치 내부 slot 표는 장치 소유 스레드(렌더 lane)만 만진다. 이 표는 게임 lane의 예약과 렌더 lane의
// 연결·조회가 함께 쓰므로 잠금으로 보호한다.
//
// 사용 예:
//   // 게임 lane
//   auto texture = handles.Reserve(RenderResourceKind::Texture);
//   // 렌더 lane 작업
//   auto created = context.Device().CreateTexture(desc, pixels);
//   if (created) {
//       handles.BindTexture(texture.Value(), created.Value());
//   } else {
//       handles.MarkFailed(texture.Value(), created.Error());
//   }
//   auto bound = handles.Texture(texture.Value());   // Ready면 장치 handle
//
// 스레드: 모든 함수가 스레드 안전이다. 수명: 표는 렌더 lane과 그 모든 작업보다 오래 살아야 한다.
class ROCKS_RENDERBASE_API RenderHandleTable {
public:
    explicit RenderHandleTable(Allocator& allocator) noexcept;

    RenderHandleTable(const RenderHandleTable&) = delete;
    RenderHandleTable& operator=(const RenderHandleTable&) = delete;

    // 새 handle을 Pending으로 예약한다. 실패: 할당 실패는 그 오류다.
    Result<RenderHandle> Reserve(RenderResourceKind kind) noexcept;

    // Pending handle에 장치 자원을 잇고 Ready로 바꾼다. sink가 있으면 그 handle의 Retire는 장치
    // Retire 대신 sink로 간다(RenderRetireSink, ReleaseRetiredResource). 실패: 모르는 handle
    // StaleHandle, 종류가 다르면 TypeMismatch, Pending이 아니면 InvalidArgument(Retired면
    // ShuttingDown — 호출자가 만든 장치 자원을 바로 Retire한다).
    Result<void> BindBuffer(RenderHandle handle, graphics::BufferHandle buffer,
                            RenderRetireSink* sink = nullptr) noexcept;
    Result<void> BindTexture(RenderHandle handle, graphics::TextureHandle texture,
                             RenderRetireSink* sink = nullptr) noexcept;
    Result<void> BindPipeline(RenderHandle handle, graphics::PipelineHandle pipeline) noexcept;

    // Ready 텍스처 handle이 가리키는 장치 텍스처를 texture로 바꾸고 옛 것을 돌려준다
    // (TextureStreaming 5.6절 — mip 전송의 게시). handle 값은 그대로라 프레임 packet·머티리얼
    // 텍스처 표·UI 등록을 다시 만들지 않아도 다음 조회부터 새 텍스처를 본다. 옛 텍스처의 Retire는
    // 호출자가 한다(GPU가 다 쓴 뒤의 해제는 장치가 맡는다). 렌더 lane에서 기록 중이 아닐 때 부른다.
    // 실패(표는 바뀌지 않는다): 모르는 handle StaleHandle, 텍스처가 아니면 TypeMismatch, lease가
    // 남아 있으면 Busy(기록이 옛 텍스처를 쓰고 있다 — 다음 lane 작업에서 다시 한다),
    // Pending·Failed는 NotFound, Retired면 ShuttingDown(호출자가 새 텍스처를 Retire한다), null
    // texture이거나 Retire 대행자가 있는 handle이면 InvalidArgument(그 장치 텍스처의 소유자가 따로
    // 있다). 사용 예:
    //   auto old = handles.ExchangeTexture(handle, grown);
    //   device.Retire(old ? old.Value() : grown);
    Result<graphics::TextureHandle> ExchangeTexture(RenderHandle handle,
                                                    graphics::TextureHandle texture) noexcept;

    // Pending handle을 Failed로 바꾼다(error는 진단용으로 남는다).
    Result<void> MarkFailed(RenderHandle handle, ErrorCode error) noexcept;

    // Ready handle의 장치 자원이다. 실패: 모르는 handle StaleHandle, 종류가 다르면 TypeMismatch,
    // Pending·Failed·Retired는 NotFound(그리기는 대체 자원을 쓴다 — RB2).
    Result<graphics::BufferHandle> Buffer(RenderHandle handle) const noexcept;
    Result<graphics::TextureHandle> Texture(RenderHandle handle) const noexcept;
    Result<graphics::PipelineHandle> Pipeline(RenderHandle handle) const noexcept;

    Result<RenderResourceState> State(RenderHandle handle) const noexcept;

    // Ready handle의 lease를 얻는다(7.4절 import). 렌더 lane에서 기록에 쓰기 전에 얻고, 그 기록을
    // 마친 뒤(그래프 실행 끝) ReleaseLease로 놓는다. 실패: 모르는 handle과 Retired handle은
    // StaleHandle(Retire 뒤에는 새 lease가 없다), 종류가 다르면 TypeMismatch, Pending·Failed는
    // NotFound다.
    //
    // 사용 예:
    //   auto lease = handles.AcquireLease(texture, RenderResourceKind::Texture);
    //   if (!lease) { ... 내장 대체 자원을 쓰거나 pass를 넣지 않는다 ... }
    //   ... graphics::TextureHandle{lease.Value().device}로 기록 ...
    //   handles.ReleaseLease(lease.Value());
    Result<RenderResourceLease> AcquireLease(RenderHandle handle, RenderResourceKind kind) noexcept;

    // lease를 놓는다. 마지막 lease이고 그 사이 Retire되었으면 장치 Retire를 기다리는 목록에 넣는다
    // (TakeReleasedRetire). 이미 표에서 빠진 handle은 무시한다.
    void ReleaseLease(const RenderResourceLease& lease) noexcept;

    // handle의 lease 수다(진단·시험). 모르는 handle은 0이다.
    uint32 LeaseCount(RenderHandle handle) const noexcept;

    // Retired로 바꾸고 이어진 장치 자원(없으면 null slot)과 종류를 돌려준다. lease가 남아 있으면
    // deferred가 true이고 device는 null이다: 장치 Retire는 마지막 lease가 풀린 뒤
    // TakeReleasedRetire가 넘긴다. 실패: 모르는 handle StaleHandle, 이미 Retired면 InvalidArgument.
    struct RetiredResource {
        RenderResourceKind kind = RenderResourceKind::Buffer;
        // Ready였을 때만 null이 아니다(deferred면 null).
        SlotHandle device;
        // lease가 남아 장치 Retire를 미뤘다.
        bool deferred = false;
        // Bind 때 넘긴 Retire 대행자다(없으면 장치 Retire).
        RenderRetireSink* sink = nullptr;
    };

    Result<RetiredResource> BeginRetire(RenderHandle handle) noexcept;

    // 미룬 Retire 가운데 마지막 lease가 풀린 것 하나를 꺼낸다. 있으면 true이고 handle·retired(장치
    // handle 포함)를 채운다. 렌더 lane이 lane 작업 끝에 불러 장치 Retire를 이어 간다.
    bool TakeReleasedRetire(RenderHandle& handle, RetiredResource& retired) noexcept;

    // handle의 Retire 대행자가 sink면 떼어 낸다(그 뒤 Retire는 장치 Retire다). sink가 먼저 사라질
    // 때(예: 풀 파괴) 장치 자원의 소유를 handle에 넘긴다. 모르는 handle·다른 sink는 무시한다.
    void DetachRetireSink(RenderHandle handle, const RenderRetireSink* sink) noexcept;

    // Retired handle을 표에서 뺀다(GPU 완료 뒤). 그 뒤 handle은 stale이다.
    Result<void> Remove(RenderHandle handle) noexcept;

    // 표에 남은 handle 수다(종료 closure 확인: 0이어야 한다).
    usize Count() const noexcept;

private:
    struct Entry {
        RenderResourceKind kind = RenderResourceKind::Buffer;
        RenderResourceState state = RenderResourceState::Pending;
        ErrorCode error = ErrorCode::None;
        SlotHandle device;
        uint32 leases = 0;
        // Retire 때 lease가 남아 장치 Retire를 미뤘다(device는 아직 이어져 있다).
        bool retireDeferred = false;
        RenderRetireSink* sink = nullptr;
    };

    Result<void> Bind(RenderHandle handle, RenderResourceKind kind, SlotHandle device,
                      RenderRetireSink* sink) noexcept;
    Result<SlotHandle> Lookup(RenderHandle handle, RenderResourceKind kind) const noexcept;

    mutable platform::Mutex gate_;
    SlotArray<Entry> entries_;
    // 마지막 lease가 풀려 장치 Retire를 이어 갈 handle이다.
    Array<RenderHandle> releasedRetires_;
};

// Retire된 자원(BeginRetire·TakeReleasedRetire 결과)을 넘긴다: sink가 있으면 sink에, 없으면 장치
// Retire로 넘긴다(device가 null이면 아무것도 하지 않는다). lastUse는 device.LastSubmittedFence()다.
// 장치 소유 스레드에서 기록 중이 아닐 때 부른다. 렌더 lane이 쓰고, lane 없이 표를 쓰는 시험·도구도
// 같은 경로를 쓴다.
//
// 사용 예:
//   auto retired = handles.BeginRetire(handle);
//   if (retired && !retired.Value().deferred) {
//       ReleaseRetiredResource(device, handle, retired.Value());
//   }
ROCKS_RENDERBASE_API void
ReleaseRetiredResource(graphics::Device& device, RenderHandle handle,
                       const RenderHandleTable::RetiredResource& retired) noexcept;

} // namespace rocks::render

ROCKS_LANE_TRANSFERABLE(rocks::render::RenderHandle);
