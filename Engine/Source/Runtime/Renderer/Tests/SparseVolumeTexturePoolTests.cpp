#include "RendererTestMaterials.h"

#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/MaterialTextureKind.h>
#include <MaterialSchema/MaterialTextureSlot.h>
#include <Renderer/MemoryRenderStreamSource.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderSparseVolumeTextureTable.h>
#include <Renderer/SparseVolumeTexturePool.h>
#include <TestSupport/Test.h>

#include <string.h>

// SVT2 시험이다(Docs/Design/Renderer 48.8절 10): tile 풀 용량 식, tile 텍스처 해상도(UE 줄이기
// 순서와 2 GiB 한도), slot 좌표, page table 갱신(RootOnly → AllMips → tile 내림·올림), 올리기
// 묶음(null tile·offset·끝 0 word·4 byte 채움), packed uniform, SVT 표의 추가·제거·검사 실패.
using namespace rocks;
using namespace rocks::render;

using graphics::PackSparseVolumePageCoord;
using graphics::PackSparseVolumeTileCoord;
using graphics::PixelFormat;
using graphics::SparseVolumeNoParent;
using graphics::SparseVolumeOccupancyBytesPerPaddedTile;
using graphics::SparseVolumeOccupancyWordsPerPaddedTile;
using graphics::SparseVolumeTextureFrameView;

namespace rocks::sparse_volume_texture_pool_tests_file {

constexpr uint32 OccupancyBytes = SparseVolumeOccupancyBytesPerPaddedTile;
constexpr uint32 OccupancyWords = uint32(SparseVolumeOccupancyWordsPerPaddedTile);

// 2 mip 프레임이다. mip 1(맨 위)은 root page 0(tile 0), mip 0은 page 1·2(tile 1·2, 부모 0)다. R8
// tile은 occupancy 732 byte 뒤에 voxel을 둔다(tile 0: 3개, tile 1: 2개, tile 2: 0개).
struct TwoMipFrame {
    uint32 mipOffsets[2] = {1, 0};
    uint32 mipCounts[2] = {2, 1};
    uint32 pageCoords[3] = {PackSparseVolumePageCoord(IntVec3(0, 0, 0)),
                            PackSparseVolumePageCoord(IntVec3(0, 0, 0)),
                            PackSparseVolumePageCoord(IntVec3(1, 0, 0))};
    uint32 tileIndices[3] = {0, 1, 2};
    uint32 parentIndices[3] = {SparseVolumeNoParent, 0, 0};
    uint32 tileDataOffsets[4] = {0, OccupancyBytes + 3, 2 * OccupancyBytes + 5,
                                 3 * OccupancyBytes + 5};
    uint16 voxelCountsA[3] = {3, 2, 0};

    uint32 RootBytes() const noexcept {
        return tileDataOffsets[1];
    }

    uint32 StreamableBytes() const noexcept {
        return tileDataOffsets[3] - tileDataOffsets[1];
    }

    SparseVolumeTextureFrameView View() const noexcept {
        SparseVolumeTextureFrameView view;
        view.formatA = PixelFormat::R8Unorm;
        view.pageTableResolution = IntVec3(2, 1, 1);
        view.mipPageOffsets = mipOffsets;
        view.mipPageCounts = mipCounts;
        view.pageCoords = pageCoords;
        view.tileIndices = tileIndices;
        view.parentIndices = parentIndices;
        view.tileDataOffsets = tileDataOffsets;
        view.voxelCountsA = voxelCountsA;
        view.firstStreamingTile = 1;
        view.rootBytes = RootBytes();
        view.streamableBytes = StreamableBytes();
        return view;
    }
};

// 구별되는 바이트 값으로 채운다.
void FillPattern(uint8* bytes, usize size, uint32 seed) noexcept {
    for (usize index = 0; index < size; ++index) {
        bytes[index] = uint8((index * 7u + seed) & 0xFFu);
    }
}

float Infinity() noexcept {
    return NumericLimits<float>::Max() * 2.0f;
}

float NotANumber() noexcept {
    return Infinity() - Infinity();
}

uint32 FloatBits(float value) noexcept {
    uint32 bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

bool SameUpdate(const SparseVolumePageTableUpdate& update, uint32 mip, uint32 coord,
                uint32 entry) noexcept {
    return update.mip == mip && update.coord == coord && update.entry == entry;
}

// 표에 넣을 desc 재료다(TwoMipFrame과 같은 배열 + 바이트, RootOnly라 스트리밍 소스가 있다).
struct DescStorage {
    SystemAllocator allocator;
    MemoryRenderStreamSource source{allocator};
    TwoMipFrame frame;
    RenderSparseVolumeMipPages mips[2] = {{1, 2}, {0, 1}};
    uint8 root[OccupancyBytes + 3] = {};
    uint8 streamable[2 * OccupancyBytes + 2] = {};
    RenderSparseVolumeTextureFrameDesc frameDesc;
    RenderSparseVolumeTextureDesc desc;

    DescStorage() noexcept {
        FillPattern(root, sizeof(root), 1);
        FillPattern(streamable, sizeof(streamable), 2);
        frameDesc.pageTableResolution = IntVec3(2, 1, 1);
        frameDesc.pageTableAabbMin = IntVec3(0, 0, 0);
        frameDesc.mips = mips;
        frameDesc.pageCoords = frame.pageCoords;
        frameDesc.tileIndices = frame.tileIndices;
        frameDesc.parentIndices = frame.parentIndices;
        frameDesc.tileDataOffsets = frame.tileDataOffsets;
        frameDesc.voxelCountsA = frame.voxelCountsA;
        frameDesc.firstStreamingTile = 1;
        frameDesc.rootData = root;
        frameDesc.streamableBytes = frame.StreamableBytes();
        desc.volumeResolution = IntVec3(32, 16, 16);
        desc.formatA = PixelFormat::R8Unorm;
        desc.frames = Span<const RenderSparseVolumeTextureFrameDesc>(&frameDesc, 1);
        desc.streamSource = &source;
    }

    DescStorage(const DescStorage&) = delete;
    DescStorage& operator=(const DescStorage&) = delete;
};

RenderSparseVolumeTextureId Svt(uint32 index, uint32 generation = 1) noexcept {
    return RenderSparseVolumeTextureId{SlotHandle{index, generation}};
}

} // namespace rocks::sparse_volume_texture_pool_tests_file

using namespace rocks::sparse_volume_texture_pool_tests_file;

// 용량 = max(1, root + ⌈f × 프레임 최대 tile⌉), f는 프레임 하나면 1, 아니면 clamp(계수, 1, 프레임
// 수).
TEST(SparseVolumeTexturePool_Capacity) {
    CHECK(SparseVolumeTileCapacity(1, 5, 1, 3.0f) == 6);
    CHECK(SparseVolumeTileCapacity(10, 20, 10, 3.0f) == 70);
    // 계수 5는 프레임 수 2로 줄고 0.5는 1로 는다.
    CHECK(SparseVolumeTileCapacity(2, 4, 2, 5.0f) == 10);
    CHECK(SparseVolumeTileCapacity(2, 4, 3, 0.5f) == 6);
    // 유한하지 않은 계수는 1이다.
    CHECK(SparseVolumeTileCapacity(2, 4, 3, NotANumber()) == 6);
    CHECK(SparseVolumeTileCapacity(2, 4, 3, Infinity()) == 6);
    // 최소 1, 올림.
    CHECK(SparseVolumeTileCapacity(0, 0, 1, 3.0f) == 1);
    CHECK(SparseVolumeTileCapacity(0, 3, 4, 1.5f) == 5);
}

// 가장 작은 정육면체에서 Z·Y·X 순으로 줄이고, 2 GiB를 넘으면 UE 최대 크기로 줄인다.
TEST(SparseVolumeTexturePool_TileTextureResolution) {
    struct Case {
        uint32 capacity;
        uint32 bytes;
        IntVec3 tiles;
        bool clamped;
    };

    const Case cases[] = {
        {0, 1, IntVec3(1, 1, 1), false},
        {1, 1, IntVec3(1, 1, 1), false},
        {6, 4, IntVec3(2, 2, 2), false},
        {9, 4, IntVec3(3, 2, 2), false},
        {28, 2, IntVec3(4, 4, 2), false},
        // 2 GiB ÷ (5832 × 16) = 23013 tile → 28³에서 X를 하나 늘린 29 × 28 × 28이다.
        {30000, 16, IntVec3(29, 28, 28), true},
        // 2 GiB ÷ 5832 = 368224 tile → 71³에서 X·Y를 늘린 72 × 72 × 71이다.
        {400000, 1, IntVec3(72, 72, 71), true},
        {21952, 16, IntVec3(28, 28, 28), false},
    };
    for (const Case& test : cases) {
        const SparseVolumeTileTextureSize size =
            SparseVolumeTileTextureResolution(test.capacity, test.bytes);
        CHECK(size.tiles == test.tiles);
        CHECK(size.clamped == test.clamped);
        if (!test.clamped) {
            CHECK(size.Capacity() >= test.capacity);
        }
    }

    // 2048 한도는 축 113 tile이다.
    CHECK(SparseVolumeMaxTilesPerAxis == 113);
}

// slot은 x가 가장 빠르고, BGRA8은 RGBA8 tile 텍스처에 담는다.
TEST(SparseVolumeTexturePool_SlotAndFormat) {
    CHECK(SparseVolumeTileSlotCoord(0, IntVec3(3, 2, 2)) == IntVec3(0, 0, 0));
    CHECK(SparseVolumeTileSlotCoord(7, IntVec3(3, 2, 2)) == IntVec3(1, 0, 1));
    CHECK(SparseVolumeTileSlotCoord(11, IntVec3(3, 2, 2)) == IntVec3(2, 1, 1));
    CHECK(SparseVolumeTileTextureFormat(PixelFormat::BGRA8Unorm) == PixelFormat::RGBA8Unorm);
    CHECK(SparseVolumeTileTextureFormat(PixelFormat::R16Float) == PixelFormat::R16Float);
    CHECK(SparseVolumeTileTextureFormat(PixelFormat::Unknown) == PixelFormat::Unknown);
}

// 상주가 바뀐 page와 그 비상주 자손만 갱신하고, 비상주 page는 가장 가까운 상주 조상을 가리킨다.
TEST(SparseVolumeTexturePool_PageTableUpdates) {
    SystemAllocator allocator;
    const TwoMipFrame frame;
    REQUIRE(graphics::ValidateSparseVolumeTextureFrameLayout(frame.View()));
    const uint32 entries[3] = {PackSparseVolumeTileCoord(IntVec3(1, 0, 0)),
                               PackSparseVolumeTileCoord(IntVec3(2, 0, 0)),
                               PackSparseVolumeTileCoord(IntVec3(3, 0, 0))};
    const uint32 root = entries[0] | (1u << SparseVolumePageEntryMipShift);
    const uint32 coord0 = PackSparseVolumePageCoord(IntVec3(0, 0, 0));
    const uint32 coord1 = PackSparseVolumePageCoord(IntVec3(1, 0, 0));
    Array<uint8> residentPages(allocator);
    REQUIRE(residentPages.TryResize(3));
    Array<SparseVolumePageTableUpdate> updates(allocator);

    // RootOnly: root만 상주 — 세 page 모두 root tile(mip 1)을 가리킨다.
    {
        const uint8 resident[3] = {1, 0, 0};
        REQUIRE(BuildSparseVolumePageTableUpdates(frame.View(), resident, entries, residentPages,
                                                  updates));
        REQUIRE(updates.Size() == 3);
        CHECK(SameUpdate(updates[0], 1, coord0, root));
        CHECK(SameUpdate(updates[1], 0, coord0, root));
        CHECK(SameUpdate(updates[2], 0, coord1, root));
        CHECK(residentPages[0] == 1 && residentPages[1] == 0 && residentPages[2] == 0);
    }

    // 모든 tile 상주: 바뀐 mip 0 page 둘만 자기 tile을 가리킨다.
    {
        const uint8 resident[3] = {1, 1, 1};
        REQUIRE(BuildSparseVolumePageTableUpdates(frame.View(), resident, entries, residentPages,
                                                  updates));
        REQUIRE(updates.Size() == 2);
        CHECK(SameUpdate(updates[0], 0, coord0, entries[1]));
        CHECK(SameUpdate(updates[1], 0, coord1, entries[2]));
    }

    // 같은 상주면 갱신이 없다.
    {
        const uint8 resident[3] = {1, 1, 1};
        REQUIRE(BuildSparseVolumePageTableUpdates(frame.View(), resident, entries, residentPages,
                                                  updates));
        CHECK(updates.IsEmpty());
    }

    // tile 2를 내리면 그 page만 root로 돌아가고, 다시 올리면 자기 tile이다.
    {
        const uint8 dropped[3] = {1, 1, 0};
        REQUIRE(BuildSparseVolumePageTableUpdates(frame.View(), dropped, entries, residentPages,
                                                  updates));
        REQUIRE(updates.Size() == 1);
        CHECK(SameUpdate(updates[0], 0, coord1, root));
        CHECK(residentPages[2] == 0);
        const uint8 restored[3] = {1, 1, 1};
        REQUIRE(BuildSparseVolumePageTableUpdates(frame.View(), restored, entries, residentPages,
                                                  updates));
        REQUIRE(updates.Size() == 1);
        CHECK(SameUpdate(updates[0], 0, coord1, entries[2]));
    }

    // root가 내려가면 자손도 비상주이고 상주 조상이 없어 항목은 0(null tile)이다.
    {
        const uint8 resident[3] = {0, 1, 1};
        REQUIRE(BuildSparseVolumePageTableUpdates(frame.View(), resident, entries, residentPages,
                                                  updates));
        REQUIRE(updates.Size() == 3);
        CHECK(SameUpdate(updates[0], 1, coord0, 0));
        CHECK(SameUpdate(updates[1], 0, coord0, 0));
        CHECK(SameUpdate(updates[2], 0, coord1, 0));
    }

    // 배열 길이가 다르면 InvalidArgument이고 out은 빈다.
    {
        const uint8 resident[2] = {1, 1};
        CHECK(BuildSparseVolumePageTableUpdates(frame.View(), resident, entries, residentPages,
                                                updates)
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(updates.IsEmpty());
        const uint8 full[3] = {1, 1, 1};
        CHECK(BuildSparseVolumePageTableUpdates(frame.View(), full, Span<const uint32>(entries, 2),
                                                residentPages, updates)
                  .Error() == ErrorCode::InvalidArgument);
        Array<uint8> shortPages(allocator);
        REQUIRE(shortPages.TryResize(2));
        CHECK(BuildSparseVolumePageTableUpdates(frame.View(), full, entries, shortPages, updates)
                  .Error() == ErrorCode::InvalidArgument);
    }
}

// null tile은 occupancy 0·voxel 0개이고, tile은 root·streamable에서 occupancy와 voxel을 복사하며,
// Finish가 끝 0 word와 4 byte 채움을 붙인다.
TEST(SparseVolumeTexturePool_UploadBatch) {
    SystemAllocator allocator;
    const TwoMipFrame frame;
    uint8 root[OccupancyBytes + 3];
    uint8 streamable[2 * OccupancyBytes + 2];
    FillPattern(root, sizeof(root), 3);
    FillPattern(streamable, sizeof(streamable), 9);

    SparseVolumeTileUploadBatch batch(allocator);
    batch.Reset(PixelFormat::R8Unorm, PixelFormat::Unknown);
    REQUIRE(batch.AddNullTile(5));
    REQUIRE(batch.AddTile(6, frame.View(), root, streamable, 0));
    REQUIRE(batch.AddTile(7, frame.View(), root, streamable, 1));
    REQUIRE(batch.Finish());

    CHECK(batch.TileCount() == 3);
    REQUIRE(batch.DstCoords().Size() == 3);
    CHECK(batch.DstCoords()[0] == 5 && batch.DstCoords()[1] == 6 && batch.DstCoords()[2] == 7);

    const Span<const uint32> occupancy = batch.Occupancy(0);
    REQUIRE(occupancy.Size() == 3 * OccupancyWords + 1);
    bool nullZero = true;
    for (uint32 word = 0; word < OccupancyWords; ++word) {
        nullZero = nullZero && occupancy[word] == 0;
    }

    CHECK(nullZero);
    CHECK(memcmp(occupancy.Data() + OccupancyWords, root, OccupancyBytes) == 0);
    CHECK(memcmp(occupancy.Data() + 2 * OccupancyWords, streamable, OccupancyBytes) == 0);
    CHECK(occupancy[3 * OccupancyWords] == 0);

    const Span<const uint32> starts = batch.VoxelStarts(0);
    REQUIRE(starts.Size() == 3);
    CHECK(starts[0] == 0 && starts[1] == 0 && starts[2] == 3);

    // voxel 5 byte는 8 byte로 채운다.
    const Span<const uint8> voxels = batch.Voxels(0);
    REQUIRE(voxels.Size() == 8);
    CHECK(memcmp(voxels.Data(), root + OccupancyBytes, 3) == 0);
    CHECK(memcmp(voxels.Data() + 3, streamable + OccupancyBytes, 2) == 0);
    CHECK(voxels[5] == 0 && voxels[6] == 0 && voxels[7] == 0);

    // 없는 속성 B는 비어 있다.
    CHECK(batch.Occupancy(1).IsEmpty());
    CHECK(batch.VoxelStarts(1).IsEmpty());
    CHECK(batch.Voxels(1).IsEmpty());

    // Finish는 한 번만 붙인다.
    REQUIRE(batch.Finish());
    CHECK(batch.Occupancy(0).Size() == 3 * OccupancyWords + 1);
    CHECK(batch.Voxels(0).Size() == 8);

    // null tile만이어도 voxel 버퍼는 4 byte다.
    batch.Reset(PixelFormat::R8Unorm, PixelFormat::Unknown);
    REQUIRE(batch.AddNullTile(0));
    REQUIRE(batch.Finish());
    CHECK(batch.Occupancy(0).Size() == OccupancyWords + 1);
    CHECK(batch.Voxels(0).Size() == 4);

    // tile 범위 밖은 InvalidArgument, 바이트가 모자라면 CorruptData다.
    batch.Reset(PixelFormat::R8Unorm, PixelFormat::Unknown);
    CHECK(batch.AddTile(0, frame.View(), root, streamable, 3).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(batch.AddTile(0, frame.View(), Span<const uint8>(root, OccupancyBytes), streamable, 0)
              .Error() == ErrorCode::CorruptData);
    CHECK(batch.AddTile(0, frame.View(), root, Span<const uint8>(streamable, OccupancyBytes), 1)
              .Error() == ErrorCode::CorruptData);
}

// packed0 = page 해상도·page table offset, packed1 = tile texel 크기·프레임 | (mip 수 − 1) << 16.
TEST(SparseVolumeTexturePool_PackedUniforms) {
    const SparseVolumeTexturePackedUniforms packed = MakeSparseVolumeTexturePackedUniforms(
        IntVec3(64, 32, 16), IntVec3(1, 2, 3), IntVec3(36, 18, 18), 5, 3);
    CHECK(packed.packed0[0] == FloatBits(4.0f));
    CHECK(packed.packed0[1] == FloatBits(2.0f));
    CHECK(packed.packed0[2] == FloatBits(1.0f));
    CHECK(packed.packed0[3] == PackSparseVolumePageCoord(IntVec3(1, 2, 3)));
    CHECK(packed.packed1[0] == FloatBits(1.0f / 36.0f));
    CHECK(packed.packed1[1] == FloatBits(1.0f / 18.0f));
    CHECK(packed.packed1[2] == FloatBits(1.0f / 18.0f));
    CHECK(packed.packed1[3] == (5u | (2u << 16)));
}

// 추가는 배열을 복사하고 revision을 매기며, id 규칙은 다른 렌더 표와 같다.
TEST(SparseVolumeTexturePool_TableAddRemove) {
    SystemAllocator allocator;
    RenderSparseVolumeTextureTable table(allocator);
    DescStorage storage;

    REQUIRE(table.Add(Svt(2), storage.desc));
    CHECK(table.LiveCount() == 1);
    CHECK(table.IndexCount() == 3);
    CHECK(table.AtIndex(0) == nullptr);
    const RenderSparseVolumeTexture* row = table.Find(Svt(2));
    REQUIRE(row != nullptr);
    CHECK(table.AtIndex(2) == row);
    CHECK(row->revision == 1);
    CHECK(row->volumeResolution == IntVec3(32, 16, 16));
    CHECK(row->formatA == PixelFormat::R8Unorm);
    REQUIRE(row->frames.Size() == 1);
    const RenderSparseVolumeTextureFrame& frame = row->frames[0];
    CHECK(frame.MipCount() == 2);
    CHECK(frame.TileCount() == 3);
    CHECK(frame.HasRoot());
    CHECK(frame.mipPageOffsets[0] == 1 && frame.mipPageCounts[0] == 2);
    CHECK(frame.rootData.Size() == sizeof(storage.root));
    CHECK(memcmp(frame.rootData.Data(), storage.root, sizeof(storage.root)) == 0);
    // RootOnly는 streamable 바이트를 복사하지 않는다.
    CHECK(frame.streamable.IsEmpty());
    CHECK(frame.streamableBytes == storage.frame.StreamableBytes());
    CHECK(graphics::ValidateSparseVolumeTextureFrameLayout(row->FrameView(0)));
    // 소스와 미리 받기 값도 행에 있다(48.9절 3).
    CHECK(row->streamSource == &storage.source);
    CHECK(row->prefetchFrameCount == 3);
    CHECK(row->prefetchPercentageStepSize == 20.0f);
    CHECK(row->prefetchPercentageBias == 20.0f);

    // 살아 있는 index는 AlreadyExists, 지난 generation은 StaleHandle이다.
    CHECK(table.Add(Svt(2, 2), storage.desc).Error() == ErrorCode::AlreadyExists);
    CHECK(table.Find(Svt(2, 2)) == nullptr);
    CHECK(table.Remove(Svt(2, 2)).Error() == ErrorCode::StaleHandle);
    REQUIRE(table.Remove(Svt(2)));
    CHECK(table.LiveCount() == 0);
    CHECK(table.Find(Svt(2)) == nullptr);
    CHECK(table.Remove(Svt(2)).Error() == ErrorCode::StaleHandle);
    CHECK(table.Add(Svt(2), storage.desc).Error() == ErrorCode::StaleHandle);

    // 다음 generation은 새 revision으로 들어간다.
    storage.desc.residency = RenderSparseVolumeTextureResidency::AllMips;
    storage.desc.streamSource = nullptr;
    storage.frameDesc.streamable = storage.streamable;
    REQUIRE(table.Add(Svt(2, 2), storage.desc));
    row = table.Find(Svt(2, 2));
    REQUIRE(row != nullptr);
    CHECK(row->revision == 2);
    CHECK(row->residency == RenderSparseVolumeTextureResidency::AllMips);
    CHECK(row->frames[0].streamable.Size() == sizeof(storage.streamable));

    // null id와 index 한도.
    CHECK(table.Add(RenderSparseVolumeTextureId{}, storage.desc).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(table.Add(Svt(RenderIdIndexLimit), storage.desc).Error() == ErrorCode::InvalidArgument);
}

// 기술 오류는 InvalidArgument, 배열·바이트 손상은 CorruptData다(표는 그대로).
TEST(SparseVolumeTexturePool_TableValidation) {
    SystemAllocator allocator;
    RenderSparseVolumeTextureTable table(allocator);

    using Breaker = void (*)(DescStorage&);
    const Breaker invalid[] = {
        [](DescStorage& storage) { storage.desc.frames = {}; },
        [](DescStorage& storage) { storage.desc.volumeResolution = IntVec3(0, 16, 16); },
        [](DescStorage& storage) { storage.desc.streamingPoolSizeFactor = NotANumber(); },
        [](DescStorage& storage) { storage.desc.formatA = PixelFormat::BC1Unorm; },
        [](DescStorage& storage) { storage.desc.formatA = PixelFormat::Unknown; },
        [](DescStorage& storage) { storage.frameDesc.pageTableResolution = IntVec3(2, 1, 0); },
        // 미리 받기 값(48.9절 3).
        [](DescStorage& storage) { storage.desc.prefetchFrameCount = -1; },
        [](DescStorage& storage) { storage.desc.prefetchPercentageStepSize = Infinity(); },
        [](DescStorage& storage) { storage.desc.prefetchPercentageBias = NotANumber(); },
        // RootOnly인데 streamable 바이트가 있고 소스가 없다.
        [](DescStorage& storage) { storage.desc.streamSource = nullptr; },
        // AllMips인데 소스가 있다(streamable은 맞다).
        [](DescStorage& storage) {
            storage.desc.residency = RenderSparseVolumeTextureResidency::AllMips;
            storage.frameDesc.streamable = storage.streamable;
        },
    };
    for (Breaker breaker : invalid) {
        DescStorage storage;
        breaker(storage);
        CHECK(table.Add(Svt(1), storage.desc).Error() == ErrorCode::InvalidArgument);
    }

    const Breaker corrupt[] = {
        [](DescStorage& storage) { storage.frame.parentIndices[1] = SparseVolumeNoParent; },
        [](DescStorage& storage) { storage.frame.tileIndices[2] = 3; },
        [](DescStorage& storage) {
            storage.frameDesc.rootData = Span<const uint8>(storage.root, OccupancyBytes);
        },
        [](DescStorage& storage) { storage.frameDesc.streamableBytes += 1; },
        [](DescStorage& storage) { storage.frameDesc.pageTableAabbMin = IntVec3(0, 0, 1024); },
        [](DescStorage& storage) { storage.frameDesc.pageTableAabbMin = IntVec3(-1, 0, 0); },
        // AllMips인데 streamable이 비었다.
        [](DescStorage& storage) {
            storage.desc.residency = RenderSparseVolumeTextureResidency::AllMips;
            storage.desc.streamSource = nullptr;
        },
        [](DescStorage& storage) {
            static const RenderSparseVolumeMipPages many[13] = {};
            storage.frameDesc.mips = many;
        },
    };
    for (Breaker breaker : corrupt) {
        DescStorage storage;
        breaker(storage);
        CHECK(table.Add(Svt(1), storage.desc).Error() == ErrorCode::CorruptData);
    }

    CHECK(table.LiveCount() == 0);
    CHECK(table.Find(Svt(1)) == nullptr);
}

// SVT4a(48.10절 3·4): 머티리얼의 SVT 참조다. 수가 referencedSparseVolumeTextureCount와 다르면
// InvalidArgument, 살아 있지 않은 id는 NotFound(SVT 표가 없으면 null만 받는다), null은 받는다. 같은
// 값 갱신은 revision 그대로이고 바꾸면 오른다. SVT slot은 텍스처 상태를 묻지 않는다(텍스처
// Pending이어도 Draw). artifact의 SVT slot 번호가 SVT 표 크기 밖이면 쿠킹 데이터 손상(Skip
// Failed)이다.
TEST(SparseVolumeTexturePool_MaterialReferences) {
    SystemAllocator allocator;
    RenderSparseVolumeTextureTable table(allocator);
    DescStorage storage;
    REQUIRE(table.Add(Svt(2), storage.desc));
    RenderMaterialTable materials(allocator);
    materials.SetSparseVolumeTextures(&table);
    renderer_test::TestMaterialContext context;
    context.texture = RenderResourceState::Pending;
    materials.SetContext(&context.context);
    renderer_test::TestMaterial svtMaterial(allocator, renderer_test::TestMaterialOptions{});
    material::MaterialTextureSlot slot;
    slot.kind = material::MaterialTextureKind::SparseVolumeTexture;
    slot.texture = 0;
    REQUIRE(svtMaterial.ready);
    REQUIRE(svtMaterial.artifacts[0].textures.TryPushBack(slot));
    material::MaterialTextureSample sample;
    sample.kind = material::MaterialTextureSampleKind::NotSampled;
    REQUIRE(svtMaterial.artifacts[0].textureSamples.TryPushBack(sample));
    const RenderMaterialId first{SlotHandle{0, 1}};
    const RenderMaterialId second{SlotHandle{1, 1}};
    const RenderSparseVolumeTextureId live[] = {Svt(2)};
    const RenderSparseVolumeTextureId missing[] = {Svt(5)};
    const RenderSparseVolumeTextureId none[] = {RenderSparseVolumeTextureId{}};

    RenderMaterialDesc desc = svtMaterial.Desc();
    desc.sparseVolumeTextures = live;
    CHECK(materials.Add(first, desc).Error() == ErrorCode::InvalidArgument);
    desc.referencedSparseVolumeTextureCount = 1;
    desc.sparseVolumeTextures = missing;
    CHECK(materials.Add(first, desc).Error() == ErrorCode::NotFound);
    desc.sparseVolumeTextures = live;
    REQUIRE(materials.Add(first, desc));
    const RenderMaterial* material = materials.Find(first);
    REQUIRE(material != nullptr);
    CHECK(material->verdict == RenderMaterialVerdict::Draw);
    REQUIRE(material->sparseVolumeTextures.Size() == 1);
    CHECK(material->sparseVolumeTextures[0] == Svt(2));
    const uint64 revision = material->revision;

    RenderMaterialUpdate update;
    update.id = first;
    update.parameters = svtMaterial.parameters.View();
    update.textures = svtMaterial.textures.View();
    update.textureExtents = svtMaterial.textureExtents.View();
    update.sparseVolumeTextures = live;
    REQUIRE(materials.Update(update));
    CHECK(material->revision == revision);
    update.sparseVolumeTextures = none;
    REQUIRE(materials.Update(update));
    CHECK(material->revision > revision);
    CHECK(material->sparseVolumeTextures[0].IsNull());
    update.sparseVolumeTextures = missing;
    CHECK(materials.Update(update).Error() == ErrorCode::NotFound);
    update.sparseVolumeTextures = {};
    CHECK(materials.Update(update).Error() == ErrorCode::InvalidArgument);
    CHECK(material->sparseVolumeTextures[0].IsNull());

    // 렌더러가 거부한 SVT는 자원 없이 참조할 수 있고, 제거하면 다시 모르는 id다.
    CHECK(table.Refuse(Svt(2)).Error() == ErrorCode::AlreadyExists);
    CHECK(table.Refuse(RenderSparseVolumeTextureId{}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(table.Refuse(Svt(5)));
    CHECK(table.IsKnown(Svt(5)) && table.Find(Svt(5)) == nullptr);
    CHECK(table.LiveCount() == 1);
    update.sparseVolumeTextures = missing;
    REQUIRE(materials.Update(update));
    CHECK(material->sparseVolumeTextures[0] == Svt(5));
    REQUIRE(table.Remove(Svt(5)));
    CHECK(!table.IsKnown(Svt(5)));
    CHECK(table.Remove(Svt(5)).Error() == ErrorCode::StaleHandle);
    CHECK(materials.Update(update).Error() == ErrorCode::NotFound);
    REQUIRE(materials.Remove(first));

    // SVT 표가 없으면 null만 받는다.
    RenderMaterialTable bare(allocator);
    bare.SetContext(&context.context);
    CHECK(bare.Add(first, desc).Error() == ErrorCode::NotFound);
    desc.sparseVolumeTextures = none;
    REQUIRE(bare.Add(first, desc));

    // SVT slot 번호 0이 SVT 표(크기 0) 밖이다.
    RenderMaterialDesc corrupt = svtMaterial.Desc();
    REQUIRE(materials.Add(second, corrupt));
    const RenderMaterial* broken = materials.Find(second);
    REQUIRE(broken != nullptr);
    CHECK(broken->verdict == RenderMaterialVerdict::Skip);
    CHECK(broken->reason == RenderMaterialReason::Failed);
}
