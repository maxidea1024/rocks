#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderData/RenderSparseVolumeTextureStream.h>
#include <RenderData/RenderStreamSource.h>
#include <Renderer/RenderSparseVolumeTextureTable.h>
#include <Renderer/SparseVolumeTexturePool.h>
#include <Renderer/SparseVolumeTextureStreamingSettings.h>

// sparse volume texture 스트리밍이다(Docs/Design/Renderer 48.9절 3–7 — UE
// SparseVolumeTextureStreamingManager·StreamingInstance). 장치 없는 CPU 상태 기계다: 요청을 모아
// 미리 받기·대역 제한·거르기를 하고, tile 풀 slot을 LRU로 할당해 streamable 바이트 읽기를 내며,
// 읽기가 끝난 tile을 올리기 묶음과 page table 갱신으로 낸다. RendererGpu가 그 출력을 SVT2 CS로
// 기록한다.
//
// 사용 예(렌더 lane — Renderer가 가진다):
//   streaming.Track(row);                                  // 표에 추가한 뒤
//   SparseVolumeTextureGpuUpdate initial(allocator);
//   (void)streaming.Activate(index, tileTextureTiles, initial);   // GPU 자원을 만들 때
//   streaming.Request(request);                            // packet 요청마다
//   Array<UniquePtr<SparseVolumeTextureGpuUpdate>> updates(allocator);
//   (void)streaming.Update(updates);                       // 렌더러 프레임마다 한 번
//
// 스레드: 렌더 lane 전용이다. 소스의 complete만 아무 스레드에서 온다(원자 상태와 event).
namespace rocks::render {

// tile 풀 slot 할당자다(48.9절 4 — UE FTileAllocator). slot은 묶은 tile 좌표(8|8|8)로 주고받는다.
// 잠기지 않은 slot은 (갱신 번호 << 32) + 우선순위 열쇠의 최소 heap에 있고 같은 열쇠는 slot 번호가
// 작은 것 먼저다. slot 0(null tile)은 늘 잠김이다.
class ROCKS_RENDERER_API SparseVolumeTileAllocator {
public:
    static constexpr uint32 NoSlot = NumericLimits<uint32>::Max();

    struct Allocation {
        uint32 frame = 0;
        uint32 tile = 0;
        bool locked = false;
        bool allocated = false;
    };

    explicit SparseVolumeTileAllocator(Allocator& allocator) noexcept;

    // tiles 크기 풀로 비운다(slot 0만 할당). 오류: 축 < 1 InvalidArgument, 할당 실패.
    Result<void> Init(const IntVec3& tiles) noexcept;

    // slot 하나를 준다(없으면 NoSlot). heap 맨 위 slot의 마지막 요청 갱신 + freeThreshold ≥
    // update면 없음이다. previous는 그 slot의 앞 할당이다(없었으면 allocated 거짓).
    uint32 Allocate(uint32 update, uint32 freeThreshold, uint32 frame, uint32 tile, uint32 priority,
                    bool locked, Allocation& previous) noexcept;

    // 아직 쓰는 slot의 열쇠를 갱신한다(heap에 있을 때만).
    void UpdateUsage(uint32 update, uint32 coord, uint32 priority) noexcept;

    // slot을 비우고 heap 맨 앞(열쇠 0)에 둔다.
    void Free(uint32 coord) noexcept;

    const Allocation& At(uint32 coord) const noexcept;

    uint32 AllocatedCount() const noexcept {
        return allocated_;
    }

    uint32 Capacity() const noexcept {
        return uint32(allocations_.Size());
    }

private:
    uint32 LinearOf(uint32 coord) const noexcept;
    bool Less(uint32 a, uint32 b) const noexcept;
    void Swap(uint32 a, uint32 b) noexcept;
    void SiftUp(uint32 position) noexcept;
    void SiftDown(uint32 position) noexcept;
    void HeapPush(uint32 slot, uint64 key) noexcept;
    void HeapRemove(uint32 slot) noexcept;
    void HeapUpdate(uint32 slot, uint64 key) noexcept;

    IntVec3 tiles_{1, 1, 1};
    uint32 allocated_ = 0;
    Array<Allocation> allocations_;
    Array<uint64> keys_;
    Array<uint32> heap_;
    Array<uint32> positions_;
};

// instance 요청이다(UE FStreamingInstanceRequest).
struct SparseVolumeTextureStreamingInstanceRequest {
    uint32 update = 0;
    double time = 0.0;
    float frameRate = 0.0f;
    float frame = 0.0f;
    float mip = 0.0f;
    uint8 flags = 0;
};

// 재생 맥락 하나의 창이다(48.9절 5 — UE FStreamingInstance 그대로). 미리 받기 방향·프레임
// 속도·대역을 정한다.
class ROCKS_RENDERER_API SparseVolumeTextureStreamingInstance {
public:
    // mipStreamingSizes와 settings는 이 객체보다 오래 산다.
    SparseVolumeTextureStreamingInstance(
        uint32 key, int32 frameCount, Span<const uint32> mipStreamingSizes,
        const SparseVolumeTextureStreamingSettings& settings,
        const SparseVolumeTextureStreamingInstanceRequest& request) noexcept;

    void AddRequest(const SparseVolumeTextureStreamingInstanceRequest& request) noexcept;

    // 예산(byte/s, 음수 = 제한 없음) 안에서 계속 받을 수 있는 최저 mip(실수)을 정한다.
    void ComputeLowestMipLevelInBandwidthBudget(int64 budget) noexcept;

    int64 RequestedBandwidth(bool zeroIfBlocking) const noexcept;
    bool IsFrameInWindow(float frame) const noexcept;
    // 요청 mip 크기 × percentage에 맞는 mip(실수)이다.
    float PrefetchMipLevel(float requestedMip, float percentage) const noexcept;

    uint32 Key() const noexcept {
        return key_;
    }

    uint32 Update() const noexcept {
        return update_;
    }

    float EstimatedFrameRate() const noexcept {
        return estimatedFrameRate_;
    }

    float AverageFrame() const noexcept {
        return averageFrame_;
    }

    float LowestMipLevelInBandwidthBudget() const noexcept {
        return lowestMipInBudget_;
    }

    bool IsPlayingForwards() const noexcept {
        return playForwards_;
    }

    bool IsPlayingBackwards() const noexcept {
        return playBackwards_;
    }

    // 0..frameCount 고리에서 from → to의 가장 짧은 부호 있는 거리다.
    static float ShortestWrappedDistance(float to, float from, int32 frameCount) noexcept;
    // 감김을 고려한 가중 평균이다(결과는 [0, frameCount)).
    static float WrappedWeightedAverage(float a, float weightA, float b, float weightB,
                                        int32 frameCount) noexcept;

private:
    int64 Discretize(int64 value) const noexcept;
    int64 StreamingSize(float mip) const noexcept;

    Span<const uint32> mipStreamingSizes_;
    const SparseVolumeTextureStreamingSettings* settings_;
    uint32 key_;
    int32 frameCount_;
    double previousAverageTime_ = 0.0;
    double averageTime_ = 0.0;
    double deltaTime_ = 0.0;
    uint32 update_ = 0;
    float previousAverageFrame_ = -1.0f;
    float averageFrame_ = -1.0f;
    float estimatedFrameRate_ = 0.0f;
    int32 requestsThisUpdate_ = 0;
    float lowestRequestedMip_;
    float lowestRequestedBlockingMip_;
    float lowestMipInBudget_ = 0.0f;
    bool playForwards_ = false;
    bool playBackwards_ = false;
    bool blocking_ = false;
};

// page table 갱신 dispatch 하나(프레임·mip, 갱신 word 쌍 범위)다.
struct SparseVolumePageTableDispatch {
    uint32 frame = 0;
    uint32 mip = 0;
    uint32 first = 0;
    uint32 count = 0;
};

// SVT 하나의 GPU 기록 거리다(48.9절 7). 올리기 묶음(Finish한 것)과 page table 갱신 word((좌표,
// 항목) 쌍)·dispatch 목록이다.
class ROCKS_RENDERER_API SparseVolumeTextureGpuUpdate {
public:
    explicit SparseVolumeTextureGpuUpdate(Allocator& allocator) noexcept;

    // 비우고 SVT slot index와 속성 형식을 정한다.
    void Reset(uint32 svtIndex, graphics::PixelFormat formatA,
               graphics::PixelFormat formatB) noexcept;

    // 프레임 하나의 갱신(위 mip부터 mip별로 이어진 것)을 dispatch로 나눠 더한다. 오류: 할당 실패.
    Result<void> AddPageTableUpdates(uint32 frame,
                                     Span<const SparseVolumePageTableUpdate> updates) noexcept;

    bool IsEmpty() const noexcept {
        return batch.TileCount() == 0 && dispatches.IsEmpty();
    }

    uint32 index = 0;
    SparseVolumeTileUploadBatch batch;
    Array<uint32> pageTableWords;
    Array<SparseVolumePageTableDispatch> dispatches;
};

// 스트리밍 관리자다(48.9절 3·7).
class ROCKS_RENDERER_API SparseVolumeTextureStreaming {
public:
    explicit SparseVolumeTextureStreaming(Allocator& allocator) noexcept;
    // 진행 읽기를 모두 Cancel하고 complete를 기다린 뒤 모든 소스를 놓는다(완료 event 대기).
    ~SparseVolumeTextureStreaming() noexcept;
    SparseVolumeTextureStreaming(const SparseVolumeTextureStreaming&) = delete;
    SparseVolumeTextureStreaming& operator=(const SparseVolumeTextureStreaming&) = delete;

    // 설정을 바꾼다. maxPendingRequests는 진행 읽기가 없을 때 적용한다. emptyPhysicalTileTextures가
    // 거짓 → 참으로 바뀌면 EmptyPhysicalTileTextures와 같다.
    void SetSettings(const SparseVolumeTextureStreamingSettings& settings) noexcept;

    const SparseVolumeTextureStreamingSettings& Settings() const noexcept {
        return settings_;
    }

    // 표 행을 받는다(행은 Untrack까지 산다 — slot index = row.id.slot.index). row.streamSource를
    // 넘겨 받는다(Untrack 뒤 놓는다). 오류: 그 index가 이미 있으면 AlreadyExists, 할당 실패(소스는
    // 받지 않는다 — 호출자가 놓는다).
    Result<void> Track(const RenderSparseVolumeTexture& row) noexcept;

    // 행을 놓는다. 진행 읽기를 Cancel하고, 모두 complete되면 다음 Update(또는 소멸)가 소스의
    // OnRendererReleased를 부른다. 없는 index는 무동작이다.
    void Untrack(uint32 index) noexcept;

    // tile 풀을 tiles 크기로 열고 처음 올릴 것(null tile·root tile — AllMips면 모든 tile, 그 page
    // table 갱신)을 out에 낸다(48.9절 3). 오류: 없는 index NotFound, 이미 활성 AlreadyExists,
    // slot이 모자라면 CapacityExceeded, 바이트 손상 CorruptData, 할당 실패. 실패하면 비활성
    // 그대로다.
    Result<void> Activate(uint32 index, const IntVec3& tiles,
                          SparseVolumeTextureGpuUpdate& out) noexcept;

    // GPU 자원을 놓았다: 진행 읽기를 Cancel하고 풀·상주 상태를 지운다(행·소스는 그대로). revision이
    // 지금 행과 다르면(그 index에 새 SVT가 들어왔다) 무동작이다.
    void Deactivate(uint32 index, uint64 revision) noexcept;

    bool IsActive(uint32 index) const noexcept;

    // 요청 하나를 넣는다(48.9절 2·6). 없는 id·AllMips·프레임 범위 밖은 무시, 유한하지 않은 값은
    // Warning(한 번) 뒤 무시다.
    void Request(const RenderSparseVolumeTextureRequest& request) noexcept;

    // 다음 Update가 root 밖 모든 tile을 내리고 진행 읽기를 Cancel한다(디버그 — UE
    // EmptyPhysicalTileTextures).
    void EmptyPhysicalTileTextures() noexcept;

    // 한 번의 갱신이다(48.9절 7). out은 비우고 활성 SVT마다 기록할 것이 있으면 하나씩 채운다
    // (batch는 Finish했다). 오류: 할당 실패(상태는 일관되게 남는다 — 다음 갱신이 이어 간다).
    Result<void> Update(Array<UniquePtr<SparseVolumeTextureGpuUpdate>>& out) noexcept;

    // 관찰(시험·진단)이다. 범위 밖은 0·거짓이다.
    uint32 UpdateIndex() const noexcept {
        return update_;
    }

    uint32 PendingRequestCount() const noexcept {
        return pendingCount_;
    }

    uint32 DrainingSourceCount() const noexcept {
        return uint32(draining_.Size());
    }

    uint32 TileSlot(uint32 index, uint32 frame, uint32 tile) const noexcept;
    bool IsTileStreaming(uint32 index, uint32 frame, uint32 tile) const noexcept;
    bool IsTileResident(uint32 index, uint32 frame, uint32 tile) const noexcept;
    bool IsTileFailed(uint32 index, uint32 frame, uint32 tile) const noexcept;
    uint32 InstanceCount(uint32 index) const noexcept;
    const SparseVolumeTextureStreamingInstance* InstanceAt(uint32 index,
                                                           uint32 instance) const noexcept;
    Span<const uint32> MipStreamingSizes(uint32 index) const noexcept;

private:
    struct FrameState;
    struct Entry;
    struct Slot;

    // (SVT, 프레임)마다 합친 요청이다(UE FRequestPayload).
    struct MergedRequest {
        uint32 index = 0;
        uint32 frame = 0;
        SparseVolumeTextureStreamingInstance* instance = nullptr;
        uint16 mipMask = 0;
        float lowestMipFraction = 0.0f;
        uint8 priorities[16] = {};
    };

    // 한 프레임의 연속 tile 범위다(UE FTileRange).
    struct TileRange {
        uint32 index = 0;
        uint32 frame = 0;
        uint32 tileOffset = 0;
        uint32 tileCount = 0;
        uint8 priority = 0;
    };

    Entry* FindEntry(uint32 index) const noexcept;
    void CancelSlot(Slot& slot) noexcept;
    void CancelEntrySlots(uint32 index) noexcept;
    void ResetResidency(Entry& entry) noexcept;
    void ObserveCompletions() noexcept;
    void ReleaseDrainedSources() noexcept;
    void CleanupInstances() noexcept;
    void EmptyTiles() noexcept;
    void ComputeBandwidthLimit() noexcept;
    Result<void> FilterRequests() noexcept;
    Result<void> IssueRequests() noexcept;
    uint32 DetermineReadyRequests() noexcept;
    Result<void> InstallReadyRequests(uint32 readyCount,
                                      Array<UniquePtr<SparseVolumeTextureGpuUpdate>>& out) noexcept;
    Result<void> PatchPageTables(Array<UniquePtr<SparseVolumeTextureGpuUpdate>>& out) noexcept;
    // 아직 이 읽기를 기다리는 tile을 놓는다(failed면 실패로 표시). 활성 entry(아니면 null)다.
    Entry* ReleaseRange(Slot& slot, bool failed) noexcept;
    void FailRange(Slot& slot) noexcept;
    Result<SparseVolumeTextureGpuUpdate*>
    UpdateFor(uint32 index, Array<UniquePtr<SparseVolumeTextureGpuUpdate>>& out) noexcept;
    Result<void> EnsureRing() noexcept;

    Allocator* allocator_;
    SparseVolumeTextureStreamingSettings settings_;
    Array<UniquePtr<Entry>> entries_;
    Array<UniquePtr<Slot>> slots_;
    Array<RenderStreamSource*> draining_;
    Array<MergedRequest> requests_;
    Array<SparseVolumeTextureStreamingInstance*> activeInstances_;
    Array<TileRange> ranges_;
    uint32 nextSlot_ = 0;
    uint32 pendingCount_ = 0;
    uint32 update_ = 1;
    uint32 nextActivation_ = 1;
    bool emptyRequested_ = false;
    bool invalidRequestReported_ = false;
};

} // namespace rocks::render
