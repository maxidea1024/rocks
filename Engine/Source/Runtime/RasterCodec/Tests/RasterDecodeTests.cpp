#include <Core/Memory/SystemAllocator.h>
#include <RasterCodec/RasterDecode.h>
#include <TestSupport/Test.h>

// 런타임 래스터 디코더의 공개 API 시험이다(원격 이미지와 에디터 임포트가 함께 쓴다 — 임포트 쪽
// 형식별 시험은 ImageCodec ImageDecode_*).
namespace raster_decode_tests_file {

using namespace rocks;

// 1×1 RGBA8 PNG(200, 101, 33, 129)다(Rocks.ToolTests RemoteImageTests와 같은 기준 이미지).
constexpr uint8 RgbaPng[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48,
    0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00,
    0x00, 0x1f, 0x15, 0xc4, 0x89, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x44, 0x41, 0x54, 0x78,
    0x9c, 0x63, 0x38, 0x91, 0xaa, 0xd8, 0x08, 0x00, 0x05, 0x17, 0x01, 0xd0, 0x5a, 0xa4,
    0xd8, 0x5f, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};

// 1×1 baseline JPEG, 중립 회색(128) DC 블록 하나다.
constexpr uint8 GrayJpeg[] = {
    0xff, 0xd8, 0xff, 0xdb, 0x00, 0x43, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0xff, 0xc0, 0x00, 0x0b, 0x08, 0x00, 0x01, 0x00, 0x01,
    0x01, 0x01, 0x11, 0x00, 0xff, 0xc4, 0x00, 0x26, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x01, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xda, 0x00, 0x08,
    0x01, 0x01, 0x00, 0x00, 0x3f, 0x00, 0x3f, 0xff, 0xd9,
};

TEST(RasterDecode_PngAndJpegDecodeToExpectedFormats) {
    SystemAllocator allocator;
    raster::DecodeResult png(allocator);
    REQUIRE(raster::DecodePng(allocator, RgbaPng, {}, png));
    CHECK(png.image.format == raster::PixelFormat::RGBA8);
    REQUIRE(png.image.width == 1 && png.image.height == 1 && png.image.pixels.Size() == 4);
    CHECK(png.image.pixels[0] == 200 && png.image.pixels[1] == 101 && png.image.pixels[2] == 33 &&
          png.image.pixels[3] == 129);
    CHECK(png.failure.code == raster::Diagnostic::None);

    raster::DecodeResult jpeg(allocator);
    REQUIRE(raster::DecodeJpeg(allocator, GrayJpeg, {}, jpeg));
    CHECK(jpeg.image.format == raster::PixelFormat::G8);
    REQUIRE(jpeg.image.width == 1 && jpeg.image.height == 1 && jpeg.image.pixels.Size() == 1);
    CHECK(jpeg.image.pixels[0] == 128);
}

// 한도를 넘는 결과는 InvalidSource · CapacityExceeded이고 이미지는 비어 있다.
TEST(RasterDecode_LimitsRejectBeforeAllocation) {
    SystemAllocator allocator;
    raster::DecodeResult png(allocator);
    auto small = raster::DecodePng(allocator, RgbaPng, {.maxDimension = 0}, png);
    CHECK(small.Error() == ErrorCode::CapacityExceeded);
    CHECK(png.failure.code == raster::Diagnostic::InvalidSource);
    CHECK(png.image.pixels.IsEmpty());

    raster::DecodeResult jpeg(allocator);
    auto tiny = raster::DecodeJpeg(allocator, GrayJpeg, {.maxPixelBytes = 0}, jpeg);
    CHECK(tiny.Error() == ErrorCode::CapacityExceeded);
    CHECK(jpeg.failure.code == raster::Diagnostic::InvalidSource);
}

// 잘리거나 깨진 바이트는 CorruptData · InvalidSource다(형식 판별이 맞아도).
TEST(RasterDecode_TruncatedSourcesAreCorrupt) {
    SystemAllocator allocator;
    raster::DecodeResult png(allocator);
    auto truncated =
        raster::DecodePng(allocator, Span<const uint8>(RgbaPng, sizeof(RgbaPng) - 20), {}, png);
    CHECK(truncated.Error() == ErrorCode::CorruptData);
    CHECK(png.failure.code == raster::Diagnostic::InvalidSource);

    raster::DecodeResult jpeg(allocator);
    auto cut =
        raster::DecodeJpeg(allocator, Span<const uint8>(GrayJpeg, sizeof(GrayJpeg) - 40), {}, jpeg);
    CHECK(!cut);
    CHECK(jpeg.failure.code == raster::Diagnostic::InvalidSource);
}

TEST(RasterDecode_FormatSizes) {
    CHECK(raster::PixelBytes(raster::PixelFormat::G8) == 1);
    CHECK(raster::PixelBytes(raster::PixelFormat::GA16) == 4);
    CHECK(raster::PixelBytes(raster::PixelFormat::RGBA16) == 8);
    CHECK(raster::ChannelCount(raster::PixelFormat::GA8) == 2);
    CHECK(raster::BytesPerChannel(raster::PixelFormat::G16) == 2);
    CHECK(raster::PixelBytes(raster::PixelFormat::Invalid) == 0);
}

} // namespace raster_decode_tests_file
