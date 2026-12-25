#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/MemorySparseVolumeTextureStreamSource.h>
#include <Renderer/RenderSparseVolumeTextureTable.h>
#include <Renderer/SparseVolumeTexturePool.h>
#include <Renderer/SparseVolumeTextureStreaming.h>
#include <TestSupport/Test.h>

#include <string.h>

// SVT3a 시험이다(Docs/Design/Renderer 48.9절 11): tile 할당자(순서·null slot·잠금·LRU·같은 갱신
// 재사용 금지·Free·가득 참), instance(감김 거리·평균·프레임 속도·창·미리 받기 mip·대역),
// 관리자(읽기 내기 → 설치 → page table, blocking, FIFO 준비, 쫓아내기와 부모 page, 범위 전체
// 쫓아내기의 Cancel, CorruptData·IO 오류 재시도, 제거 중 진행 읽기, 비우기, 소멸). 가짜 소스는
// complete를 시험이 명시로 낸다(sleep 없음).
using namespace rocks;
using namespace rocks::render;

using graphics::PackSparseVolumePageCoord;
using graphics::PackSparseVolumeTileCoord;
using graphics::PixelFormat;
using graphics::SparseVolumeNoParent;
using graphics::SparseVolumeOccupancyBytesPerPaddedTile;

namespace rocks::sparse_volume_texture_streaming_tests_file {

constexpr uint32 StreamingOccupancyBytes = SparseVolumeOccupancyBytesPerPaddedTile;

// 2 mip 프레임이다. mip 1은 root page 0(tile 0), mip 0은 page 1·2(tile 1·2, 부모 0)다. R8 tile은
// occupancy 뒤에 voxel을 둔다(tile 0: 3개, tile 1: 2개, tile 2: 0개).
struct FrameArrays {
    uint32 pageCoords[3] = {PackSparseVolumePageCoord(IntVec3(0, 0, 0)),
                            PackSparseVolumePageCoord(IntVec3(0, 0, 0)),
                            PackSparseVolumePageCoord(IntVec3(1, 0, 0))};
    uint32 tileIndices[3] = {0, 1, 2};
    uint32 parentIndices[3] = {SparseVolumeNoParent, 0, 0};
    uint32 tileDataOffsets[4] = {0, StreamingOccupancyBytes + 3, 2 * StreamingOccupancyBytes + 5,
                                 3 * StreamingOccupancyBytes + 5};
    uint16 voxelCountsA[3] = {3, 2, 0};
};

constexpr uint32 RootBytes = StreamingOccupancyBytes + 3;
constexpr uint32 StreamableBytes = 2 * StreamingOccupancyBytes + 2;

void StreamingFillPattern(uint8* bytes, usize size, uint32 seed) noexcept {
    for (usize index = 0; index < size; ++index) {
        bytes[index] = uint8((index * 7u + seed) & 0xFFu);
    }
}

// 읽기를 쌓아 두고 시험이 complete를 낸다.
class FakeStreamSource final : public RenderSparseVolumeTextureStreamSource {
public:
    explicit FakeStreamSource(Allocator& allocator) noexcept
        : pending(allocator), cancelled(allocator) {
    }

    Result<void> Read(RenderSparseVolumeTextureStreamRead& read, bool critical) noexcept override {
        ++readCount;
        criticalCount += critical ? 1u : 0u;
        if (failStart) {
            return Result<void>::Failure(ErrorCode::IoError);
        }

        (void)pending.TryPushBack(&read);
        return Result<void>::Success();
    }

    void Cancel(RenderSparseVolumeTextureStreamRead& read) noexcept override {
        (void)cancelled.TryPushBack(&read);
    }

    void OnRendererReleased() noexcept override {
        ++releaseCount;
    }

    // which번째 진행 읽기를 error로 끝낸다(None이면 frames 바이트를 복사한다).
    void Complete(usize which, ErrorCode error) noexcept {
        RenderSparseVolumeTextureStreamRead& read = *pending[which];
        if (error == ErrorCode::None) {
            const Span<const uint8> source = frames[read.frame];
            memcpy(read.destination.Data(), source.Data() + read.offset, read.destination.Size());
        }

        (void)pending.TryRemoveAt(which);
        read.complete(read, error);
    }

    bool WasCancelled(const RenderSparseVolumeTextureStreamRead* read) const noexcept {
        for (const RenderSparseVolumeTextureStreamRead* cancel : cancelled) {
            if (cancel == read) {
                return true;
            }
        }

        return false;
    }

    Array<RenderSparseVolumeTextureStreamRead*> pending;
    Array<RenderSparseVolumeTextureStreamRead*> cancelled;
    Span<const uint8> frames[2];
    uint32 readCount = 0;
    uint32 criticalCount = 0;
    uint32 releaseCount = 0;
    bool failStart = false;
};

// 프레임 frameCount개(같은 배열·바이트)의 RootOnly SVT를 표에 넣고 관리자에 Track한다. 소스와
// 표는 관리자보다 오래 산다(관리자 소멸이 소스를 놓는다).
struct Fixture {
    explicit Fixture(uint32 frameCount = 1, uint32 tilesX = 5) noexcept
        : source(allocator), table(allocator), streaming(allocator), tiles(int32(tilesX), 1, 1) {
        StreamingFillPattern(root, sizeof(root), 1);
        StreamingFillPattern(streamable, sizeof(streamable), 2);
        source.frames[0] = Span<const uint8>(streamable, StreamableBytes);
        source.frames[1] = Span<const uint8>(streamable, StreamableBytes);
        for (uint32 frame = 0; frame < 2; ++frame) {
            RenderSparseVolumeTextureFrameDesc& desc = frameDescs[frame];
            desc.pageTableResolution = IntVec3(2, 1, 1);
            desc.mips = mips;
            desc.pageCoords = arrays.pageCoords;
            desc.tileIndices = arrays.tileIndices;
            desc.parentIndices = arrays.parentIndices;
            desc.tileDataOffsets = arrays.tileDataOffsets;
            desc.voxelCountsA = arrays.voxelCountsA;
            desc.firstStreamingTile = 1;
            desc.rootData = root;
            desc.streamableBytes = StreamableBytes;
        }

        svtDesc.volumeResolution = IntVec3(32, 16, 16);
        svtDesc.formatA = PixelFormat::R8Unorm;
        svtDesc.frames = Span<const RenderSparseVolumeTextureFrameDesc>(frameDescs, frameCount);
        svtDesc.streamSource = &source;
        // 미리 받기 없음(기본 시험은 요청한 프레임만 — 미리 받기는 따로 본다).
        svtDesc.prefetchFrameCount = 0;
    }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;

    bool AddAndActivate(SparseVolumeTextureGpuUpdate& initial) noexcept {
        if (!table.Add(id, svtDesc)) {
            return false;
        }

        if (!streaming.Track(*table.Find(id))) {
            return false;
        }

        return bool(streaming.Activate(id.slot.index, tiles, initial));
    }

    void Request(float frame, float mip, uint8 flags = 0, uint32 key = 1,
                 double time = 0.0) noexcept {
        RenderSparseVolumeTextureRequest request;
        request.id = id;
        request.instanceKey = key;
        request.frame = frame;
        request.mip = mip;
        request.time = time;
        request.flags = flags;
        streaming.Request(request);
    }

    bool Update() noexcept {
        return bool(streaming.Update(out));
    }

    SystemAllocator allocator;
    FakeStreamSource source;
    RenderSparseVolumeTextureTable table;
    SparseVolumeTextureStreaming streaming;
    IntVec3 tiles;
    FrameArrays arrays;
    RenderSparseVolumeMipPages mips[2] = {{1, 2}, {0, 1}};
    uint8 root[RootBytes] = {};
    uint8 streamable[StreamableBytes] = {};
    RenderSparseVolumeTextureFrameDesc frameDescs[2];
    RenderSparseVolumeTextureDesc svtDesc;
    RenderSparseVolumeTextureId id{SlotHandle{1, 1}};
    Array<UniquePtr<SparseVolumeTextureGpuUpdate>> out{allocator};
};

uint32 Slot(int32 x) noexcept {
    return PackSparseVolumeTileCoord(IntVec3(x, 0, 0));
}

uint32 RootEntry(int32 slotX) noexcept {
    return Slot(slotX) | (1u << SparseVolumePageEntryMipShift);
}

const uint32 Page0 = PackSparseVolumePageCoord(IntVec3(0, 0, 0));
const uint32 Page1 = PackSparseVolumePageCoord(IntVec3(1, 0, 0));

SparseVolumeTextureStreamingSettings GranularitySettings() noexcept {
    SparseVolumeTextureStreamingSettings settings;
    settings.requestSizeGranularity = 1;
    return settings;
}

SparseVolumeTextureStreamingInstanceRequest InstanceRequest(uint32 update, double time, float frame,
                                                            float mip, uint8 flags = 0,
                                                            float frameRate = 0.0f) noexcept {
    SparseVolumeTextureStreamingInstanceRequest request;
    request.update = update;
    request.time = time;
    request.frame = frame;
    request.mip = mip;
    request.flags = flags;
    request.frameRate = frameRate;
    return request;
}

} // namespace rocks::sparse_volume_texture_streaming_tests_file

using namespace rocks::sparse_volume_texture_streaming_tests_file;

// 초기 순서는 slot 번호 순이고 slot 0은 잠긴 null이다. 같은 갱신에 쓴 slot은 다시 주지 않고,
// 오래된 갱신 먼저·같은 갱신이면 우선순위가 낮은(아래 mip) 것 먼저 쫓아낸다. Free는 맨 앞이다.
TEST(SparseVolumeTextureStreaming_TileAllocator) {
    SystemAllocator allocator;
    SparseVolumeTileAllocator tiles(allocator);
    CHECK(tiles.Init(IntVec3(0, 1, 1)).Error() == ErrorCode::InvalidArgument);
    REQUIRE(tiles.Init(IntVec3(4, 1, 1)));
    CHECK(tiles.Capacity() == 4);
    CHECK(tiles.AllocatedCount() == 1);
    CHECK(tiles.At(Slot(0)).locked);

    SparseVolumeTileAllocator::Allocation previous;
    CHECK(tiles.Allocate(1, 0, 0, 1, 5, false, previous) == Slot(1));
    CHECK(!previous.allocated);
    CHECK(tiles.Allocate(1, 0, 0, 2, 3, false, previous) == Slot(2));
    CHECK(tiles.Allocate(1, 0, 0, 3, 7, false, previous) == Slot(3));
    CHECK(tiles.AllocatedCount() == 4);
    // 모두 이번 갱신에 썼다.
    CHECK(tiles.Allocate(1, 0, 0, 4, 1, false, previous) == SparseVolumeTileAllocator::NoSlot);

    // 같은 갱신이면 우선순위가 가장 낮은 slot 2가 쫓겨난다.
    CHECK(tiles.Allocate(2, 0, 1, 4, 9, false, previous) == Slot(2));
    CHECK(previous.allocated && previous.frame == 0 && previous.tile == 2);
    CHECK(tiles.At(Slot(2)).frame == 1 && tiles.At(Slot(2)).tile == 4);

    // slot 1을 갱신 2에 썼다고 알리면 갱신 1의 slot 3이 먼저다.
    tiles.UpdateUsage(2, Slot(1), 5);
    CHECK(tiles.Allocate(3, 0, 1, 5, 1, false, previous) == Slot(3));
    CHECK(previous.tile == 3);

    // Free한 slot은 맨 앞이고 앞 할당이 없다.
    tiles.Free(Slot(1));
    CHECK(tiles.AllocatedCount() == 3);
    CHECK(!tiles.At(Slot(1)).allocated);
    CHECK(tiles.Allocate(3, 0, 2, 0, 1, true, previous) == Slot(1));
    CHECK(!previous.allocated);
    CHECK(tiles.At(Slot(1)).locked);

    // null tile은 놓지 않는다. 잠긴 slot을 놓으면 다시 heap에 들어간다.
    tiles.Free(Slot(0));
    CHECK(tiles.At(Slot(0)).allocated);
    tiles.Free(Slot(1));
    CHECK(tiles.Allocate(4, 0, 3, 0, 1, false, previous) == Slot(1));

    // 모두 잠기면 없다.
    SparseVolumeTileAllocator locked(allocator);
    REQUIRE(locked.Init(IntVec3(2, 1, 1)));
    CHECK(locked.Allocate(1, 0, 0, 0, 0, true, previous) == Slot(1));
    CHECK(locked.Allocate(9, 0, 0, 1, 0, true, previous) == SparseVolumeTileAllocator::NoSlot);
}

// 감김 거리·평균은 짧은 쪽으로, 프레임 속도는 |평균 이동| ÷ 게임 시각 차다.
TEST(SparseVolumeTextureStreaming_InstanceWindow) {
    using Instance = SparseVolumeTextureStreamingInstance;
    CHECK(Instance::ShortestWrappedDistance(3.0f, 1.0f, 10) == 2.0f);
    CHECK(Instance::ShortestWrappedDistance(9.0f, 1.0f, 10) == -2.0f);
    CHECK(Instance::ShortestWrappedDistance(1.0f, 9.0f, 10) == 2.0f);
    CHECK(Instance::WrappedWeightedAverage(9.0f, 1.0f, 1.0f, 1.0f, 10) == 0.0f);
    CHECK(Instance::WrappedWeightedAverage(2.0f, 1.0f, 4.0f, 3.0f, 10) == 3.5f);

    const uint32 sizes[3] = {1000, 400, 0};
    const SparseVolumeTextureStreamingSettings settings = GranularitySettings();
    Instance instance(7, 30, sizes, settings, InstanceRequest(1, 0.0, 0.0f, 0.0f));
    CHECK(instance.Key() == 7);
    CHECK(instance.IsPlayingForwards() && !instance.IsPlayingBackwards());
    CHECK(instance.EstimatedFrameRate() == 0.0f);

    // 다음 갱신: 0.5초에 프레임 2 → 초당 4프레임, 정방향.
    instance.AddRequest(InstanceRequest(2, 0.5, 2.0f, 0.0f));
    CHECK(instance.Update() == 2);
    CHECK(instance.AverageFrame() == 2.0f);
    CHECK(instance.EstimatedFrameRate() == 4.0f);
    CHECK(instance.IsPlayingForwards() && !instance.IsPlayingBackwards());
    // 창은 평균에서 instance_window_size(5) 안이다.
    CHECK(instance.IsFrameInWindow(7.0f));
    CHECK(!instance.IsFrameInWindow(8.0f));
    CHECK(instance.IsFrameInWindow(28.0f));
    CHECK(!instance.IsFrameInWindow(30.0f));

    // 되감기는 역방향이다.
    instance.AddRequest(InstanceRequest(3, 1.0, 1.0f, 0.0f));
    CHECK(instance.IsPlayingBackwards() && !instance.IsPlayingForwards());

    // 요청의 프레임 속도는 force_estimate_frame_rate가 아니면 그대로다.
    instance.AddRequest(
        InstanceRequest(4, 1.5, 1.0f, 0.0f, RenderSparseVolumeTextureRequestHasFrameRate, 24.0f));
    CHECK(instance.EstimatedFrameRate() == 24.0f);
    SparseVolumeTextureStreamingSettings estimate = settings;
    estimate.forceEstimateFrameRate = true;
    Instance estimated(1, 30, sizes, estimate, InstanceRequest(1, 0.0, 0.0f, 0.0f));
    estimated.AddRequest(
        InstanceRequest(2, 1.0, 3.0f, 0.0f, RenderSparseVolumeTextureRequestHasFrameRate, 24.0f));
    CHECK(estimated.EstimatedFrameRate() == 3.0f);
}

// 미리 받기 mip은 요청 mip 크기 × 비율이 닿는 실수 mip, 대역 예산 mip은 예산이 닿는 실수 mip이다.
TEST(SparseVolumeTextureStreaming_PrefetchAndBandwidth) {
    using Instance = SparseVolumeTextureStreamingInstance;
    const uint32 sizes[3] = {1000, 400, 0};
    const SparseVolumeTextureStreamingSettings settings = GranularitySettings();
    Instance instance(
        1, 10, sizes, settings,
        InstanceRequest(1, 0.0, 0.0f, 1.0f, RenderSparseVolumeTextureRequestHasFrameRate, 10.0f));
    CHECK(instance.PrefetchMipLevel(0.0f, 1.0f) == 0.0f);
    CHECK(instance.PrefetchMipLevel(0.0f, 0.7f) == 0.5f);
    CHECK(instance.PrefetchMipLevel(0.0f, 0.4f) == 1.0f);
    CHECK(instance.PrefetchMipLevel(0.0f, 0.0f) == 2.0f);

    // 대역 = mip 크기 × 프레임 속도(10): mip 1 4000, mip 0 10000.
    CHECK(instance.RequestedBandwidth(false) == 4000);
    instance.ComputeLowestMipLevelInBandwidthBudget(7000);
    CHECK(instance.LowestMipLevelInBandwidthBudget() == 0.5f);
    instance.ComputeLowestMipLevelInBandwidthBudget(20000);
    CHECK(instance.LowestMipLevelInBandwidthBudget() == 0.0f);
    instance.ComputeLowestMipLevelInBandwidthBudget(-1);
    CHECK(instance.LowestMipLevelInBandwidthBudget() == 0.0f);

    // blocking instance는 대역 합에 들지 않는다.
    Instance blocking(
        1, 10, sizes, settings,
        InstanceRequest(1, 0.0, 0.0f, 0.0f, RenderSparseVolumeTextureRequestBlocking));
    CHECK(blocking.RequestedBandwidth(true) == 0);
}

// 활성화는 null tile과 root tile을 올리고 RootOnly page table을 낸다. mip 0 요청은 읽기 하나(두
// tile 범위)를 내고, complete 뒤 갱신이 두 tile을 올리고 mip 0 page가 자기 tile을 가리킨다.
TEST(SparseVolumeTextureStreaming_RequestInstall) {
    Fixture fixture;
    SparseVolumeTextureGpuUpdate initial(fixture.allocator);
    REQUIRE(fixture.AddAndActivate(initial));
    const uint32 index = fixture.id.slot.index;
    CHECK(fixture.streaming.IsActive(index));
    CHECK(initial.index == index);
    CHECK(initial.batch.TileCount() == 2);
    REQUIRE(initial.batch.DstCoords().Size() == 2);
    CHECK(initial.batch.DstCoords()[0] == Slot(0) && initial.batch.DstCoords()[1] == Slot(1));
    REQUIRE(initial.pageTableWords.Size() == 6);
    CHECK(initial.pageTableWords[1] == RootEntry(1));
    REQUIRE(initial.dispatches.Size() == 2);
    CHECK(initial.dispatches[0].mip == 1 && initial.dispatches[0].count == 1);
    CHECK(initial.dispatches[1].mip == 0 && initial.dispatches[1].count == 2);
    CHECK(fixture.streaming.IsTileResident(index, 0, 0));
    REQUIRE(fixture.streaming.MipStreamingSizes(index).Size() == 2);
    CHECK(fixture.streaming.MipStreamingSizes(index)[0] == StreamableBytes);
    CHECK(fixture.streaming.Activate(index, fixture.tiles, initial).Error() ==
          ErrorCode::AlreadyExists);

    fixture.Request(0.0f, 0.0f);
    REQUIRE(fixture.Update());
    CHECK(fixture.out.IsEmpty());
    REQUIRE(fixture.source.pending.Size() == 1);
    const RenderSparseVolumeTextureStreamRead& read = *fixture.source.pending[0];
    CHECK(read.frame == 0 && read.offset == 0 && read.destination.Size() == StreamableBytes);
    CHECK(fixture.source.criticalCount == 0);
    CHECK(fixture.streaming.PendingRequestCount() == 1);
    CHECK(fixture.streaming.IsTileStreaming(index, 0, 1));
    CHECK(!fixture.streaming.IsTileResident(index, 0, 1));
    CHECK(fixture.streaming.TileSlot(index, 0, 1) == Slot(2));
    CHECK(fixture.streaming.TileSlot(index, 0, 2) == Slot(3));

    // 끝나지 않으면 설치하지 않는다.
    REQUIRE(fixture.Update());
    CHECK(fixture.out.IsEmpty());
    fixture.source.Complete(0, ErrorCode::None);
    REQUIRE(fixture.Update());
    CHECK(fixture.streaming.PendingRequestCount() == 0);
    REQUIRE(fixture.out.Size() == 1);
    const SparseVolumeTextureGpuUpdate& update = *fixture.out[0];
    CHECK(update.batch.TileCount() == 2);
    CHECK(update.batch.DstCoords()[0] == Slot(2) && update.batch.DstCoords()[1] == Slot(3));
    CHECK(memcmp(update.batch.Occupancy(0).Data(), fixture.streamable, StreamingOccupancyBytes) ==
          0);
    REQUIRE(update.dispatches.Size() == 1);
    CHECK(update.dispatches[0].frame == 0 && update.dispatches[0].mip == 0 &&
          update.dispatches[0].first == 0 && update.dispatches[0].count == 2);
    REQUIRE(update.pageTableWords.Size() == 4);
    CHECK(update.pageTableWords[0] == Page0 && update.pageTableWords[1] == Slot(2));
    CHECK(update.pageTableWords[2] == Page1 && update.pageTableWords[3] == Slot(3));
    CHECK(fixture.streaming.IsTileResident(index, 0, 1));
    CHECK(fixture.streaming.IsTileResident(index, 0, 2));

    // 이미 상주면 다시 읽지 않는다.
    fixture.Request(0.0f, 0.0f);
    REQUIRE(fixture.Update());
    CHECK(fixture.source.readCount == 1);
    CHECK(fixture.out.IsEmpty());
}

// 소수 mip은 그 mip page의 앞 ⌈수 × (1 − frac)⌉개만이고, 범위 밖·없는 id·AllMips 요청은 무시한다.
TEST(SparseVolumeTextureStreaming_FractionalAndIgnoredRequests) {
    Fixture fixture;
    // 소수 mip이 크기 올림에 묻히지 않게 granularity 1이다.
    fixture.streaming.SetSettings(GranularitySettings());
    SparseVolumeTextureGpuUpdate initial(fixture.allocator);
    REQUIRE(fixture.AddAndActivate(initial));
    const uint32 index = fixture.id.slot.index;
    fixture.Request(1.0f, 0.0f);
    fixture.Request(-0.5f, 0.0f);
    RenderSparseVolumeTextureRequest stale;
    stale.id = RenderSparseVolumeTextureId{SlotHandle{1, 2}};
    fixture.streaming.Request(stale);
    REQUIRE(fixture.Update());
    CHECK(fixture.source.readCount == 0);
    CHECK(fixture.streaming.InstanceCount(index) == 0);

    // mip 0.6: mip 0 page 2개 중 ⌈2 × 0.4⌉ = 1개(page 1 → tile 1).
    fixture.Request(0.0f, 0.6f);
    REQUIRE(fixture.Update());
    REQUIRE(fixture.source.pending.Size() == 1);
    CHECK(fixture.source.pending[0]->destination.Size() ==
          fixture.arrays.tileDataOffsets[2] - fixture.arrays.tileDataOffsets[1]);
    CHECK(fixture.streaming.IsTileStreaming(index, 0, 1));
    CHECK(!fixture.streaming.IsTileStreaming(index, 0, 2));
    CHECK(fixture.streaming.InstanceCount(index) == 1);
    fixture.source.Complete(0, ErrorCode::None);
}

// blocking 요청은 같은 갱신 안에서 읽기를 기다려 설치한다(소스가 Read 안에서 complete).
TEST(SparseVolumeTextureStreaming_BlockingInstallsInSameUpdate) {
    Fixture fixture;
    MemorySparseVolumeTextureStreamSource memory(fixture.allocator);
    const Span<const uint8> frames[] = {Span<const uint8>(fixture.streamable, StreamableBytes)};
    REQUIRE(memory.SetFrames(frames));
    fixture.svtDesc.streamSource = &memory;
    SparseVolumeTextureGpuUpdate initial(fixture.allocator);
    REQUIRE(fixture.AddAndActivate(initial));
    const uint32 index = fixture.id.slot.index;
    fixture.Request(0.0f, 0.0f, RenderSparseVolumeTextureRequestBlocking);
    REQUIRE(fixture.Update());
    CHECK(memory.ReadCount() == 1 && memory.CriticalReadCount() == 1);
    CHECK(fixture.streaming.IsTileResident(index, 0, 1));
    CHECK(fixture.streaming.IsTileResident(index, 0, 2));
    REQUIRE(fixture.out.Size() == 1);
    CHECK(fixture.out[0]->batch.TileCount() == 2);

    // force_blocking_requests도 critical로 읽는다.
    fixture.streaming.EmptyPhysicalTileTextures();
    REQUIRE(fixture.Update());
    SparseVolumeTextureStreamingSettings settings;
    settings.forceBlockingRequests = true;
    fixture.streaming.SetSettings(settings);
    fixture.Request(0.0f, 0.0f);
    REQUIRE(fixture.Update());
    CHECK(memory.CriticalReadCount() == 2);
    CHECK(fixture.streaming.IsTileResident(index, 0, 1));

    // 소멸이 소스를 놓는다.
    CHECK(!memory.IsReleased());
    fixture.streaming.Untrack(index);
    REQUIRE(fixture.Update());
    CHECK(memory.IsReleased());
}

// 준비는 고리 앞에서부터다: 뒤 읽기가 먼저 끝나도 앞 읽기가 끝날 때까지 설치하지 않는다.
TEST(SparseVolumeTextureStreaming_FifoReady) {
    Fixture fixture(2, 7);
    SparseVolumeTextureGpuUpdate initial(fixture.allocator);
    REQUIRE(fixture.AddAndActivate(initial));
    const uint32 index = fixture.id.slot.index;
    fixture.Request(0.0f, 0.0f);
    fixture.Request(1.0f, 0.0f, 0, 2);
    REQUIRE(fixture.Update());
    REQUIRE(fixture.source.pending.Size() == 2);
    CHECK(fixture.source.pending[0]->frame == 0 && fixture.source.pending[1]->frame == 1);

    fixture.source.Complete(1, ErrorCode::None);
    REQUIRE(fixture.Update());
    CHECK(fixture.out.IsEmpty());
    CHECK(!fixture.streaming.IsTileResident(index, 1, 1));
    fixture.source.Complete(0, ErrorCode::None);
    REQUIRE(fixture.Update());
    CHECK(fixture.streaming.IsTileResident(index, 0, 1));
    CHECK(fixture.streaming.IsTileResident(index, 1, 1));
    REQUIRE(fixture.out.Size() == 1);
    CHECK(fixture.out[0]->batch.TileCount() == 4);
    REQUIRE(fixture.out[0]->dispatches.Size() == 2);
    CHECK(fixture.out[0]->dispatches[0].frame == 0 && fixture.out[0]->dispatches[1].frame == 1);
}

// 용량이 넘치면 오래된 tile이 쫓겨나고 그 page는 부모(root)를 가리킨다.
TEST(SparseVolumeTextureStreaming_EvictionPointsToParent) {
    Fixture fixture(2, 5);
    SparseVolumeTextureGpuUpdate initial(fixture.allocator);
    REQUIRE(fixture.AddAndActivate(initial));
    const uint32 index = fixture.id.slot.index;
    // root: 프레임 0 → slot 1, 프레임 1 → slot 2. 남은 slot 3·4.
    fixture.Request(0.0f, 0.0f);
    REQUIRE(fixture.Update());
    fixture.source.Complete(0, ErrorCode::None);
    REQUIRE(fixture.Update());
    CHECK(fixture.streaming.TileSlot(index, 0, 1) == Slot(3));
    CHECK(fixture.streaming.TileSlot(index, 0, 2) == Slot(4));

    // 프레임 1: 우선순위가 낮은 tile 2의 slot 4가 먼저 쫓겨난다.
    fixture.Request(1.0f, 0.0f, 0, 2);
    REQUIRE(fixture.Update());
    CHECK(fixture.streaming.TileSlot(index, 1, 1) == Slot(4));
    CHECK(fixture.streaming.TileSlot(index, 1, 2) == Slot(3));
    CHECK(!fixture.streaming.IsTileResident(index, 0, 1));
    CHECK(!fixture.streaming.IsTileStreaming(index, 0, 2));
    REQUIRE(fixture.out.Size() == 1);
    const SparseVolumeTextureGpuUpdate& update = *fixture.out[0];
    CHECK(update.batch.TileCount() == 0);
    REQUIRE(update.dispatches.Size() == 1);
    CHECK(update.dispatches[0].frame == 0 && update.dispatches[0].mip == 0);
    REQUIRE(update.pageTableWords.Size() == 4);
    CHECK(update.pageTableWords[1] == RootEntry(1) && update.pageTableWords[3] == RootEntry(1));
    fixture.source.Complete(0, ErrorCode::None);
    REQUIRE(fixture.Update());
    CHECK(fixture.streaming.IsTileResident(index, 1, 2));
}

// 진행 중 범위의 tile이 모두 쫓겨나면 그 읽기를 Cancel하고 complete 뒤 건너뛴다.
TEST(SparseVolumeTextureStreaming_EvictedRangeIsCancelled) {
    Fixture fixture(2, 5);
    SparseVolumeTextureGpuUpdate initial(fixture.allocator);
    REQUIRE(fixture.AddAndActivate(initial));
    const uint32 index = fixture.id.slot.index;
    fixture.Request(0.0f, 0.0f);
    REQUIRE(fixture.Update());
    const RenderSparseVolumeTextureStreamRead* first = fixture.source.pending[0];
    fixture.Request(1.0f, 0.0f, 0, 2);
    REQUIRE(fixture.Update());
    CHECK(fixture.source.WasCancelled(first));
    REQUIRE(fixture.source.pending.Size() == 2);
    fixture.source.Complete(0, ErrorCode::Cancelled);
    fixture.source.Complete(0, ErrorCode::None);
    REQUIRE(fixture.Update());
    CHECK(fixture.streaming.PendingRequestCount() == 0);
    CHECK(!fixture.streaming.IsTileResident(index, 0, 1));
    CHECK(fixture.streaming.IsTileResident(index, 1, 1));
    CHECK(fixture.streaming.IsTileResident(index, 1, 2));
}

// CorruptData는 그 범위를 실패로 두고 다시 요청하지 않는다. 그 밖 IO 오류는 3번까지 다시 읽는다.
TEST(SparseVolumeTextureStreaming_ReadFailures) {
    Fixture fixture(2, 7);
    SparseVolumeTextureGpuUpdate initial(fixture.allocator);
    REQUIRE(fixture.AddAndActivate(initial));
    const uint32 index = fixture.id.slot.index;
    fixture.Request(0.0f, 0.0f);
    REQUIRE(fixture.Update());
    fixture.source.Complete(0, ErrorCode::CorruptData);
    REQUIRE(fixture.Update());
    CHECK(fixture.streaming.IsTileFailed(index, 0, 1));
    CHECK(fixture.streaming.IsTileFailed(index, 0, 2));
    CHECK(fixture.streaming.TileSlot(index, 0, 1) == 0);
    CHECK(fixture.out.IsEmpty());
    fixture.Request(0.0f, 0.0f);
    REQUIRE(fixture.Update());
    CHECK(fixture.source.readCount == 1);

    // IO 오류: 같은 칸으로 다시 읽고 세 번째 실패에서 실패로 둔다.
    fixture.Request(1.0f, 0.0f, 0, 2);
    REQUIRE(fixture.Update());
    CHECK(fixture.source.readCount == 2);
    fixture.source.Complete(0, ErrorCode::IoError);
    REQUIRE(fixture.Update());
    CHECK(fixture.source.readCount == 3);
    CHECK(fixture.streaming.IsTileStreaming(index, 1, 1));
    fixture.source.Complete(0, ErrorCode::IoError);
    REQUIRE(fixture.Update());
    CHECK(fixture.source.readCount == 4);
    fixture.source.Complete(0, ErrorCode::IoError);
    REQUIRE(fixture.Update());
    CHECK(fixture.source.readCount == 4);
    CHECK(fixture.streaming.IsTileFailed(index, 1, 1));
    CHECK(fixture.streaming.PendingRequestCount() == 0);

    // 즉시 실패한 읽기는 slot을 놓는다(실패로 두지 않는다).
    Fixture start;
    SparseVolumeTextureGpuUpdate startInitial(start.allocator);
    REQUIRE(start.AddAndActivate(startInitial));
    start.source.failStart = true;
    start.Request(0.0f, 0.0f);
    REQUIRE(start.Update());
    CHECK(start.source.readCount == 1);
    CHECK(start.streaming.PendingRequestCount() == 0);
    CHECK(start.streaming.TileSlot(start.id.slot.index, 0, 1) == 0);
    CHECK(!start.streaming.IsTileFailed(start.id.slot.index, 0, 1));
}

// 제거하면 진행 읽기를 Cancel하고, complete가 온 다음 갱신에서 소스를 놓는다.
TEST(SparseVolumeTextureStreaming_UntrackWaitsForReads) {
    Fixture fixture;
    SparseVolumeTextureGpuUpdate initial(fixture.allocator);
    REQUIRE(fixture.AddAndActivate(initial));
    const uint32 index = fixture.id.slot.index;
    fixture.Request(0.0f, 0.0f);
    REQUIRE(fixture.Update());
    const RenderSparseVolumeTextureStreamRead* read = fixture.source.pending[0];
    fixture.streaming.Untrack(index);
    REQUIRE(fixture.table.Remove(fixture.id));
    CHECK(fixture.source.WasCancelled(read));
    CHECK(!fixture.streaming.IsActive(index));
    CHECK(fixture.streaming.DrainingSourceCount() == 1);
    REQUIRE(fixture.Update());
    CHECK(fixture.source.releaseCount == 0);
    fixture.source.Complete(0, ErrorCode::Cancelled);
    REQUIRE(fixture.Update());
    CHECK(fixture.source.releaseCount == 1);
    CHECK(fixture.streaming.DrainingSourceCount() == 0);
    CHECK(fixture.streaming.PendingRequestCount() == 0);

    // 다시 Track할 수 있고, 진행 읽기가 없으면 Untrack 다음 갱신에 놓는다.
    REQUIRE(fixture.table.Add(RenderSparseVolumeTextureId{SlotHandle{1, 2}}, fixture.svtDesc));
    REQUIRE(fixture.streaming.Track(
        *fixture.table.Find(RenderSparseVolumeTextureId{SlotHandle{1, 2}})));
    CHECK(
        fixture.streaming.Track(*fixture.table.Find(RenderSparseVolumeTextureId{SlotHandle{1, 2}}))
            .Error() == ErrorCode::AlreadyExists);
    fixture.streaming.Untrack(index);
    REQUIRE(fixture.Update());
    CHECK(fixture.source.releaseCount == 2);
}

// Deactivate는 revision이 같을 때만 상주를 지우고, 비우기는 root 밖 tile을 내린다.
TEST(SparseVolumeTextureStreaming_DeactivateAndEmpty) {
    Fixture fixture;
    SparseVolumeTextureGpuUpdate initial(fixture.allocator);
    REQUIRE(fixture.AddAndActivate(initial));
    const uint32 index = fixture.id.slot.index;
    const uint64 revision = fixture.table.Find(fixture.id)->revision;
    fixture.Request(0.0f, 0.0f);
    REQUIRE(fixture.Update());
    fixture.source.Complete(0, ErrorCode::None);
    REQUIRE(fixture.Update());
    CHECK(fixture.streaming.IsTileResident(index, 0, 2));

    // 0 → 1로 바뀐 설정이 비운다(1회성).
    SparseVolumeTextureStreamingSettings settings;
    settings.emptyPhysicalTileTextures = true;
    fixture.streaming.SetSettings(settings);
    REQUIRE(fixture.Update());
    CHECK(!fixture.streaming.IsTileResident(index, 0, 1));
    CHECK(fixture.streaming.IsTileResident(index, 0, 0));
    REQUIRE(fixture.out.Size() == 1);
    REQUIRE(fixture.out[0]->pageTableWords.Size() == 4);
    CHECK(fixture.out[0]->pageTableWords[1] == RootEntry(1));
    fixture.Request(0.0f, 0.0f);
    fixture.streaming.SetSettings(settings);
    REQUIRE(fixture.Update());
    CHECK(fixture.source.readCount == 2);
    fixture.source.Complete(0, ErrorCode::None);
    REQUIRE(fixture.Update());
    CHECK(fixture.streaming.IsTileResident(index, 0, 1));

    fixture.streaming.Deactivate(index, revision + 1);
    CHECK(fixture.streaming.IsActive(index));
    fixture.streaming.Deactivate(index, revision);
    CHECK(!fixture.streaming.IsActive(index));
    CHECK(!fixture.streaming.IsTileResident(index, 0, 0));
    SparseVolumeTextureGpuUpdate again(fixture.allocator);
    REQUIRE(fixture.streaming.Activate(index, fixture.tiles, again));
    CHECK(again.batch.TileCount() == 2);
}

// 미리 받기는 재생 방향 쪽 프레임을 낮은 우선순위로 요청한다(감김).
TEST(SparseVolumeTextureStreaming_PrefetchFrames) {
    Fixture fixture(2, 7);
    fixture.svtDesc.prefetchFrameCount = 1;
    SparseVolumeTextureGpuUpdate initial(fixture.allocator);
    REQUIRE(fixture.AddAndActivate(initial));
    const uint32 index = fixture.id.slot.index;
    fixture.Request(1.0f, 0.0f);
    REQUIRE(fixture.Update());
    // 프레임 1(우선순위 1)이 먼저, 감긴 프레임 0(우선순위 0)이 다음이다.
    REQUIRE(fixture.source.pending.Size() == 2);
    CHECK(fixture.source.pending[0]->frame == 1 && fixture.source.pending[1]->frame == 0);
    CHECK(fixture.streaming.IsTileStreaming(index, 0, 1));
    fixture.source.Complete(0, ErrorCode::None);
    fixture.source.Complete(0, ErrorCode::None);
    REQUIRE(fixture.Update());

    // 갱신 instance_cleanup_threshold번 넘게 요청이 없으면 instance를 지운다.
    CHECK(fixture.streaming.InstanceCount(index) == 1);
    for (uint32 update = 0; update < 6; ++update) {
        REQUIRE(fixture.Update());
    }

    CHECK(fixture.streaming.InstanceCount(index) == 0);
}

// 유한하지 않은 요청 값은 무시한다(Warning 한 번).
TEST(SparseVolumeTextureStreaming_NonFiniteRequestIgnored) {
    Fixture fixture;
    SparseVolumeTextureGpuUpdate initial(fixture.allocator);
    REQUIRE(fixture.AddAndActivate(initial));
    const float infinity = NumericLimits<float>::Max() * 2.0f;
    fixture.Request(0.0f, infinity);
    fixture.Request(0.0f, infinity - infinity);
    REQUIRE(fixture.Update());
    CHECK(fixture.source.readCount == 0);
    CHECK(fixture.streaming.InstanceCount(fixture.id.slot.index) == 0);
}

// 프레임마다 mip 수가 달라도(빈 프레임은 1) 요청 mip을 그 프레임의 mip 안에서 고른다. mip이
// 하나뿐인 프레임은 root만 올리고 읽기를 내지 않으며, 옆 프레임의 스트리밍은 그대로다.
TEST(SparseVolumeTextureStreaming_FramesWithDifferentMipCounts) {
    for (const uint32 single : {0u, 1u}) {
        Fixture fixture(2, 7);
        const RenderSparseVolumeMipPages oneMip[] = {{0, 1}};
        RenderSparseVolumeTextureFrameDesc& desc = fixture.frameDescs[single];
        desc.pageTableResolution = IntVec3(1, 1, 1);
        desc.mips = oneMip;
        desc.pageCoords = Span<const uint32>(fixture.arrays.pageCoords, 1);
        desc.tileIndices = Span<const uint32>(fixture.arrays.tileIndices, 1);
        desc.parentIndices = Span<const uint32>(fixture.arrays.parentIndices, 1);
        desc.tileDataOffsets = Span<const uint32>(fixture.arrays.tileDataOffsets, 2);
        desc.voxelCountsA = Span<const uint16>(fixture.arrays.voxelCountsA, 1);
        desc.streamableBytes = 0;
        SparseVolumeTextureGpuUpdate initial(fixture.allocator);
        REQUIRE(fixture.AddAndActivate(initial));
        const uint32 index = fixture.id.slot.index;
        const uint32 other = 1 - single;
        REQUIRE(fixture.streaming.MipStreamingSizes(index).Size() == 2);
        CHECK(fixture.streaming.MipStreamingSizes(index)[0] == StreamableBytes);
        CHECK(fixture.streaming.IsTileResident(index, single, 0));

        for (const float mip : {0.0f, 0.5f, 1.0f, 5.0f}) {
            fixture.Request(float(single), mip);
            REQUIRE(fixture.Update());
        }

        CHECK(fixture.source.readCount == 0);

        fixture.Request(float(single), 0.0f, 0, 1);
        fixture.Request(float(other), 0.0f, 0, 2);
        REQUIRE(fixture.Update());
        REQUIRE(fixture.source.pending.Size() == 1);
        CHECK(fixture.source.pending[0]->frame == other);
        fixture.source.Complete(0, ErrorCode::None);
        REQUIRE(fixture.Update());
        CHECK(fixture.streaming.IsTileResident(index, other, 1) &&
              fixture.streaming.IsTileResident(index, other, 2));
        CHECK(fixture.streaming.IsTileResident(index, single, 0));
    }
}
