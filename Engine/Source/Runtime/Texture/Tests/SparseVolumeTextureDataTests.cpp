#include <AssetRuntime/Package.generated.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTextureData.generated.h>
#include <Texture/SparseVolumeTextureFrame.generated.h>
#include <Texture/Texture.module.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Object/ModuleRegistration.h>
#include <TestSupport/Test.h>
#include <Texture/SparseVolumeTexture.h>
#include <Texture/SparseVolumeTextureData.h>
#include <Texture/Texture.h>

#include <string.h>

// SVT 쿠킹 데이터 시험이다(Docs/Design/Renderer 48.7절 5 — Texture): header 식(AABB 올림·맞춤·
// mip 수·검증 오류), streaming overload, 프레임 검증(CorruptData 경우별), 등록 형태와 UE
// 기본값. 형식·voxel·좌표·배열 검사는 GraphicsTypes SparseVolumeTextureFormatTests다.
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
    REQUIRE(frame.topology.parentIndices.TryPushBack(graphics::SparseVolumeNoParent));
    const uint32 tileBytes = graphics::SparseVolumeOccupancyBytesPerPaddedTile + 3;
    REQUIRE(frame.streaming.tileDataOffsets.TryPushBack(0u));
    REQUIRE(frame.streaming.tileDataOffsets.TryPushBack(tileBytes));
    REQUIRE(frame.streaming.voxelCountsA.TryPushBack(uint16(3)));
    frame.streaming.firstStreamingTile = 1;
    REQUIRE(frame.rootData.TryResize(tileBytes));
    frame.streamableBytes = 0;
}

} // namespace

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

// Texture overload는 streaming 배열로 GraphicsTypes tile layout을 부른다(자세한 경우는
// SparseVolumeTextureFormatTests).
TEST(SparseVolumeTexture_TileLayout) {
    SystemAllocator allocator;
    SparseVolumeTextureTileStreaming streaming(allocator);
    const uint32 occupancy = graphics::SparseVolumeOccupancyBytesPerPaddedTile;
    const uint32 size0 = occupancy + 3 * 2;
    REQUIRE(streaming.tileDataOffsets.TryPushBack(0u));
    REQUIRE(streaming.tileDataOffsets.TryPushBack(size0));
    REQUIRE(streaming.voxelCountsA.TryPushBack(uint16(3)));
    streaming.firstStreamingTile = 1;
    CHECK(SparseVolumeTileCount(streaming) == 1);
    CHECK(SparseVolumeRootTileBytes(streaming) == size0);
    const graphics::SparseVolumeTextureTileLayout root =
        SparseVolumeTileLayoutOf(streaming, 0, 2, 0);
    CHECK(root.size == size0 && root.voxelOffsets[0] == occupancy && root.voxelCounts[0] == 3);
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
        // page가 둘인 page table에는 mip이 둘 있어야 한다(위 mip이 빠진 데이터).
        [](SparseVolumeTextureFrameData& frame) {
            frame.header.pageTableResolution = IntVec3(2, 1, 1);
        },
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
        // 프레임은 struct라 값 타입으로 연다(Acquire는 클래스만).
        auto frame = types.AcquireValueType(TypeIdOf<SparseVolumeTextureFrame>(), TypeKind::Struct);
        REQUIRE(base);
        REQUIRE(staticSvt);
        REQUIRE(animated);
        REQUIRE(frame);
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
