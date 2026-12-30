#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Graphics/DeviceTypes.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace texture_region_tests_file {

using namespace rocks::graphics;

namespace {

// RGBA8 시험 텍스처의 한 변과 mip 수다.
constexpr uint32 ColorSize = 16;
constexpr uint32 ColorMips = 3;
constexpr uint32 ColorTexelBytes = 4;
// BC1 시험 텍스처(4×4 블록 8 byte)의 한 변이다. mip 2는 4×4, mip 3은 2×2(블록 하나)다.
constexpr uint32 BlockSize = 16;
constexpr uint32 BlockMips = 4;
constexpr uint32 Bc1BlockBytes = 8;

TextureDesc ColorDesc() noexcept {
    TextureDesc desc;
    desc.width = ColorSize;
    desc.height = ColorSize;
    desc.format = PixelFormat::RGBA8Unorm;
    desc.mipLevels = ColorMips;
    return desc;
}

TextureDesc BlockDesc() noexcept {
    TextureDesc desc;
    desc.width = BlockSize;
    desc.height = BlockSize;
    desc.format = PixelFormat::BC1Unorm;
    desc.mipLevels = BlockMips;
    return desc;
}

bool Rejects(const TextureDesc& desc, uint32 mip, const TextureRegion2D& region, uint64 pitch,
             uint64 bytes) noexcept {
    auto layout = CheckTextureRegion(desc, mip, region, pitch, bytes);
    return !layout && layout.Error() == ErrorCode::InvalidArgument;
}

} // namespace

TEST(TextureRegion_ColorLayout) {
    const TextureRegion2D region{3, 5, 6, 2};
    const uint64 pitch = 6 * ColorTexelBytes + 12;
    auto layout = CheckTextureRegion(ColorDesc(), 0, region, pitch, pitch + 6 * ColorTexelBytes);
    REQUIRE(layout);
    CHECK(layout.Value().blockX == 3);
    CHECK(layout.Value().blockY == 5);
    CHECK(layout.Value().blockColumns == 6);
    CHECK(layout.Value().blockRows == 2);
    CHECK(layout.Value().blockBytes == ColorTexelBytes);
    CHECK(layout.Value().rowBytes == 6 * ColorTexelBytes);

    // 마지막 행은 행 byte만 있으면 된다(원본 끝의 padding은 필요 없다).
    CHECK(Rejects(ColorDesc(), 0, region, pitch, pitch + 6 * ColorTexelBytes - 1));

    // mip 2(4×4)의 끝까지 닿는 사각형이다.
    CHECK(CheckTextureRegion(ColorDesc(), 2, TextureRegion2D{1, 1, 3, 3}, 3 * ColorTexelBytes,
                             9 * ColorTexelBytes));
}

TEST(TextureRegion_RejectsBadRegions) {
    const TextureDesc desc = ColorDesc();
    const uint64 pitch = ColorSize * ColorTexelBytes;
    const uint64 whole = pitch * ColorSize;
    CHECK(Rejects(desc, ColorMips, TextureRegion2D{0, 0, 1, 1}, pitch, whole));
    CHECK(Rejects(desc, 0, TextureRegion2D{0, 0, 0, 1}, pitch, whole));
    CHECK(Rejects(desc, 0, TextureRegion2D{0, 0, 1, 0}, pitch, whole));
    CHECK(Rejects(desc, 0, TextureRegion2D{ColorSize, 0, 1, 1}, pitch, whole));
    CHECK(Rejects(desc, 0, TextureRegion2D{8, 0, 9, 1}, pitch, whole));
    CHECK(Rejects(desc, 1, TextureRegion2D{0, 4, 1, 5}, pitch, whole));
    // 넘침: x + width가 uint32를 넘는 값도 범위 밖이다.
    CHECK(Rejects(desc, 0, TextureRegion2D{1, 0, 0xffffffffu, 1}, pitch, whole));
    // 행 간격이 행 byte보다 작다.
    CHECK(Rejects(desc, 0, TextureRegion2D{0, 0, 4, 1}, 4 * ColorTexelBytes - 1, whole));
}

// layer는 배열의 층, cube의 면(cube 배열은 cube × 6 + 면), 3D의 그 mip 깊이 면이다.
TEST(TextureRegion_LayerRange) {
    const uint64 pitch = 2 * ColorTexelBytes;
    const uint64 bytes = pitch * 2;
    const auto accepts = [=](const TextureDesc& desc, uint32 mip, uint32 layer) noexcept {
        return CheckTextureRegion(desc, mip, TextureRegion2D{0, 0, 2, 2, layer}, pitch, bytes)
            .IsOk();
    };
    CHECK(accepts(ColorDesc(), 0, 0));
    CHECK(!accepts(ColorDesc(), 0, 1));

    TextureDesc array = ColorDesc();
    array.dimension = TextureDimension::Texture2DArray;
    array.arraySize = 3;
    CHECK(accepts(array, 2, 2));
    CHECK(!accepts(array, 2, 3));

    TextureDesc cube = ColorDesc();
    cube.dimension = TextureDimension::TextureCube;
    CHECK(accepts(cube, 0, 5));
    CHECK(!accepts(cube, 0, 6));

    TextureDesc cubes = ColorDesc();
    cubes.dimension = TextureDimension::TextureCubeArray;
    cubes.arraySize = 2;
    CHECK(accepts(cubes, 0, 11));
    CHECK(!accepts(cubes, 0, 12));

    TextureDesc volume = ColorDesc();
    volume.dimension = TextureDimension::Texture3D;
    volume.depth = 4;
    CHECK(accepts(volume, 0, 3));
    CHECK(!accepts(volume, 0, 4));
    // mip 1의 깊이는 2다.
    CHECK(accepts(volume, 1, 1));
    CHECK(!accepts(volume, 1, 2));
}

TEST(TextureRegion_ArraySizeFromSlices) {
    TextureDesc desc;
    for (const TextureDimension dimension :
         {TextureDimension::Texture2D, TextureDimension::Texture2DArray,
          TextureDimension::TextureCube, TextureDimension::TextureCubeArray,
          TextureDimension::Texture3D}) {
        desc.dimension = dimension;
        const bool layered = dimension == TextureDimension::Texture2DArray ||
                             dimension == TextureDimension::TextureCubeArray;
        desc.arraySize = layered ? 3 : 1;
        CHECK(TextureArraySizeFromSlices(dimension, TextureSliceCount(desc)) == desc.arraySize);
    }
}

TEST(TextureRegion_RejectsMultisampleAndDepth) {
    const TextureRegion2D region{0, 0, 2, 2};
    const uint64 pitch = 2 * ColorTexelBytes;
    const uint64 bytes = pitch * 2;
    TextureDesc msaa = ColorDesc();
    msaa.mipLevels = 1;
    msaa.sampleCount = 4;
    CHECK(Rejects(msaa, 0, region, pitch, bytes));

    TextureDesc depth = ColorDesc();
    depth.format = PixelFormat::D32Float;
    depth.mipLevels = 1;
    CHECK(Rejects(depth, 0, region, pitch, bytes));
}

TEST(TextureRegion_BlockAlignment) {
    const TextureDesc desc = BlockDesc();
    // 블록 정렬 사각형: 블록 2×1, 행 byte 16.
    auto aligned = CheckTextureRegion(desc, 0, TextureRegion2D{4, 8, 8, 4}, 2 * Bc1BlockBytes,
                                      2 * Bc1BlockBytes);
    REQUIRE(aligned);
    CHECK(aligned.Value().blockX == 1);
    CHECK(aligned.Value().blockY == 2);
    CHECK(aligned.Value().blockColumns == 2);
    CHECK(aligned.Value().blockRows == 1);
    CHECK(aligned.Value().rowBytes == 2 * Bc1BlockBytes);

    // 시작이 블록 배수가 아니다.
    CHECK(Rejects(desc, 0, TextureRegion2D{2, 0, 4, 4}, Bc1BlockBytes, Bc1BlockBytes));
    CHECK(Rejects(desc, 0, TextureRegion2D{0, 2, 4, 4}, Bc1BlockBytes, Bc1BlockBytes));
    // 크기가 블록 배수가 아니고 mip 끝에도 닿지 않는다.
    CHECK(Rejects(desc, 0, TextureRegion2D{0, 0, 6, 4}, 2 * Bc1BlockBytes, 2 * Bc1BlockBytes));
    CHECK(Rejects(desc, 0, TextureRegion2D{0, 0, 4, 3}, Bc1BlockBytes, Bc1BlockBytes));

    // mip 3은 2×2라 블록 하나가 mip 전체다(끝에 닿으니 블록 배수가 아니어도 된다).
    auto tail =
        CheckTextureRegion(desc, 3, TextureRegion2D{0, 0, 2, 2}, Bc1BlockBytes, Bc1BlockBytes);
    REQUIRE(tail);
    CHECK(tail.Value().blockColumns == 1);
    CHECK(tail.Value().blockRows == 1);

    // 14×14 텍스처 mip 0의 오른쪽 아래 블록(12, 12)–(14, 14)도 끝에 닿는다.
    TextureDesc odd = BlockDesc();
    odd.width = BlockSize - 2;
    odd.height = BlockSize - 2;
    odd.mipLevels = 1;
    CHECK(CheckTextureRegion(odd, 0, TextureRegion2D{12, 12, 2, 2}, Bc1BlockBytes, Bc1BlockBytes));
    CHECK(Rejects(odd, 0, TextureRegion2D{8, 8, 2, 2}, Bc1BlockBytes, Bc1BlockBytes));
}

TEST(TextureRegion_CopyRowsRepacks) {
    SystemAllocator allocator;
    TextureRegionLayout layout;
    layout.blockColumns = 2;
    layout.blockRows = 3;
    layout.blockBytes = ColorTexelBytes;
    layout.rowBytes = 2 * ColorTexelBytes;
    constexpr uint64 SourcePitch = 12;
    constexpr uint64 DestinationPitch = 16;
    Array<uint8> source(allocator);
    Array<uint8> destination(allocator);
    REQUIRE(source.TryResize(static_cast<usize>(SourcePitch * layout.blockRows)));
    REQUIRE(destination.TryResize(static_cast<usize>(DestinationPitch * layout.blockRows)));
    for (usize index = 0; index < source.Size(); ++index) {
        source[index] = static_cast<uint8>(index);
    }

    for (usize index = 0; index < destination.Size(); ++index) {
        destination[index] = 0xee;
    }

    CopyTextureRegionRows(layout, source.Data(), SourcePitch, destination.Data(), DestinationPitch);
    for (uint32 row = 0; row < layout.blockRows; ++row) {
        for (uint32 column = 0; column < DestinationPitch; ++column) {
            const uint8 actual = destination[row * DestinationPitch + column];
            const uint8 expected = column < layout.rowBytes
                                       ? static_cast<uint8>(row * SourcePitch + column)
                                       : uint8{0xee};
            CHECK(actual == expected);
        }
    }
}

} // namespace texture_region_tests_file
