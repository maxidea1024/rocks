#include <Base/InitializerList.h>
#include <Graphics/DeviceTypes.h>
#include <TestSupport/Test.h>

// mip 구간 복사 규칙(CheckTextureMipCopy)과 초기 픽셀 없는 텍스처 판정(TextureStartsEmpty)
// 시험이다(Docs/Design/TextureStreaming 5.6절).
using namespace rocks;
namespace texture_mip_copy_tests_file {

using namespace rocks::graphics;

namespace {

// 큰 쪽 텍스처의 한 변과 mip 수다. 작은 쪽은 mip 하나를 뺀 것이다.
constexpr uint32 LargeSize = 512;
constexpr uint32 LargeMips = 10;

TextureDesc SquareDesc(uint32 size, uint32 mips, PixelFormat format) noexcept {
    TextureDesc desc;
    desc.width = size;
    desc.height = size;
    desc.format = format;
    desc.mipLevels = mips;
    return desc;
}

TextureDesc Large() noexcept {
    return SquareDesc(LargeSize, LargeMips, PixelFormat::BC7UnormSrgb);
}

TextureDesc Small() noexcept {
    return SquareDesc(LargeSize / 2, LargeMips - 1, PixelFormat::BC7UnormSrgb);
}

bool Rejects(const TextureDesc& to, uint32 toMip, const TextureDesc& from, uint32 fromMip,
             uint32 count) noexcept {
    auto checked = CheckTextureMipCopy(to, toMip, from, fromMip, count);
    return !checked && checked.Error() == ErrorCode::InvalidArgument;
}

} // namespace

// 올림(작은 것 → 큰 것)과 내림(큰 것 → 작은 것)의 공유 mip 구간이다.
TEST(TextureMipCopy_AcceptsSharedMips) {
    CHECK(CheckTextureMipCopy(Large(), 1, Small(), 0, LargeMips - 1));
    CHECK(CheckTextureMipCopy(Small(), 0, Large(), 1, LargeMips - 1));
    // 구간 일부와 마지막 mip 하나(1×1)도 된다.
    CHECK(CheckTextureMipCopy(Large(), 3, Small(), 2, 4));
    CHECK(CheckTextureMipCopy(Large(), LargeMips - 1, Small(), LargeMips - 2, 1));
}

TEST(TextureMipCopy_RejectsBadRanges) {
    CHECK(Rejects(Large(), 1, Small(), 0, 0));
    CHECK(Rejects(Large(), 1, Small(), 0, LargeMips));
    CHECK(Rejects(Large(), LargeMips, Small(), 0, 1));
    CHECK(Rejects(Large(), 1, Small(), LargeMips - 1, 1));
    // 첫 mip + 수가 uint32를 넘는 값도 범위 밖이다.
    CHECK(Rejects(Large(), 1, Small(), 0, 0xffffffffu));
    CHECK(Rejects(Large(), 0xffffffffu, Small(), 0, 1));
}

// 짝이 되는 mip의 크기가 하나라도 다르면 거부한다.
TEST(TextureMipCopy_RejectsSizeMismatch) {
    CHECK(Rejects(Large(), 0, Small(), 0, 1));
    CHECK(Rejects(Large(), 2, Small(), 0, 2));
    TextureDesc wide = Small();
    wide.width *= 2;
    CHECK(Rejects(Large(), 1, wide, 0, 1));
    // 512×2와 256×2 사슬: 첫 짝(256×1과 256×2)의 높이가 다르고, 1×1에 이르면 같아진다.
    TextureDesc strip = SquareDesc(LargeSize, LargeMips, PixelFormat::RGBA8Unorm);
    strip.height = 2;
    TextureDesc shorter = strip;
    shorter.width /= 2;
    shorter.mipLevels = LargeMips - 1;
    CHECK(Rejects(strip, 1, shorter, 0, 2));
    CHECK(CheckTextureMipCopy(strip, 2, shorter, 1, LargeMips - 2));
}

TEST(TextureMipCopy_RejectsShapeMismatch) {
    TextureDesc format = Small();
    format.format = PixelFormat::BC7Unorm;
    CHECK(Rejects(Large(), 1, format, 0, 1));

    TextureDesc layered = Small();
    layered.dimension = TextureDimension::Texture2DArray;
    CHECK(Rejects(Large(), 1, layered, 0, 1));

    TextureDesc largeArray = Large();
    largeArray.dimension = TextureDimension::Texture2DArray;
    largeArray.arraySize = 3;
    layered.arraySize = 2;
    CHECK(Rejects(largeArray, 1, layered, 0, 1));
    layered.arraySize = 3;
    CHECK(CheckTextureMipCopy(largeArray, 1, layered, 0, LargeMips - 1));

    TextureDesc largeCube = Large();
    largeCube.dimension = TextureDimension::TextureCube;
    TextureDesc smallCube = Small();
    smallCube.dimension = TextureDimension::TextureCube;
    CHECK(CheckTextureMipCopy(largeCube, 1, smallCube, 0, LargeMips - 1));
}

// 3D는 깊이도 mip마다 줄고 짝의 깊이가 같아야 한다.
TEST(TextureMipCopy_ComparesVolumeDepth) {
    TextureDesc large = SquareDesc(16, 4, PixelFormat::RGBA8Unorm);
    large.dimension = TextureDimension::Texture3D;
    large.depth = 8;
    TextureDesc small = SquareDesc(8, 3, PixelFormat::RGBA8Unorm);
    small.dimension = TextureDimension::Texture3D;
    small.depth = 4;
    CHECK(CheckTextureMipCopy(large, 1, small, 0, 3));
    small.depth = 8;
    CHECK(Rejects(large, 1, small, 0, 1));
}

TEST(TextureMipCopy_RejectsUnsupportedKinds) {
    const TextureDesc plain = SquareDesc(64, 1, PixelFormat::RGBA8Unorm);
    CHECK(CheckTextureMipCopy(plain, 0, plain, 0, 1));

    TextureDesc storage = plain;
    storage.usage = TextureUsage::Storage;
    CHECK(CheckTextureMipCopy(storage, 0, plain, 0, 1));

    TextureDesc target = plain;
    target.usage = TextureUsage::RenderTarget;
    CHECK(Rejects(target, 0, plain, 0, 1));
    CHECK(Rejects(plain, 0, target, 0, 1));

    TextureDesc msaa = target;
    msaa.sampleCount = 4;
    CHECK(Rejects(msaa, 0, msaa, 0, 1));

    TextureDesc depth = plain;
    depth.format = PixelFormat::D32Float;
    CHECK(Rejects(depth, 0, depth, 0, 1));
}

TEST(TextureStartsEmpty_FollowsUsageAndDeferredContents) {
    TextureDesc desc = SquareDesc(64, 1, PixelFormat::RGBA8Unorm);
    CHECK(!TextureStartsEmpty(desc));
    desc.deferredContents = true;
    CHECK(TextureStartsEmpty(desc));
    CHECK(ValidateTextureDesc(desc));
    desc.deferredContents = false;
    for (const TextureUsage usage : {TextureUsage::RenderTarget, TextureUsage::DepthStencil,
                                     TextureUsage::Storage, TextureUsage::CopyDestination}) {
        desc.usage = usage;
        CHECK(TextureStartsEmpty(desc));
    }
}

} // namespace texture_mip_copy_tests_file
