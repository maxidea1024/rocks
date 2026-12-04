#include <Core/Memory/SystemAllocator.h>
#include <RasterCodec/RasterDecode.h>
#include <RasterCodec/RasterEncode.h>
#include <TestSupport/Test.h>

// PNG 부호화 시험이다(Docs/Design/Renderer 23.7절 RS0b4e): 형식마다 디코더 왕복이 같은 픽셀이고,
// 잘못된 입력은 InvalidArgument다.
namespace raster_encode_tests_file {

using namespace rocks;

// format으로 width × height 이미지를 만들고 byte마다 서로 다른 값을 채운다.
raster::RasterImage MakeImage(Allocator& allocator, raster::PixelFormat format, uint32 width,
                              uint32 height) noexcept {
    raster::RasterImage image(allocator);
    image.format = format;
    image.width = width;
    image.height = height;
    const usize bytes = usize{width} * height * raster::PixelBytes(format);
    for (usize index = 0; index < bytes; ++index) {
        (void)image.pixels.TryPushBack(static_cast<uint8>(index * 37 + 11));
    }

    return image;
}

TEST(RasterEncode_PngRoundTripsEveryFormat) {
    SystemAllocator allocator;
    const raster::PixelFormat formats[] = {raster::PixelFormat::G8,    raster::PixelFormat::GA8,
                                           raster::PixelFormat::RGBA8, raster::PixelFormat::G16,
                                           raster::PixelFormat::GA16,  raster::PixelFormat::RGBA16};
    for (const raster::PixelFormat format : formats) {
        const raster::RasterImage image = MakeImage(allocator, format, 7, 5);
        Array<uint8> png(allocator);
        REQUIRE(raster::EncodePng(image, allocator, png));
        raster::DecodeResult decoded(allocator);
        REQUIRE(raster::DecodePng(allocator, png.View(), {}, decoded));
        CHECK(decoded.image.format == format);
        CHECK(decoded.image.width == 7 && decoded.image.height == 5);
        CHECK(!decoded.nonSrgbSource);
        REQUIRE(decoded.image.pixels.Size() == image.pixels.Size());
        bool same = true;
        for (usize index = 0; index < image.pixels.Size(); ++index) {
            same = same && decoded.image.pixels[index] == image.pixels[index];
        }

        CHECK(same);
    }
}

TEST(RasterEncode_RejectsInvalidImages) {
    SystemAllocator allocator;
    Array<uint8> png(allocator);
    raster::RasterImage empty(allocator);
    auto invalid = raster::EncodePng(empty, allocator, png);
    CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);
    raster::RasterImage shortPixels = MakeImage(allocator, raster::PixelFormat::RGBA8, 2, 2);
    (void)shortPixels.pixels.TryPopBack();
    auto mismatch = raster::EncodePng(shortPixels, allocator, png);
    CHECK(!mismatch && mismatch.Error() == ErrorCode::InvalidArgument);
}

} // namespace raster_encode_tests_file
