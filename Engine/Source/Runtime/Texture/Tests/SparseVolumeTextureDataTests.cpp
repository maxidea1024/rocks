#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTextureData.generated.h>
#include <Texture/Texture.module.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Object/ModuleRegistration.h>
#include <TestSupport/Test.h>
#include <Texture/SparseVolumeTexture.h>
#include <Texture/SparseVolumeTextureData.h>

#include <string.h>

// SVT 쿠킹 데이터 시험이다(Docs/Design/Renderer 48.7절 5 — Texture): 형식 표, voxel 읽기/쓰기
// 왕복(형식 13개·성분 하나·묶음 형식 덮어쓰기), 좌표 묶음, header 식(AABB 올림·맞춤·mip 수·검증
// 오류), tile layout, 프레임 검증(CorruptData 경우별), 등록 형태와 UE 기본값.
using namespace rocks;
namespace sparse_volume_texture_data_tests_file {

using graphics::PixelFormat;

namespace {

bool Near(float left, float right) noexcept {
    const float difference = left - right;
    return difference < 1e-6f && difference > -1e-6f;
}

bool SameVec(const Vec4& left, const Vec4& right) noexcept {
    return Near(left.x, right.x) && Near(left.y, right.y) && Near(left.z, right.z) &&
           Near(left.w, right.w);
}

// 1 mip·1 page·root tile 하나(A = R8Unorm, voxel 3개)인 올바른 프레임이다.
void MakeValidFrame(SparseVolumeTextureFrameData& frame) noexcept {
    frame.header =
        MakeSparseVolumeTextureHeader(IntVec3(0, 0, 0), IntVec3(16, 16, 16), PixelFormat::R8Unorm,
                                      PixelFormat::Unknown, Vec4(), Vec4());
    frame.mipCount = 1;
    REQUIRE(frame.topology.mips.TryResize(1));
    frame.topology.mips[0].pageOffset = 0;
    frame.topology.mips[0].pageCount = 1;
    REQUIRE(frame.topology.pageCoords.TryPushBack(0u));
    REQUIRE(frame.topology.tileIndices.TryPushBack(0u));
    REQUIRE(frame.topology.parentIndices.TryPushBack(SparseVolumeNoParent));
    const uint32 tileBytes = SparseVolumeOccupancyBytesPerPaddedTile + 3;
    REQUIRE(frame.streaming.tileDataOffsets.TryPushBack(0u));
    REQUIRE(frame.streaming.tileDataOffsets.TryPushBack(tileBytes));
    REQUIRE(frame.streaming.voxelCountsA.TryPushBack(uint16(3)));
    frame.streaming.firstStreamingTile = 1;
    REQUIRE(frame.rootData.TryResize(tileBytes));
    frame.streamableBytes = 0;
}

} // namespace

// SVT 형식은 UE IsSupportedFormat의 12개(+ Unknown)뿐이고 voxel byte는 형식 블록 byte다.
TEST(SparseVolumeTexture_FormatTable) {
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
TEST(SparseVolumeTexture_VoxelRoundTrip) {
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
}

// page 좌표는 11|11|10, tile 좌표는 8|8|8이다.
TEST(SparseVolumeTexture_PackCoords) {
    const IntVec3 page(2047, 1234, 1023);
    CHECK(UnpackSparseVolumePageCoord(PackSparseVolumePageCoord(page)) == page);
    CHECK(PackSparseVolumePageCoord(IntVec3(1, 2, 3)) == (1u | (2u << 11u) | (3u << 22u)));
    const IntVec3 tile(255, 7, 128);
    CHECK(UnpackSparseVolumeTileCoord(PackSparseVolumeTileCoord(tile)) == tile);
    CHECK(PackSparseVolumeTileCoord(IntVec3(1, 2, 3)) == 0x00030201u);
}

// header: page AABB는 16 단위 올림·2의 거듭제곱 해상도, 맞춤은 2^(mip − 1) 배수 내림, 검증 오류.
TEST(SparseVolumeTexture_Header) {
    const SparseVolumeTextureHeader header = MakeSparseVolumeTextureHeader(
        IntVec3(0, 0, 0), IntVec3(40, 20, 10), PixelFormat::R16Float, PixelFormat::RGBA8Unorm,
        Vec4(1, 2, 3, 4), Vec4(0.5f, 0, 0, 1));
    CHECK(header.virtualResolution == IntVec3(40, 20, 10));
    CHECK(header.pageTableAabbMin == IntVec3(0, 0, 0));
    CHECK(header.pageTableResolution == IntVec3(4, 2, 1));
    CHECK(header.pageTableAabbMax == IntVec3(4, 2, 1));
    CHECK(SparseVolumeAttributeFormat(header, 0) == PixelFormat::R16Float);
    CHECK(SparseVolumeAttributeFormat(header, 1) == PixelFormat::RGBA8Unorm);
    CHECK(SameVec(SparseVolumeAttributeFallback(header, 0), Vec4(1, 2, 3, 4)));
    CHECK(ValidateSparseVolumeTextureHeader(header));
    CHECK(SparseVolumeTextureMipCount(IntVec3(0, 0, 0), IntVec3(40, 20, 10)) == 3);
    CHECK(SparseVolumeTextureMipCount(IntVec3(0, 0, 0), IntVec3(16, 16, 16)) == 1);
    CHECK(SparseVolumeTextureMipCount(IntVec3(0, 0, 0), IntVec3(17, 1, 1)) == 2);

    // 최소가 page 경계가 아니면 page 최소는 내림이다.
    SparseVolumeTextureHeader offset =
        MakeSparseVolumeTextureHeader(IntVec3(20, 0, 0), IntVec3(40, 16, 16), PixelFormat::R8Unorm,
                                      PixelFormat::Unknown, Vec4(), Vec4());
    CHECK(offset.pageTableAabbMin == IntVec3(1, 0, 0));
    CHECK(offset.pageTableResolution == IntVec3(2, 1, 1));
    REQUIRE(AlignSparseVolumeTextureHeader(offset, 3));
    CHECK(offset.pageTableAabbMin == IntVec3(0, 0, 0));
    CHECK(offset.pageTableResolution == IntVec3(4, 1, 1));
    CHECK(offset.pageTableAabbMax == IntVec3(4, 1, 1));
    REQUIRE(AlignSparseVolumeTextureHeader(offset, 1));
    CHECK(offset.pageTableAabbMin == IntVec3(1, 0, 0));
    CHECK(AlignSparseVolumeTextureHeader(offset, 0).Error() == ErrorCode::InvalidArgument);
    CHECK(AlignSparseVolumeTextureHeader(offset, 32).Error() == ErrorCode::InvalidArgument);

    SparseVolumeTextureHeader badFormat = header;
    badFormat.formatB = uint8(graphics::PixelFormatNumber(PixelFormat::BC1Unorm));
    CHECK(ValidateSparseVolumeTextureHeader(badFormat).Error() == ErrorCode::InvalidArgument);
    badFormat.formatB = 250;
    CHECK(ValidateSparseVolumeTextureHeader(badFormat).Error() == ErrorCode::InvalidArgument);
    SparseVolumeTextureHeader tooWide = header;
    tooWide.pageTableResolution = IntVec3(4096, 1, 1);
    CHECK(ValidateSparseVolumeTextureHeader(tooWide).Error() == ErrorCode::InvalidArgument);
    SparseVolumeTextureHeader tooBig = header;
    tooBig.pageTableResolution = IntVec3(2048, 2048, 129);
    CHECK(ValidateSparseVolumeTextureHeader(tooBig).Error() == ErrorCode::InvalidArgument);
    SparseVolumeTextureHeader fits = header;
    fits.pageTableResolution = IntVec3(2048, 2048, 128);
    CHECK(ValidateSparseVolumeTextureHeader(fits));
}

// tile layout은 | occ A | occ B | voxel A | voxel B |이고 streaming tile offset은 root 크기를 뺀다.
TEST(SparseVolumeTexture_TileLayout) {
    SystemAllocator allocator;
    SparseVolumeTextureTileStreaming streaming(allocator);
    const uint32 occupancy = SparseVolumeOccupancyBytesPerPaddedTile;
    // tile 0: A 3개(2 byte)·B 2개(4 byte), tile 1: A 1개·B 0개.
    const uint32 size0 = 2 * occupancy + 3 * 2 + 2 * 4;
    const uint32 size1 = 2 * occupancy + 1 * 2;
    REQUIRE(streaming.tileDataOffsets.TryPushBack(0u));
    REQUIRE(streaming.tileDataOffsets.TryPushBack(size0));
    REQUIRE(streaming.tileDataOffsets.TryPushBack(size0 + size1));
    REQUIRE(streaming.voxelCountsA.TryPushBack(uint16(3)));
    REQUIRE(streaming.voxelCountsA.TryPushBack(uint16(1)));
    streaming.firstStreamingTile = 1;
    CHECK(SparseVolumeTileCount(streaming) == 2);
    CHECK(SparseVolumeRootTileBytes(streaming) == size0);

    const SparseVolumeTextureTileLayout root = SparseVolumeTileLayoutOf(streaming, 0, 2, 4);
    CHECK(root.offset == 0 && root.size == size0);
    CHECK(root.occupancyOffsets[0] == 0 && root.occupancyOffsets[1] == occupancy);
    CHECK(root.voxelOffsets[0] == 2 * occupancy && root.voxelSizes[0] == 6);
    CHECK(root.voxelOffsets[1] == 2 * occupancy + 6 && root.voxelSizes[1] == 8);
    CHECK(root.voxelCounts[0] == 3 && root.voxelCounts[1] == 2);

    const SparseVolumeTextureTileLayout streamed = SparseVolumeTileLayoutOf(streaming, 1, 2, 4);
    CHECK(streamed.offset == 0 && streamed.size == size1);
    CHECK(streamed.voxelCounts[0] == 1 && streamed.voxelCounts[1] == 0);

    // B가 없으면 occupancy B 구획이 없다.
    const SparseVolumeTextureTileLayout onlyA = SparseVolumeTileLayoutOf(streaming, 0, 2, 0);
    CHECK(onlyA.occupancySizes[1] == 0 && onlyA.voxelOffsets[0] == occupancy);
}

// 프레임 검증: 올바른 프레임은 통과하고 어긋남마다 CorruptData(header는 InvalidArgument)다.
TEST(SparseVolumeTexture_FrameValidation) {
    SystemAllocator allocator;
    {
        SparseVolumeTextureFrameData frame(allocator);
        MakeValidFrame(frame);
        CHECK(ValidateSparseVolumeTextureFrame(frame));
    }

    using Breaker = void (*)(SparseVolumeTextureFrameData&);
    const Breaker corrupt[] = {
        [](SparseVolumeTextureFrameData& frame) { frame.mipCount = 2; },
        [](SparseVolumeTextureFrameData& frame) { frame.topology.parentIndices.Clear(); },
        [](SparseVolumeTextureFrameData& frame) { frame.topology.mips[0].pageCount = 2; },
        [](SparseVolumeTextureFrameData& frame) { frame.topology.mips[0].pageOffset = 1; },
        [](SparseVolumeTextureFrameData& frame) { frame.topology.parentIndices[0] = 0; },
        [](SparseVolumeTextureFrameData& frame) { frame.topology.tileIndices[0] = 1; },
        [](SparseVolumeTextureFrameData& frame) { frame.streaming.tileDataOffsets[0] = 1; },
        [](SparseVolumeTextureFrameData& frame) { frame.streaming.firstStreamingTile = 0; },
        [](SparseVolumeTextureFrameData& frame) { frame.rootData.Clear(); },
        [](SparseVolumeTextureFrameData& frame) { frame.streamableBytes = 4; },
        [](SparseVolumeTextureFrameData& frame) { frame.streaming.voxelCountsA[0] = 999; },
        [](SparseVolumeTextureFrameData& frame) {
            // B가 없는데 남는 byte가 있다.
            frame.streaming.tileDataOffsets[1] += 1;
            REQUIRE(frame.rootData.TryPushBack(uint8(0)));
        },
    };
    for (Breaker breaker : corrupt) {
        SparseVolumeTextureFrameData frame(allocator);
        MakeValidFrame(frame);
        breaker(frame);
        CHECK(ValidateSparseVolumeTextureFrame(frame).Error() == ErrorCode::CorruptData);
    }

    SparseVolumeTextureFrameData badHeader(allocator);
    MakeValidFrame(badHeader);
    badHeader.header.formatA = uint8(graphics::PixelFormatNumber(PixelFormat::BC1Unorm));
    CHECK(ValidateSparseVolumeTextureFrame(badHeader).Error() == ErrorCode::InvalidArgument);
}

// 등록 형태: SparseVolumeTexture는 추상 Asset 파생, Static·Animated는 구체 클래스이고 기본값은 UE
// 생성자 값이다.
TEST(SparseVolumeTexture_RegistrationAndDefaults) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterTextureTypes(registration));
    {
        auto base = types.Acquire(TypeIdOf<SparseVolumeTexture>());
        auto staticSvt = types.Acquire(TypeIdOf<StaticSparseVolumeTexture>());
        auto animated = types.Acquire(TypeIdOf<AnimatedSparseVolumeTexture>());
        auto frame = types.Acquire(TypeIdOf<SparseVolumeTextureFrameData>());
        REQUIRE(base && staticSvt && animated && frame);
        CHECK(HasFlag(base.Value().Schema().flags, TypeFlags::Abstract));
        CHECK(!HasFlag(staticSvt.Value().Schema().flags, TypeFlags::Abstract));
        CHECK(base.Value().Schema().baseType == TypeIdOf<Asset>());
        CHECK(staticSvt.Value().Schema().baseType == TypeIdOf<SparseVolumeTexture>());
        CHECK(animated.Value().Schema().baseType == TypeIdOf<SparseVolumeTexture>());
    }
    CHECK(registration.Unregister());
    CHECK(types.Shutdown());

    StaticSparseVolumeTexture svt(allocator);
    CHECK(svt.FrameCount() == 0);
    CHECK(svt.mipCount == 0 && svt.formatA == 0 && svt.formatB == 0);
    CHECK(svt.addressX == TextureAddress::Wrap && svt.addressY == TextureAddress::Wrap &&
          svt.addressZ == TextureAddress::Wrap);
    CHECK(svt.streamingPoolSizeFactor == 3.0f);
    CHECK(svt.prefetchFrameCount == 3);
    CHECK(svt.prefetchPercentageStepSize == 20.0f);
    CHECK(svt.prefetchPercentageBias == 20.0f);
}

} // namespace sparse_volume_texture_data_tests_file
