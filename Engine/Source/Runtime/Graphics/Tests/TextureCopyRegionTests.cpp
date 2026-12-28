#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Graphics/DeviceTypes.h>
#include <TestSupport/Test.h>

// 텍스처 사이 사각형 복사의 규칙 시험이다(Docs/Design/VirtualTexture 4.1절). 실제로 옮긴 byte는
// Sandbox self test(TextureCopyRegionSelfTest.cpp)가 본다.
using namespace rocks;
namespace texture_copy_region_tests_file {

using namespace rocks::graphics;

namespace {

constexpr uint32 CopySide = 16;
constexpr uint32 CopyMips = 4;

DeviceCaps CopyCaps(bool reinterpret = true) noexcept {
    DeviceCaps caps;
    caps.features.textureRegionCopyReinterpret = reinterpret;
    return caps;
}

TextureDesc CopyDesc(PixelFormat format, uint32 width = CopySide, uint32 height = CopySide,
                     uint32 mips = 1) noexcept {
    TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = format;
    desc.mipLevels = mips;
    return desc;
}

TextureCopyRegion Shift(IntVec2 from, IntVec2 to, IntVec2 size) noexcept {
    TextureCopyRegion region;
    region.sourceOffset = from;
    region.destinationOffset = to;
    region.size = size;
    return region;
}

ErrorCode CopyError(const TextureDesc& destination, const TextureDesc& source,
                    const TextureCopyRegion& region, bool reinterpret = true) noexcept {
    auto layout = CheckTextureCopyRegion(CopyCaps(reinterpret), destination, source, region);
    return layout ? ErrorCode::None : layout.Error();
}

} // namespace

TEST(TextureCopyRegion_SameFormat) {
    const TextureDesc desc = CopyDesc(PixelFormat::RGBA8Unorm);
    auto layout =
        CheckTextureCopyRegion(CopyCaps(false), desc, desc, Shift({1, 2}, {11, 3}, {5, 7}));
    REQUIRE(layout);
    CHECK(!layout.Value().reinterprets);
    CHECK(layout.Value().blockColumns == 5 && layout.Value().blockRows == 7);
    CHECK(layout.Value().blockBytes == 4);
    CHECK(layout.Value().destinationWidth == 5 && layout.Value().destinationHeight == 7);
    // 크기가 다른 두 텍스처도 된다. 대상의 끝을 넘으면 안 된다.
    const TextureDesc small = CopyDesc(PixelFormat::RGBA8Unorm, 8, 8);
    CHECK(CopyError(small, desc, Shift({8, 8}, {0, 0}, {8, 8})) == ErrorCode::None);
    CHECK(CopyError(small, desc, Shift({0, 0}, {1, 0}, {8, 8})) == ErrorCode::InvalidArgument);
    CHECK(CopyError(desc, small, Shift({1, 0}, {0, 0}, {8, 8})) == ErrorCode::InvalidArgument);
}

// 위치와 크기의 경계다. 음수와 int32 끝 값이 넘쳐서 통과하지 않는다.
TEST(TextureCopyRegion_RejectsBadRectangles) {
    const TextureDesc desc = CopyDesc(PixelFormat::RGBA8Unorm);
    constexpr int32 Largest = NumericLimits<int32>::Max();
    constexpr int32 Smallest = NumericLimits<int32>::Min();
    const TextureCopyRegion rows[] = {
        Shift({0, 0}, {0, 0}, {0, 4}),        Shift({0, 0}, {0, 0}, {4, 0}),
        Shift({0, 0}, {0, 0}, {-4, 4}),       Shift({-1, 0}, {0, 0}, {4, 4}),
        Shift({0, -1}, {0, 0}, {4, 4}),       Shift({0, 0}, {-1, 0}, {4, 4}),
        Shift({0, 0}, {0, -1}, {4, 4}),       Shift({13, 0}, {0, 0}, {4, 4}),
        Shift({0, 0}, {0, 13}, {4, 4}),       Shift({0, 0}, {0, 0}, {17, 1}),
        Shift({0, 0}, {Largest, 0}, {4, 4}),  Shift({Largest, 0}, {0, 0}, {Largest, 1}),
        Shift({Smallest, 0}, {0, 0}, {4, 4}),
    };
    for (const TextureCopyRegion& region : rows) {
        CHECK(CopyError(desc, desc, region) == ErrorCode::InvalidArgument);
    }
}

TEST(TextureCopyRegion_MipsAndSlices) {
    TextureDesc source = CopyDesc(PixelFormat::RGBA8Unorm, CopySide, CopySide, CopyMips);
    TextureDesc destination = source;
    destination.dimension = TextureDimension::TextureCube;
    TextureCopyRegion region = Shift({0, 0}, {0, 0}, {4, 4});
    region.sourceMip = 2;
    region.destinationMip = 2;
    region.destinationSlice = 5;
    CHECK(CopyError(destination, source, region) == ErrorCode::None);
    region.destinationSlice = 6;
    CHECK(CopyError(destination, source, region) == ErrorCode::InvalidArgument);
    region.destinationSlice = 0;
    region.sourceSlice = 1;
    CHECK(CopyError(destination, source, region) == ErrorCode::InvalidArgument);
    region.sourceSlice = 0;
    region.sourceMip = CopyMips;
    CHECK(CopyError(destination, source, region) == ErrorCode::InvalidArgument);
    // mip 3은 2×2라 4×4가 들어가지 않는다.
    region.sourceMip = 3;
    CHECK(CopyError(destination, source, region) == ErrorCode::InvalidArgument);
}

TEST(TextureCopyRegion_RejectsResources) {
    const TextureDesc color = CopyDesc(PixelFormat::RGBA8Unorm);
    const TextureCopyRegion region = Shift({0, 0}, {0, 0}, {4, 4});
    TextureDesc multisampled = color;
    multisampled.sampleCount = 4;
    TextureDesc volume = color;
    volume.dimension = TextureDimension::Texture3D;
    volume.depth = 4;
    const TextureDesc depth = CopyDesc(PixelFormat::D32Float);
    for (const TextureDesc& desc : {multisampled, volume, depth}) {
        CHECK(CopyError(desc, desc, region) == ErrorCode::InvalidArgument);
    }

    CHECK(CopyError(volume, color, region) == ErrorCode::InvalidArgument);
    CHECK(CopyError(color, volume, region) == ErrorCode::InvalidArgument);
    // 같은 byte라도 색 형식끼리는 다른 형식으로 옮기지 않는다. sRGB 짝은 된다.
    CHECK(CopyError(color, CopyDesc(PixelFormat::R32Uint), region) == ErrorCode::InvalidArgument);
    CHECK(CopyError(CopyDesc(PixelFormat::RGBA8UnormSrgb), color, region) == ErrorCode::None);
    CHECK(CopyError(color, CopyDesc(PixelFormat::RGBA8UnormSrgb), region) == ErrorCode::None);
}

// 같은 블록 형식끼리는 블록 격자에 맞춘다. mip 끝의 잘린 블록은 두 쪽 모두 끝일 때만 된다.
TEST(TextureCopyRegion_BlockFormats) {
    const TextureDesc desc = CopyDesc(PixelFormat::BC1Unorm, 14, 16);
    auto layout =
        CheckTextureCopyRegion(CopyCaps(false), desc, desc, Shift({4, 8}, {0, 4}, {8, 4}));
    REQUIRE(layout);
    CHECK(layout.Value().blockColumns == 2 && layout.Value().blockRows == 1);
    CHECK(layout.Value().blockBytes == 8);
    CHECK(layout.Value().destinationWidth == 8 && layout.Value().destinationHeight == 4);
    CHECK(CopyError(desc, desc, Shift({2, 0}, {0, 0}, {4, 4})) == ErrorCode::InvalidArgument);
    CHECK(CopyError(desc, desc, Shift({0, 0}, {0, 2}, {4, 4})) == ErrorCode::InvalidArgument);
    CHECK(CopyError(desc, desc, Shift({0, 0}, {0, 0}, {6, 4})) == ErrorCode::InvalidArgument);
    CHECK(CopyError(desc, desc, Shift({12, 0}, {12, 4}, {2, 4})) == ErrorCode::None);
    CHECK(CopyError(desc, desc, Shift({12, 0}, {0, 4}, {2, 4})) == ErrorCode::InvalidArgument);
}

// 정수 texel 하나가 블록 하나가 된다.
TEST(TextureCopyRegion_IntegerTexelsToBlocks) {
    struct Row {
        PixelFormat block;
        PixelFormat texel;
        bool valid;
    };
    const Row rows[] = {
        {PixelFormat::BC1Unorm, PixelFormat::RG32Uint, true},
        {PixelFormat::BC1UnormSrgb, PixelFormat::RGBA16Uint, true},
        {PixelFormat::BC4Unorm, PixelFormat::RG32Uint, true},
        {PixelFormat::BC3Unorm, PixelFormat::RGBA32Uint, true},
        {PixelFormat::BC5Unorm, PixelFormat::RGBA32Uint, true},
        {PixelFormat::BC7UnormSrgb, PixelFormat::RGBA32Uint, true},
        {PixelFormat::BC1Unorm, PixelFormat::RGBA32Uint, false},
        {PixelFormat::BC5Unorm, PixelFormat::RG32Uint, false},
        {PixelFormat::BC1Unorm, PixelFormat::RGBA16Float, false},
        {PixelFormat::RGBA16Uint, PixelFormat::RG32Uint, false},
        {PixelFormat::RG32Uint, PixelFormat::BC1Unorm, false},
    };
    for (const Row& row : rows) {
        CHECK(IsBlockReinterpretCopy(row.block, row.texel) == row.valid);
        const ErrorCode error = CopyError(CopyDesc(row.block), CopyDesc(row.texel, 4, 4),
                                          Shift({0, 0}, {0, 0}, {1, 1}));
        CHECK(error == (row.valid ? ErrorCode::None : ErrorCode::InvalidArgument));
    }

    const TextureDesc blocks = CopyDesc(PixelFormat::BC1Unorm, CopySide, CopySide, CopyMips);
    const TextureDesc texels = CopyDesc(PixelFormat::RG32Uint, 4, 4);
    auto layout = CheckTextureCopyRegion(CopyCaps(), blocks, texels, Shift({1, 0}, {4, 8}, {3, 2}));
    REQUIRE(layout);
    CHECK(layout.Value().reinterprets);
    CHECK(layout.Value().blockColumns == 3 && layout.Value().blockRows == 2);
    CHECK(layout.Value().blockBytes == 8);
    CHECK(layout.Value().destinationWidth == 12 && layout.Value().destinationHeight == 8);
    CHECK(CopyError(blocks, texels, Shift({0, 0}, {2, 0}, {1, 1})) == ErrorCode::InvalidArgument);
    CHECK(CopyError(blocks, texels, Shift({0, 0}, {8, 0}, {3, 1})) == ErrorCode::InvalidArgument);
    // 블록보다 작은 mip에는 온전한 블록이 들어가지 않는다.
    TextureCopyRegion tail = Shift({0, 0}, {0, 0}, {1, 1});
    tail.destinationMip = 2;
    CHECK(CopyError(blocks, texels, tail) == ErrorCode::None);
    tail.destinationMip = 3;
    CHECK(CopyError(blocks, texels, tail) == ErrorCode::InvalidArgument);
}

// 규칙은 맞지만 장치가 못 하는 복사만 Unsupported다.
TEST(TextureCopyRegion_DeviceSupport) {
    const TextureDesc blocks = CopyDesc(PixelFormat::BC1Unorm);
    const TextureDesc texels = CopyDesc(PixelFormat::RG32Uint, 4, 4);
    CHECK(CopyError(blocks, texels, Shift({0, 0}, {0, 0}, {4, 4}), false) ==
          ErrorCode::Unsupported);
    CHECK(CopyError(blocks, texels, Shift({0, 0}, {2, 0}, {1, 1}), false) ==
          ErrorCode::InvalidArgument);
    CHECK(CopyError(blocks, blocks, Shift({0, 0}, {0, 0}, {4, 4}), false) == ErrorCode::None);
}

} // namespace texture_copy_region_tests_file
