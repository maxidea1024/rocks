#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/SlotArray.h>
#include <Graphics/Device.h>
#include <RenderBase/RenderHandle.h>

namespace rocks::render {

// 그래프 자원 풀의 텍스처 예산(byte)과 축출 전 유지 프레임 수다. UE 렌더 타깃 풀은 3프레임 이상 안
// 쓴 것을 풀 크기가 하한(r.RenderTargetPoolMin, 400 MB)을 넘을 때 오래된 순으로 해제한다
// (RC/Private/RenderTargetPool.cpp:402–436, Core/Private/HAL/ConsoleManager.cpp:4317).
inline constexpr uint64 DefaultGraphPoolBudgetBytes = uint64{400} << 20;
inline constexpr uint32 DefaultGraphPoolRetainFrames = 3;
// 버퍼의 유지 프레임 수다. 버퍼에는 예산이 없다. UE 그래프 버퍼 풀도 30프레임을 둔다
// (RenderCore/Private/RenderGraphResourcePool.cpp:214).
inline constexpr uint32 DefaultGraphPoolBufferRetainFrames = 30;

// transient heap 캐시의 기본값이다(RenderBase 8절 GX12·RG5, UE 5.8과 같다): heap 최소 크기 128 MiB
// (RHICore/Private/RHICoreTransientResourceAllocator.cpp:20, 524), 쓰지 않은 heap은 16 프레임 뒤
// 놓는다(:41, 528), placed 자원 캐시는 32 프레임 뒤
// 놓는다(RHICoreTransientResourceAllocator.h:159).
inline constexpr uint64 DefaultTransientHeapBytes = uint64{128} << 20;
inline constexpr uint32 DefaultTransientHeapRetainFrames = 16;
inline constexpr uint32 DefaultPlacedRetainFrames = 32;

// 그래프 버퍼의 크기를 올리는 단위다(64 KiB). UE도 그래프 버퍼를 이 단위로 올려 풀에서 찾는다
// (RenderCore/Private/RenderGraphResourcePool.cpp:32, RenderGraphBuilder.cpp:3192).
inline constexpr uint64 GraphBufferPageBytes = uint64{64} << 10;

// 풀의 사용량을 로그에 적는 간격(프레임 수)이다.
inline constexpr uint32 GraphPoolReportFrames = 60;

struct GraphResourcePoolConfig {
    // 풀이 가진 텍스처(쓰는 중·export·반납 대기 포함)의 byte 합이 이 값을 넘을 때만 텍스처를
    // 축출한다.
    uint64 budgetBytes = DefaultGraphPoolBudgetBytes;
    // 텍스처를 마지막으로 쓴 뒤 이 프레임 수가 지나야 축출 후보다(경과 프레임만으로는 축출하지
    // 않는다: 마지막 사용 fence 완료도 필요하다, 계획 8.2절).
    uint32 retainFrames = DefaultGraphPoolRetainFrames;
    // 버퍼는 이 프레임 수를 쓰지 않으면 예산과 상관없이 축출한다(fence 완료도 필요하다).
    uint32 bufferRetainFrames = DefaultGraphPoolBufferRetainFrames;
    // transient heap 하나의 최소 크기다(자원 하나가 더 크면 그 크기로 만든다).
    uint64 transientHeapBytes = DefaultTransientHeapBytes;
    // 쓰지 않은 transient heap과 placed 자원을 놓기까지의 프레임 수다(마지막 사용 fence 완료도
    // 필요하다).
    uint32 transientHeapRetainFrames = DefaultTransientHeapRetainFrames;
    uint32 placedRetainFrames = DefaultPlacedRetainFrames;
    // MakeRenderGraphDesc가 만드는 그래프의 transient aliasing이다(RenderGraphDesc::
    // transientAliasing). 실행 중에는 SetTransientAliasing으로 바꾼다.
    bool transientAliasing = true;
};

struct GraphPoolStats {
    // 풀이 가진 자원 수(아래 상태 모두 포함)와 그 가운데 그래프가 쓰는 중인 수, export 소유자가
    // 가진 수, Retire 뒤 마지막 사용 fence를 기다리는 수다.
    usize resources = 0;
    usize inUse = 0;
    usize exported = 0;
    usize returning = 0;
    // 풀이 가진 자원의 byte 합(추정)이다.
    uint64 bytes = 0;
    // 누적 계수: 장치 생성, 쓰지 않던 자원을 다시 준 수, 축출, export, export 자원이 반납되어 다시
    // 쓸 수 있게 된 수다.
    uint64 created = 0;
    uint64 reused = 0;
    uint64 evicted = 0;
    uint64 exports = 0;
    uint64 returned = 0;
    // transient heap 캐시(RG5): heap 수와 byte 합, placed 자원 수, 누적 heap·placed 생성 수다.
    usize transientHeaps = 0;
    uint64 transientHeapBytes = 0;
    usize placedResources = 0;
    uint64 transientHeapsCreated = 0;
    uint64 placedCreated = 0;
};

// 풀 자원 하나를 가리키는 표다(그래프가 쓰는 동안만 유효).
struct GraphPoolEntry {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }
};

// 그래프 자원 풀이다(UE FRenderTargetPool·FRDGBufferPool 대응, 7.4절). 같은 desc의 장치 자원을
// 프레임 사이에 다시 쓴다. 렌더러(렌더 lane 쪽 처리기)가 하나를 가지고 매 프레임 그래프에 넘긴다.
//
// 사용 예(렌더 lane):
//   GraphResourcePool pool(allocator, device);              // 렌더러 수명
//   ... 프레임마다 RenderGraph(desc{.pool = &pool, ...})가 Acquire·Release·Export·Evict를 부른다
//   ...
//   ... export한 history handle은 소유자가 lane.Retire로 놓는다(풀 반납) ...
//   device.WaitIdle(); pool.Clear();                         // 종료(OnLaneStop)
//
// 자원 상태: 쓰지 않음 → (Acquire) 쓰는 중 → (Release) 쓰지 않음, 또는 쓰는 중 → (Export) export →
// (handle Retire) 반납 대기 → (마지막 사용 fence 완료) 쓰지 않음.
//
// 규칙:
// - 키는 desc다: 텍스처는 크기·형식(PixelFormat)·용도·mip 수와 샘플러, 버퍼는 크기·용도·stride.
//   샘플러는 지금 장치가 텍스처 desc의 샘플러로 묶으므로 키에 넣는다(결정 R12의 바인딩 때 샘플러
//   지정이 들어오면 뺀다). desc가 넓어지면(GX2: 차원·array·샘플 수) 키 비교 함수 하나만 고친다.
//   그래프는 버퍼의 크기를 PooledBufferDesc로 올려 넘긴다. 그래서 프레임마다 크기가 조금씩 바뀌는
//   버퍼(보이는 인스턴스 목록 등)도 다시 쓴다.
// - 풀 byte 합은 PixelFormatInfo 기준 mip 사슬 크기(TextureDataBytes, 장치 정렬 제외)의 추정이다.
// - 같은 그래프 안의 재사용(수명이 겹치지 않는 같은 desc 자원)은 그래프가 실행 전에 정한다(RG2,
//   그래프 쪽 계획). 풀은 그래프가 끝날 때 Release한 자원을 다음 그래프에 준다. 단일 graphics
//   queue에서는 GPU가 제출 순서대로 실행하므로 이전 프레임의 GPU 완료를 기다리지 않고 다시 써도
//   된다.
// - export(결정 R15): Export는 쓰는 중인 자원을 렌더 handle에 잇고 그 handle의 Retire 대행자가
//   된다(RenderRetireSink). 자원은 풀 소속 그대로이고 byte 합에 든다. 그 handle의 Retire(렌더 lane
//   Retire, lease가 남았으면 마지막 lease가 풀린 뒤)는 장치 해제가 아니라 반납이다: 마지막 사용
//   fence가 GPU에서 끝난 뒤에야 쓰지 않음으로 돌아가 같은 desc의 다음 Acquire가 다시 쓴다. 그래서
//   history를 매 프레임 만들고 놓아도 정상 상태에서는 장치 생성 없이 2–3개가 돈다.
// - 축출(Evict): 쓰지 않음이고, 마지막 사용 fence가 GPU에서 끝났고, 유지 프레임 수 동안 쓰이지 않은
//   자원을 장치 Retire한다. 텍스처는 텍스처의 byte 합이 예산을 넘는 동안만 오래된 순으로 놓고,
//   버퍼는 예산과 상관없이 모두 놓는다. fence가 끝나기 전에는 축출하지 않는다. 축출 규칙은 반납
//   뒤부터 적용된다.
//
// 스레드: 장치 소유 스레드(렌더 lane) 전용이다(OnRenderRetire도 렌더 lane이 부른다). 수명: 장치보다
// 먼저 파괴한다. 파괴는 export 중인 자원의 소유를 그 handle에 넘기고(DetachRetireSink, 그 뒤
// handle의 Retire는 장치 Retire다) 나머지를 모두 장치 Retire로 넘긴다(장치가 마지막 사용 fence 뒤에
// 해제한다). export에 쓴 RenderHandleTable은 풀보다 오래 살아야 한다.
class ROCKS_RENDERGRAPH_API GraphResourcePool final : public RenderRetireSink {
public:
    GraphResourcePool(Allocator& allocator, graphics::Device& device,
                      const GraphResourcePoolConfig& config = {}) noexcept;
    ~GraphResourcePool() noexcept;

    GraphResourcePool(const GraphResourcePool&) = delete;
    GraphResourcePool& operator=(const GraphResourcePool&) = delete;

    struct Acquired {
        GraphPoolEntry entry;
        // 장치 handle의 slot이다(텍스처면 graphics::TextureHandle, 버퍼면 graphics::BufferHandle).
        SlotHandle device;
        bool reused = false;
    };

    // 쓰지 않는 같은 키의 자원을 주거나 새로 만든다. 반납 대기 가운데 fence가 끝난 것을 먼저
    // 거둔다(CollectReturned).
    // - RenderTarget 텍스처: pixels는 비어 있어야 한다(내용은 GPU가 채운다).
    // - Sampled 텍스처: pixels는 mip 0부터 빈틈 없는 초기 데이터(TextureDataBytes 크기, TextureDesc
    // 배치)이며, 새로 만들면
    //   생성 초기 데이터로, 다시 주면 mip마다 장치 UpdateTexture로 그 내용을 채운다(그래프 안
    //   업로드).
    // - 버퍼: 새로 만들면 0으로 채운다. 다시 준 버퍼의 내용은 이전 사용의 것이다.
    // 실패: 잘못된 desc·pixels 크기 InvalidArgument, 깊이 텍스처 Unsupported(GX2 텍스처 단계), 장치
    // 생성·갱신 실패는 그 오류다.
    Result<Acquired> AcquireTexture(const graphics::TextureDesc& desc,
                                    Span<const uint8> pixels = {}) noexcept;
    Result<Acquired> AcquireBuffer(const graphics::BufferDesc& desc) noexcept;

    // 그래프가 다 쓴 자원을 돌려준다. lastUse는 그 자원을 마지막으로 쓴 제출의 완료 지점이고
    // frame은 그 프레임 번호다.
    void Release(GraphPoolEntry entry, graphics::GpuFencePoint lastUse, uint64 frame) noexcept;

    // 쓰는 중인 자원을 Pending 렌더 handle에 잇고 export 상태로 둔다(결정 R15). 이 풀이 그 handle의
    // Retire 대행자가 된다. 실패: 모르는·쓰는 중이 아닌 항목 StaleHandle, handle 잇기 실패는 그
    // 오류다(항목은 쓰는 중 그대로이므로 호출자가 Release한다).
    Result<void> Export(GraphPoolEntry entry, RenderHandleTable& handles,
                        RenderHandle handle) noexcept;

    // 반납 대기 가운데 마지막 사용 fence가 GPU에서 끝난 것을 쓰지 않음으로 돌리고 그 수를
    // 돌려준다. Acquire·Evict가 먼저 부른다.
    usize CollectReturned() noexcept;

    // 위 축출 규칙으로 자원을 장치 Retire하고 그 수를 돌려준다. frame은 지금 프레임 번호다.
    usize Evict(uint64 frame) noexcept;

    // 쓰지 않는·반납 대기 자원을 모두 장치 Retire한다(종료·장치 재생성). 쓰는 중·export 자원은
    // 남긴다.
    void Clear() noexcept;

    GraphPoolStats Stats() const noexcept;

    const GraphResourcePoolConfig& Config() const noexcept {
        return config_;
    }

    // 다음에 만드는 그래프부터 transient aliasing을 켜거나 끈다. 끄면 쓰지 않는 heap은 보관 프레임
    // 수가 지난 뒤 놓는다.
    void SetTransientAliasing(bool enabled) noexcept {
        config_.transientAliasing = enabled;
    }

    // --- transient heap 캐시(RenderBase 8절 GX12·RG5) ---

    // 그래프가 쓸 kind heap을 준다: 쓰는 중이 아니고 compute 마지막 사용이 GPU에서 끝났으며
    // minBytes 이상인 heap 가운데 가장 작은 것, 없으면 max(minBytes, transientHeapBytes) 크기로
    // 새로 만든다. graphics 마지막 사용은 asyncUse(그래프가 heap의 자원을 async compute에서도 씀)일
    // 때만 기다린다. 같은 graphics queue의 순서는 자원의 획득 전이가 맞춘다. 돌려준 번호는
    // ReleaseTransientHeap까지 그 그래프 것이다. 실패: 장치 생성 실패는 그 오류다.
    Result<uint32> AcquireTransientHeap(graphics::TransientHeapKind kind, uint64 minBytes,
                                        bool asyncUse, uint64 frame) noexcept;

    // heap의 offset에 desc 자원을 준다(같은 heap·offset·desc의 placed 자원이 캐시에 있으면 그것,
    // 없으면 장치에서 만든다). 실패: 모르는 heap StaleHandle, 장치 생성 실패는 그 오류다.
    Result<graphics::TextureHandle> PlacedTexture(uint32 heap, uint64 offset,
                                                  const graphics::TextureDesc& desc,
                                                  uint64 frame) noexcept;
    Result<graphics::BufferHandle> PlacedBuffer(uint32 heap, uint64 offset,
                                                const graphics::BufferDesc& desc,
                                                uint64 frame) noexcept;

    // 그래프가 다 쓴 heap을 돌려준다. graphicsUse·computeUse는 그 heap을 마지막으로 쓴 두 queue의
    // 제출 지점이다. async compute가 heap의 자원을 쓰지 않았으면 computeUse는 null이다(제출만 된
    // 지점을 주면 다음 그래프가 heap을 새로 만든다).
    void ReleaseTransientHeap(uint32 heap, graphics::GpuFencePoint graphicsUse,
                              graphics::GpuFencePoint computeUse, uint64 frame) noexcept;

    // 그래프가 풀에서 찾는 버퍼 desc다. 크기를 GraphBufferPageBytes의 배수로 올리고, 구조화 버퍼는
    // 그 안에 드는 원소 수로 다시 맞춘다. 상수 버퍼(장치가 크기를 제한한다)와 가속 구조, 규칙에
    // 어긋난 desc(장치가 거절한다)는 그대로 돌려준다.
    //
    // 사용 예:
    //   desc.size = 70'000;                                    // 이 프레임에 쓰는 크기
    //   PooledBufferDesc(desc).size;                           // 131'072
    static graphics::BufferDesc PooledBufferDesc(const graphics::BufferDesc& desc) noexcept;

    // 두 desc가 같은 풀 키인지다(그래프가 같은 그래프 안 재사용을 정할 때도 쓴다).
    static bool SameTextureKey(const graphics::TextureDesc& left,
                               const graphics::TextureDesc& right) noexcept;
    static bool SameBufferKey(const graphics::BufferDesc& left,
                              const graphics::BufferDesc& right) noexcept;

    // export한 handle의 Retire다(RenderRetireSink, ReleaseRetiredResource가 렌더 lane에서 부른다).
    // 그 자원을 반납 대기로 두고 lastUse가 끝나면 쓰지 않음으로 돌린다. 이 풀이 export하지 않은
    // handle이면 장치 Retire로 넘긴다(새지 않게).
    void OnRenderRetire(RenderHandle handle, RenderResourceKind kind, SlotHandle device,
                        graphics::GpuFencePoint lastUse) noexcept override;

private:
    // GraphPoolReportFrames마다 그동안의 생성·재사용과 업로드 ring의 사용을 적는다. 프레임마다 하나
    // 이상 새로 만들었으면 Info, 아니면 Debug다.
    void ReportUse() noexcept;

    // 풀 키다. 텍스처는 desc 전체(샘플러 포함), 버퍼는 크기·용도·stride다.
    struct Key {
        bool texture = true;
        graphics::TextureDesc textureDesc;
        graphics::BufferDesc bufferDesc;
    };

    enum class EntryState : uint8 {
        Free,
        InUse,
        Exported,
        Returning
    };

    struct Entry {
        Key key;
        SlotHandle device;
        uint64 bytes = 0;
        uint64 lastFrame = 0;
        graphics::GpuFencePoint lastUse;
        EntryState state = EntryState::Free;
        // export 상태의 handle과 그 표다.
        RenderHandleTable* handles = nullptr;
        RenderHandle handle;
    };

    struct TransientHeapEntry {
        graphics::TransientHeapHandle handle;
        graphics::TransientHeapKind kind = graphics::TransientHeapKind::Buffers;
        uint64 bytes = 0;
        uint64 lastFrame = 0;
        graphics::GpuFencePoint graphicsUse;
        graphics::GpuFencePoint computeUse;
        bool inUse = false;
        bool live = false;
    };

    struct PlacedEntry {
        uint32 heap = 0;
        uint64 offset = 0;
        Key key;
        SlotHandle device;
        uint64 lastFrame = 0;
        bool live = false;
        // 지금 그래프가 쓰는 중이다(그래프 하나 안에서 같은 객체를 두 자원에 주지 않는다).
        bool inUse = false;
    };

    // point의 제출이 GPU에서 끝났는지다(null은 쓴 적이 없으므로 참).
    bool UseComplete(graphics::GpuFencePoint point) const noexcept;
    // heap의 두 queue 마지막 사용이 GPU에서 끝났는지다.
    bool TransientHeapIdle(const TransientHeapEntry& heap) const noexcept;
    // 쓰지 않는 오래된 heap·placed 자원을 놓는다(Evict가 부른다).
    void EvictTransient(uint64 frame) noexcept;
    void RetirePlaced(PlacedEntry& entry) noexcept;
    Result<SlotHandle> Placed(uint32 heap, uint64 offset, const Key& key, uint64 frame) noexcept;

    static bool SameKey(const Key& left, const Key& right) noexcept;
    Result<Acquired> Acquire(const Key& key, Span<const uint8> pixels) noexcept;
    Result<void> FillTexture(const Entry& entry, Span<const uint8> pixels) noexcept;
    void RetireEntry(const Entry& entry) noexcept;
    // 자원 하나를 만들거나 축출했음을 Debug 로그로 남긴다. 무엇이 매번 다시 만들어지는지 찾을 때
    // 켠다.
    static void LogChange(StringView change, const Key& key, uint64 unusedFrames) noexcept;

    Allocator& allocator_;
    graphics::Device& device_;
    GraphResourcePoolConfig config_;
    SlotArray<Entry> entries_;
    Array<TransientHeapEntry> transientHeaps_;
    Array<PlacedEntry> placed_;
    uint64 transientHeapsCreated_ = 0;
    uint64 placedCreated_ = 0;
    uint64 bytes_ = 0;
    // 그 가운데 텍스처의 몫이다.
    uint64 textureBytes_ = 0;
    // 마지막으로 본 프레임 번호다(반납 대기 자원의 나이).
    uint64 frame_ = 0;
    uint64 created_ = 0;
    uint64 reused_ = 0;
    uint64 evicted_ = 0;
    uint64 exports_ = 0;
    uint64 returned_ = 0;
    // 마지막으로 적은 뒤의 프레임 수와, 그때의 누적 계수다(ReportUse).
    uint32 reportFrames_ = 0;
    uint64 reportedCreated_ = 0;
    uint64 reportedReused_ = 0;
    uint64 reportedDedicatedUploads_ = 0;
    uint64 reportedRingWraps_ = 0;
};

} // namespace rocks::render
