#pragma once

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/StreamedBulk.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Platform/Sync.h>
#include <RenderData/RenderSparseVolumeTextureStream.h>

namespace rocks {

// SVT 에셋 프레임의 streamable 바이트(sidecar bulk)를 렌더러 스트리밍에 읽어 주는 소스다
// (Docs/Design/Renderer 48.9절 10 — SVT3b). 프레임마다 AssetManager::OpenStreamedBulk로 연
// StreamedBulk를 쥐고, Read를 StreamedBulk::Read로 옮긴다(읽은 byte는 덮는 sidecar 블록 해시로
// 검증된다 — 손상은 CorruptData). blocking 요청은 IO 우선순위 Critical, 나머지는 Low다.
//
// 공유 수명(계수): 만든 쪽(SparseVolumeTextureRenderCache)이 참조 하나를 쥐고, 렌더러에 간 추가
// packet마다 하나가 더해진다(Retain — 렌더러는 받은 추가마다 OnRendererReleased를 한 번 부르고 그게
// Drop이다). 마지막 Drop이 소스를 파괴한다(렌더 lane이어도 된다 — allocator는 다른 스레드 해제를
// 허용해야 한다). 렌더러가 소스를 캐시보다 오래 쥘 수 있다(호스트 종료 순서).
//
// Detach(게임 lane — 캐시 Release·Shutdown)는 StreamedBulk를 놓는다(AssetManager 파괴 전에 놓아야
// 한다 — 진행 중 Read가 그것을 쓰고 있으면 그 Read가 끝날 때 놓는다). 그 뒤 Read는 ShuttingDown
// 즉시 실패다. 진행 중 읽기는 StreamedBulk와 무관하게 끝난다(손잡이가 파일을 쥔다).
//
// 사용 예(캐시 — 게임 lane):
//   // frames[i] = {svt.frames[i].streamableMips, svt.frames[i].streamableBytes}(manager.With 밖)
//   auto source = StreamedBulkSparseVolumeTextureStreamSource::Create(allocator, manager, lease,
//                                                                     frames.View());
//   desc.streamSource = source.Value();
//   // 추가 packet을 실을 때 source->Retain(), 그 packet이 거부되면 source->Drop()
//   // 다 쓰면: source->Detach(); source->Drop();
//
// 스레드: Read·Cancel·OnRendererReleased는 렌더 lane, Create·Detach는 게임 lane(AssetManager 소유
// 스레드), Retain·Drop은 아무 스레드다. StreamedBulk callback(worker 스레드 — 제출 실패면 Read·
// Cancel 안)은 자기 읽기 기록만 정리하고 read.complete를 부른다.
class ROCKS_WORLDINTEGRATION_API StreamedBulkSparseVolumeTextureStreamSource final
    : public render::RenderSparseVolumeTextureStreamSource {
public:
    StreamedBulkSparseVolumeTextureStreamSource(
        const StreamedBulkSparseVolumeTextureStreamSource&) = delete;
    StreamedBulkSparseVolumeTextureStreamSource&
    operator=(const StreamedBulkSparseVolumeTextureStreamSource&) = delete;

    // 에셋 프레임 하나의 streamable bulk다(SparseVolumeTextureFrameData::streamableMips·
    // streamableBytes).
    struct Frame {
        BulkDataRef bulk;
        uint64 bytes = 0;
    };

    // frames(lease가 가리키는 에셋의 프레임 순)마다 streamable bulk를 열어 참조 하나로 만든다.
    // bytes가 0인 프레임은 열지 않는다(그 프레임 Read는 InvalidArgument). manager.With 밖에서
    // 부른다. 오류: OpenStreamedBulk의 오류(범위 IO 없음 Unsupported·패키지 안 bulk Unsupported
    // 등), 열린 bulk 크기가 bytes와 다름 CorruptData, 할당 실패.
    static Result<StreamedBulkSparseVolumeTextureStreamSource*>
    Create(Allocator& allocator, AssetManager& manager, const AssetLease& lease,
           Span<const Frame> frames) noexcept;

    // 렌더러 경계(48.9절 1). Read 오류(즉시 — complete 없음): Detach 뒤 ShuttingDown, 없는
    // 프레임·streamable 없는 프레임 InvalidArgument, StreamedBulk::Read 오류, 할당 실패. Cancel은
    // 제출 전이면 complete를 이 호출 안에서 부를 수 있다(worker 제출 실패 경로).
    Result<void> Read(render::RenderSparseVolumeTextureStreamRead& read,
                      bool critical) noexcept override;
    void Cancel(render::RenderSparseVolumeTextureStreamRead& read) noexcept override;
    // Drop이다(렌더러가 받은 추가 하나를 놓았다).
    void OnRendererReleased() noexcept override;

    // 참조를 하나 더한다(렌더러에 가는 추가 packet 하나).
    void Retain() noexcept;
    // 참조를 하나 놓는다. 마지막이면 소스를 파괴한다(진행 읽기가 남아 있으면 platform::Fatal —
    // 렌더러는 읽기가 모두 complete된 뒤에 놓는다).
    void Drop() noexcept;
    // StreamedBulk를 놓고 이후 Read를 막는다(두 번째 호출은 무동작).
    void Detach() noexcept;

    // 진행 중인 읽기 수와 참조 수다(시험·진단).
    uint32 PendingReads() const noexcept;
    uint32 References() const noexcept;

private:
    struct Op;

    explicit StreamedBulkSparseVolumeTextureStreamSource(Allocator& allocator) noexcept;
    ~StreamedBulkSparseVolumeTextureStreamSource() noexcept;

    static void OnBulkRead(void* context, const BulkReadResult& result) noexcept;
    // ops_에서 op를 빼 돌려준다(mutex_를 쥐고 부른다).
    UniquePtr<Op> TakeOp(const Op* op) noexcept;

    Allocator& allocator_;
    mutable platform::Mutex mutex_;
    // 프레임마다의 bulk다(Create 뒤 크기가 바뀌지 않는다 — Detach가 통째로 놓는다).
    Array<StreamedBulk> bulks_;
    // 진행 중 읽기 기록이다(callback·Cancel·Read가 정리한다).
    Array<UniquePtr<Op>> ops_;
    // bulk를 쓰는 중인 Read 수다(Detach가 그동안 놓지 않는다).
    uint32 bulkUsers_ = 0;
    bool detached_ = false;
    uint32 references_ = 1;
};

} // namespace rocks
