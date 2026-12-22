#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/SparseVolumeTextureFormat.h>
#include <TestSupport/Test.h>

// SVT 형식 함수 시험이다(Docs/Design/Renderer 48.7절 5·48.8절 10 — GraphicsTypes): 형식 표, voxel
// 읽기/쓰기 왕복(형식 13개·성분 하나·묶음 형식 덮어쓰기)과 양자화, 좌표 묶음, span tile layout,
// 프레임 배치 검사(통과·CorruptData 경우별·InvalidArgument).
using namespace rocks;
using namespace rocks::graphics;
namespace sparse_volume_texture_format_tests_file {

namespace {

bool Near(float left, float right) noexcept {
    const float difference = left - right;
    return difference < 1e-6f && difference > -1e-6f;
}

bool SameVec(const Vec4& left, const Vec4& right) noexcept {
    return Near(left.x, right.x) && Near(left.y, right.y) && Near(left.z, right.z) &&
           Near(left.w, right.w);
}

// 2 mip(page table 2×1×1): root page 하나(tile 0)와 mip 0 page 하나(x 1, tile 1)다. A = R8Unorm.
struct ValidFrame {
    uint32 mipOffsets[2] = {1, 0};
    uint32 mipCounts[2] = {1, 1};
    uint32 pageCoords[2] = {PackSparseVolumePageCoord(IntVec3(0, 0, 0)),
                            PackSparseVolumePageCoord(IntVec3(1, 0, 0))};
    uint32 tileIndices[2] = {0, 1};
    uint32 parentIndices[2] = {SparseVolumeNoParent, 0};
    uint32 tileDataOffsets[3] = {0, SparseVolumeOccupancyBytesPerPaddedTile + 3,
                                 2 * SparseVolumeOccupancyBytesPerPaddedTile + 5};
    uint16 voxelCountsA[2] = {3, 2};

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
        view.rootBytes = tileDataOffsets[1];
        view.streamableBytes = tileDataOffsets[2] - tileDataOffsets[1];
        return view;
    }
};

} // namespace

// SVT 형식은 UE IsSupportedFormat의 12개(+ Unknown)뿐이고 voxel byte는 형식 블록 byte다.
TEST(SparseVolumeTextureFormat_FormatTable) {
    const PixelFormat supported[] = {
        PixelFormat::R8Unorm,     PixelFormat::RG8Unorm,     PixelFormat::RGBA8Unorm,
        PixelFormat::BGRA8Unorm,  PixelFormat::R16Float,     PixelFormat::RG16Float,
        PixelFormat::RGBA16Float, PixelFormat::R32Float,     PixelFormat::RG32Float,
        PixelFormat::RGBA32Float, PixelFormat::RGB10A2Unorm, PixelFormat::RG11B10Ufloat};
    const uint32 bytes[] = {1, 2, 4, 4, 2, 4, 8, 4, 8, 16, 4, 4};
    for (usize index = 0; index < sizeof(supported) / sizeof(supported[0]); ++index) {
        CHECK(IsSparseVolumeTextureFormat(supported[index]));
        CHECK(SparseVolumeVoxelBytes(supported[index]) == bytes[index]);
    }
    CHECK(IsSparseVolumeTextureFormat(PixelFormat::Unknown));
    CHECK(SparseVolumeVoxelBytes(PixelFormat::Unknown) == 0);
    const PixelFormat rejected[] = {PixelFormat::R8Uint,   PixelFormat::RGBA8UnormSrgb,
                                    PixelFormat::BC1Unorm, PixelFormat::R16Unorm,
                                    PixelFormat::D32Float, PixelFormat::RGB9E5Ufloat};
    for (PixelFormat format : rejected) {
        CHECK(!IsSparseVolumeTextureFormat(format));
        CHECK(SparseVolumeVoxelBytes(format) == 0);
    }
    CHECK(SparseVolumeOccupancyWordsPerPaddedTile == 183);
    CHECK(SparseVolumeVoxelsPerPaddedTile == 5832);
}

// 쓰고 읽으면 UE 양자화 값이다(unorm 버림, half 정확값, 묶음 형식 bit 배치).
TEST(SparseVolumeTextureFormat_VoxelRoundTrip) {
    const Vec4 value(0.25f, 0.5f, 0.75f, 1.0f);
    struct Case {
        PixelFormat format;
        Vec4 expected;
    };
    const Case cases[] = {
        {PixelFormat::R8Unorm, Vec4(63 / 255.0f, 0, 0, 0)},
        {PixelFormat::RG8Unorm, Vec4(63 / 255.0f, 127 / 255.0f, 0, 0)},
        {PixelFormat::RGBA8Unorm, Vec4(63 / 255.0f, 127 / 255.0f, 191 / 255.0f, 1.0f)},
        {PixelFormat::BGRA8Unorm, Vec4(63 / 255.0f, 127 / 255.0f, 191 / 255.0f, 1.0f)},
        {PixelFormat::R16Float, Vec4(0.25f, 0, 0, 0)},
        {PixelFormat::RG16Float, Vec4(0.25f, 0.5f, 0, 0)},
        {PixelFormat::RGBA16Float, value},
        {PixelFormat::R32Float, Vec4(0.25f, 0, 0, 0)},
        {PixelFormat::RG32Float, Vec4(0.25f, 0.5f, 0, 0)},
        {PixelFormat::RGBA32Float, value},
        {PixelFormat::RGB10A2Unorm, Vec4(255 / 1023.0f, 511 / 1023.0f, 767 / 1023.0f, 1.0f)},
        {PixelFormat::RG11B10Ufloat, Vec4(0.25f, 0.5f, 0.75f, 0.0f)},
    };
    for (const Case& one : cases) {
        uint8 bytes[32] = {};
        WriteSparseVolumeVoxel(bytes, 1, one.format, value);
        CHECK(SameVec(ReadSparseVolumeVoxel(bytes, 1, one.format), one.expected));
        CHECK(SameVec(QuantizeSparseVolumeVoxel(one.format, value), one.expected));
        // index 0은 건드리지 않는다.
        CHECK(SameVec(ReadSparseVolumeVoxel(bytes, 0, one.format), Vec4()));
    }

    // BGRA는 메모리 순서 B·G·R·A다.
    uint8 bgra[4] = {};
    WriteSparseVolumeVoxel(bgra, 0, PixelFormat::BGRA8Unorm, Vec4(1.0f, 0.0f, 0.0f, 0.0f));
    CHECK(bgra[2] == 255 && bgra[0] == 0);

    // 성분 하나만 쓴다.
    uint8 rgba[4] = {9, 9, 9, 9};
    WriteSparseVolumeVoxel(rgba, 0, PixelFormat::RGBA8Unorm, Vec4(0, 1.0f, 0, 0), 1);
    CHECK(rgba[0] == 9 && rgba[1] == 255 && rgba[2] == 9 && rgba[3] == 9);

    // 범위 밖 unorm은 자른다.
    uint8 clamped[1] = {};
    WriteSparseVolumeVoxel(clamped, 0, PixelFormat::R8Unorm, Vec4(-2.0f, 0, 0, 0));
    CHECK(clamped[0] == 0);
    WriteSparseVolumeVoxel(clamped, 0, PixelFormat::R8Unorm, Vec4(7.0f, 0, 0, 0));
    CHECK(clamped[0] == 255);

    // 묶음 형식은 덮어쓸 때 이전 bit를 지운다(UE OR 정정).
    const PixelFormat packedFormats[] = {PixelFormat::RGB10A2Unorm, PixelFormat::RG11B10Ufloat};
    for (PixelFormat format : packedFormats) {
        uint8 packed[4] = {};
        WriteSparseVolumeVoxel(packed, 0, format, Vec4(1.0f, 1.0f, 1.0f, 1.0f));
        WriteSparseVolumeVoxel(packed, 0, format, Vec4(0.0f, 0.0f, 0.0f, 0.0f));
        CHECK(SameVec(ReadSparseVolumeVoxel(packed, 0, format), Vec4()));
        WriteSparseVolumeVoxel(packed, 0, format, Vec4(1.0f, 1.0f, 1.0f, 1.0f));
        WriteSparseVolumeVoxel(packed, 0, format, Vec4(0.0f, 0.0f, 0.0f, 0.0f), 1);
        const Vec4 read = ReadSparseVolumeVoxel(packed, 0, format);
        CHECK(Near(read.x, 1.0f) && Near(read.y, 0.0f) && Near(read.z, 1.0f));
    }

    // Unknown은 읽으면 0, 쓰면 아무것도 하지 않는다.
    uint8 untouched[4] = {1, 2, 3, 4};
    WriteSparseVolumeVoxel(untouched, 0, PixelFormat::Unknown, value);
    CHECK(untouched[0] == 1 && untouched[3] == 4);
    CHECK(SameVec(ReadSparseVolumeVoxel(untouched, 0, PixelFormat::Unknown), Vec4()));
    CHECK(SameVec(QuantizeSparseVolumeVoxel(PixelFormat::Unknown, value), Vec4()));
}

// page 좌표는 11|11|10, tile 좌표는 8|8|8이다.
TEST(SparseVolumeTextureFormat_PackCoords) {
    const IntVec3 page(2047, 1234, 1023);
    CHECK(UnpackSparseVolumePageCoord(PackSparseVolumePageCoord(page)) == page);
    CHECK(PackSparseVolumePageCoord(IntVec3(1, 2, 3)) == (1u | (2u << 11u) | (3u << 22u)));
    const IntVec3 tile(255, 7, 128);
    CHECK(UnpackSparseVolumeTileCoord(PackSparseVolumeTileCoord(tile)) == tile);
    CHECK(PackSparseVolumeTileCoord(IntVec3(1, 2, 3)) == 0x00030201u);
}

// tile layout은 | occ A | occ B | voxel A | voxel B |이고 streaming tile offset은 root 크기를 뺀다.
TEST(SparseVolumeTextureFormat_TileLayout) {
    const uint32 occupancy = SparseVolumeOccupancyBytesPerPaddedTile;
    // tile 0: A 3개(2 byte)·B 2개(4 byte), tile 1: A 1개·B 0개.
    const uint32 size0 = 2 * occupancy + 3 * 2 + 2 * 4;
    const uint32 size1 = 2 * occupancy + 1 * 2;
    const uint32 offsets[] = {0, size0, size0 + size1};
    const uint16 counts[] = {3, 1};
    CHECK(SparseVolumeRootTileBytes(offsets, 1) == size0);
    CHECK(SparseVolumeRootTileBytes(Span<const uint32>(), 0) == 0);

    const SparseVolumeTextureTileLayout root =
        SparseVolumeTileLayoutOf(offsets, counts, 1, 0, 2, 4);
    CHECK(root.offset == 0 && root.size == size0);
    CHECK(root.occupancyOffsets[0] == 0 && root.occupancyOffsets[1] == occupancy);
    CHECK(root.voxelOffsets[0] == 2 * occupancy && root.voxelSizes[0] == 6);
    CHECK(root.voxelOffsets[1] == 2 * occupancy + 6 && root.voxelSizes[1] == 8);
    CHECK(root.voxelCounts[0] == 3 && root.voxelCounts[1] == 2);

    const SparseVolumeTextureTileLayout streamed =
        SparseVolumeTileLayoutOf(offsets, counts, 1, 1, 2, 4);
    CHECK(streamed.offset == 0 && streamed.size == size1);
    CHECK(streamed.voxelCounts[0] == 1 && streamed.voxelCounts[1] == 0);

    // B가 없으면 occupancy B 구획이 없다.
    const SparseVolumeTextureTileLayout onlyA =
        SparseVolumeTileLayoutOf(offsets, counts, 1, 0, 2, 0);
    CHECK(onlyA.occupancySizes[1] == 0 && onlyA.voxelOffsets[0] == occupancy);
}

// 프레임 배치 검사: 올바른 배열은 통과하고 어긋남마다 CorruptData, 형식·해상도는 InvalidArgument다.
TEST(SparseVolumeTextureFormat_FrameLayoutValidation) {
    {
        ValidFrame frame;
        CHECK(ValidateSparseVolumeTextureFrameLayout(frame.View()));
    }

    // 배열 값을 깨면 view가 그 배열로 크기 값을 다시 센다(크기 값 자체는 맞다).
    using ArrayBreaker = void (*)(ValidFrame&);
    const ArrayBreaker arrayBreakers[] = {
        [](ValidFrame& frame) { frame.mipCounts[1] = 2; },
        [](ValidFrame& frame) { frame.mipOffsets[0] = 0; },
        [](ValidFrame& frame) { frame.parentIndices[0] = 0; },
        [](ValidFrame& frame) { frame.parentIndices[1] = SparseVolumeNoParent; },
        [](ValidFrame& frame) { frame.tileIndices[0] = 1; },
        [](ValidFrame& frame) { frame.tileIndices[1] = 2; },
        // mip 0 page table은 2×1×1, mip 1은 1×1×1이다.
        [](ValidFrame& frame) {
            frame.pageCoords[1] = PackSparseVolumePageCoord(IntVec3(2, 0, 0));
        },
        [](ValidFrame& frame) {
            frame.pageCoords[0] = PackSparseVolumePageCoord(IntVec3(0, 1, 0));
        },
        [](ValidFrame& frame) { frame.tileDataOffsets[0] = 1; },
        [](ValidFrame& frame) { frame.tileDataOffsets[2] = frame.tileDataOffsets[1] - 1; },
        [](ValidFrame& frame) { frame.voxelCountsA[0] = 999; },
        // B가 없는데 남는 byte가 있다.
        [](ValidFrame& frame) { frame.tileDataOffsets[2] += 1; },
    };
    for (ArrayBreaker breaker : arrayBreakers) {
        ValidFrame frame;
        breaker(frame);
        CHECK(ValidateSparseVolumeTextureFrameLayout(frame.View()).Error() ==
              ErrorCode::CorruptData);
    }

    using ViewBreaker = void (*)(SparseVolumeTextureFrameView&);
    const ViewBreaker viewBreakers[] = {
        [](SparseVolumeTextureFrameView& view) {
            view.mipPageCounts = Span<const uint32>(view.mipPageCounts.Data(), 1);
        },
        [](SparseVolumeTextureFrameView& view) {
            view.parentIndices = Span<const uint32>(view.parentIndices.Data(), 1);
        },
        [](SparseVolumeTextureFrameView& view) {
            view.mipPageOffsets = Span<const uint32>();
            view.mipPageCounts = Span<const uint32>();
        },
        [](SparseVolumeTextureFrameView& view) { view.firstStreamingTile = 0; },
        [](SparseVolumeTextureFrameView& view) { view.rootBytes = 0; },
        [](SparseVolumeTextureFrameView& view) { view.streamableBytes += 4; },
    };
    for (ViewBreaker breaker : viewBreakers) {
        ValidFrame frame;
        SparseVolumeTextureFrameView view = frame.View();
        breaker(view);
        CHECK(ValidateSparseVolumeTextureFrameLayout(view).Error() == ErrorCode::CorruptData);
    }

    // mip이 12개를 넘으면 CorruptData다.
    {
        ValidFrame frame;
        SparseVolumeTextureFrameView view = frame.View();
        const uint32 offsets[13] = {};
        const uint32 counts[13] = {};
        view.mipPageOffsets = offsets;
        view.mipPageCounts = counts;
        CHECK(ValidateSparseVolumeTextureFrameLayout(view).Error() == ErrorCode::CorruptData);
    }

    // 형식·해상도는 InvalidArgument다.
    ValidFrame frame;
    SparseVolumeTextureFrameView badFormat = frame.View();
    badFormat.formatB = PixelFormat::BC1Unorm;
    CHECK(ValidateSparseVolumeTextureFrameLayout(badFormat).Error() == ErrorCode::InvalidArgument);
    SparseVolumeTextureFrameView noAttribute = frame.View();
    noAttribute.formatA = PixelFormat::Unknown;
    CHECK(ValidateSparseVolumeTextureFrameLayout(noAttribute).Error() ==
          ErrorCode::InvalidArgument);
    SparseVolumeTextureFrameView tooWide = frame.View();
    tooWide.pageTableResolution = IntVec3(4096, 1, 1);
    CHECK(ValidateSparseVolumeTextureFrameLayout(tooWide).Error() == ErrorCode::InvalidArgument);
    SparseVolumeTextureFrameView empty = frame.View();
    empty.pageTableResolution = IntVec3(0, 1, 1);
    CHECK(ValidateSparseVolumeTextureFrameLayout(empty).Error() == ErrorCode::InvalidArgument);
}

} // namespace sparse_volume_texture_format_tests_file
