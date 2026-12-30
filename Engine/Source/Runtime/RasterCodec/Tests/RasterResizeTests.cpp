#include <Base/InitializerList.h>
#include <Core/Math/Color.h>
#include <Core/Memory/SystemAllocator.h>
#include <RasterCodec/RasterResize.h>
#include <TestSupport/Test.h>

// 그림 줄이기 시험이다(Docs/Design/RocksStrata 43.4.5절 4): 넓이 평균, 선형 색, 알파 무게, 부분
// 사각형, 잘못된 인자.
namespace raster_resize_tests_file {

using namespace rocks;
using raster::PixelFormat;
using raster::RasterImage;
using raster::RasterRegion;
using raster::ShrinkRgba8;

RasterImage MakeSolid(Allocator& allocator, uint32 width, uint32 height, Color color) noexcept {
    RasterImage image(allocator);
    image.format = PixelFormat::RGBA8;
    image.width = width;
    image.height = height;
    for (usize pixel = 0; pixel < usize{width} * height; ++pixel) {
        for (const uint8 value : {color.r, color.g, color.b, color.a}) {
            (void)image.pixels.TryPushBack(value);
        }
    }

    return image;
}

void SetPixel(RasterImage& image, uint32 x, uint32 y, Color color) noexcept {
    uint8* const pixel = image.pixels.Data() + (usize{y} * image.width + x) * 4;
    pixel[0] = color.r;
    pixel[1] = color.g;
    pixel[2] = color.b;
    pixel[3] = color.a;
}

Color PixelOf(const RasterImage& image, uint32 x, uint32 y) noexcept {
    const uint8* const pixel = image.pixels.Data() + (usize{y} * image.width + x) * 4;
    return {pixel[0], pixel[1], pixel[2], pixel[3]};
}

bool Near(uint8 left, uint8 right) noexcept {
    return left > right ? left - right <= 1 : right - left <= 1;
}

// 흰 화소의 비율이 linear인 회색의 sRGB 값이다.
uint8 GrayOf(float linear) noexcept {
    return LinearColor{linear, linear, linear, 1.0f}.ToSRGB().r;
}

constexpr Color OpaqueWhite{255, 255, 255, 255};
constexpr Color OpaqueBlack{0, 0, 0, 255};

TEST(RasterResize_CenteredSquare) {
    const RasterRegion wide = raster::CenteredSquare(1920, 1080);
    CHECK(wide.x == 420 && wide.y == 0 && wide.width == 1080 && wide.height == 1080);
    const RasterRegion tall = raster::CenteredSquare(3, 8);
    CHECK(tall.x == 0 && tall.y == 2 && tall.width == 3 && tall.height == 3);
    CHECK(raster::CenteredSquare(0, 5).width == 0);
}

// 색은 선형 값으로 섞는다: 흰 화소와 검은 화소가 반씩이면 128이 아니라 188이다.
TEST(RasterResize_AveragesInLinearSpace) {
    SystemAllocator allocator;
    RasterImage image = MakeSolid(allocator, 2, 2, OpaqueBlack);
    SetPixel(image, 0, 0, OpaqueWhite);
    SetPixel(image, 1, 1, OpaqueWhite);
    RasterImage small(allocator);
    REQUIRE(ShrinkRgba8(image, {0, 0, 2, 2}, 1, 1, allocator, small));
    CHECK(small.format == PixelFormat::RGBA8 && small.width == 1 && small.height == 1);
    CHECK(small.pixels.Size() == 4);
    const Color pixel = PixelOf(small, 0, 0);
    CHECK(Near(pixel.r, GrayOf(0.5f)) && pixel.r == pixel.g && pixel.g == pixel.b);
    CHECK(pixel.a == 255);
}

// 나누어떨어지지 않는 배율은 걸친 화소를 덮은 만큼만 센다.
TEST(RasterResize_SplitsPixelsBetweenTargets) {
    SystemAllocator allocator;
    RasterImage image = MakeSolid(allocator, 3, 1, OpaqueBlack);
    SetPixel(image, 1, 0, OpaqueWhite);
    RasterImage small(allocator);
    REQUIRE(ShrinkRgba8(image, {0, 0, 3, 1}, 2, 1, allocator, small));
    // 목적 화소 하나가 원본 1.5개를 덮고, 가운데 흰 화소는 반씩 나뉜다.
    CHECK(Near(PixelOf(small, 0, 0).r, GrayOf(0.5f / 1.5f)));
    CHECK(PixelOf(small, 0, 0).r == PixelOf(small, 1, 0).r);

    RasterImage column = MakeSolid(allocator, 1, 3, OpaqueBlack);
    SetPixel(column, 0, 1, OpaqueWhite);
    REQUIRE(ShrinkRgba8(column, {0, 0, 1, 3}, 1, 2, allocator, small));
    CHECK(Near(PixelOf(small, 0, 0).r, GrayOf(0.5f / 1.5f)));
    CHECK(PixelOf(small, 0, 0).r == PixelOf(small, 0, 1).r);
}

// 한 색 그림은 어떤 배율에서도 그 색이다(무게의 합이 넓이와 같다).
TEST(RasterResize_KeepsSolidColors) {
    SystemAllocator allocator;
    const Color color{40, 130, 220, 200};
    const RasterImage image = MakeSolid(allocator, 97, 53, color);
    RasterImage small(allocator);
    for (const uint32 size : {1u, 7u, 31u, 52u}) {
        REQUIRE(ShrinkRgba8(image, {0, 0, 97, 53}, size, size, allocator, small));
        for (uint32 y = 0; y < size; ++y) {
            for (uint32 x = 0; x < size; ++x) {
                const Color pixel = PixelOf(small, x, y);
                REQUIRE(Near(pixel.r, color.r) && Near(pixel.g, color.g) &&
                        Near(pixel.b, color.b) && Near(pixel.a, color.a));
            }
        }
    }
}

// 투명한 화소의 색은 섞이지 않고 알파만 평균에 든다.
TEST(RasterResize_WeightsColorsByAlpha) {
    SystemAllocator allocator;
    RasterImage image = MakeSolid(allocator, 2, 1, {255, 0, 0, 255});
    SetPixel(image, 1, 0, {0, 255, 0, 0});
    RasterImage small(allocator);
    REQUIRE(ShrinkRgba8(image, {0, 0, 2, 1}, 1, 1, allocator, small));
    const Color pixel = PixelOf(small, 0, 0);
    CHECK(pixel.r == 255 && pixel.g == 0 && pixel.b == 0);
    CHECK(Near(pixel.a, 128));

    const RasterImage clear = MakeSolid(allocator, 2, 2, {90, 90, 90, 0});
    REQUIRE(ShrinkRgba8(clear, {0, 0, 2, 2}, 1, 1, allocator, small));
    CHECK(PixelOf(small, 0, 0).a == 0 && PixelOf(small, 0, 0).r == 0);
}

// 사각형 밖의 화소는 읽지 않는다. 크기가 같으면 화소를 그대로 옮긴다.
TEST(RasterResize_UsesOnlyTheRegion) {
    SystemAllocator allocator;
    RasterImage image = MakeSolid(allocator, 6, 4, OpaqueBlack);
    for (uint32 y = 1; y < 3; ++y) {
        for (uint32 x = 2; x < 4; ++x) {
            SetPixel(image, x, y, {static_cast<uint8>(x * 10), static_cast<uint8>(y * 10), 7, 9});
        }
    }

    RasterImage cut(allocator);
    REQUIRE(ShrinkRgba8(image, {2, 1, 2, 2}, 2, 2, allocator, cut));
    for (uint32 y = 0; y < 2; ++y) {
        for (uint32 x = 0; x < 2; ++x) {
            const Color pixel = PixelOf(cut, x, y);
            CHECK(pixel.r == (x + 2) * 10 && pixel.g == (y + 1) * 10);
            CHECK(pixel.b == 7 && pixel.a == 9);
        }
    }

    for (uint32 y = 1; y < 3; ++y) {
        for (uint32 x = 2; x < 4; ++x) {
            SetPixel(image, x, y, OpaqueWhite);
        }
    }

    REQUIRE(ShrinkRgba8(image, {2, 1, 2, 2}, 1, 1, allocator, cut));
    CHECK(PixelOf(cut, 0, 0).r == 255);
}

TEST(RasterResize_RejectsBadArguments) {
    SystemAllocator allocator;
    RasterImage image = MakeSolid(allocator, 4, 4, OpaqueWhite);
    RasterImage out(allocator);
    const auto error = [&](const RasterImage& source, const RasterRegion& region, uint32 width,
                           uint32 height) noexcept {
        const Result<void> shrunk = ShrinkRgba8(source, region, width, height, allocator, out);
        return shrunk ? ErrorCode::None : shrunk.Error();
    };
    const RasterRegion whole{0, 0, 4, 4};
    CHECK(error(image, whole, 0, 1) == ErrorCode::InvalidArgument);
    CHECK(error(image, whole, 1, 0) == ErrorCode::InvalidArgument);
    CHECK(error(image, whole, 5, 4) == ErrorCode::InvalidArgument);
    CHECK(error(image, {0, 0, 0, 0}, 1, 1) == ErrorCode::InvalidArgument);
    CHECK(error(image, {2, 0, 3, 4}, 1, 1) == ErrorCode::InvalidArgument);
    CHECK(error(image, {0, 5, 1, 1}, 1, 1) == ErrorCode::InvalidArgument);
    // 더하면 넘치는 자리도 그림 밖이다.
    CHECK(error(image, {0xFFFFFFFFu, 0, 4, 4}, 1, 1) == ErrorCode::InvalidArgument);
    CHECK(ShrinkRgba8(image, whole, 2, 2, allocator, image).Error() == ErrorCode::InvalidArgument);
    (void)image.pixels.TryResize(60);
    CHECK(error(image, whole, 1, 1) == ErrorCode::InvalidArgument);
    image.format = PixelFormat::G8;
    CHECK(error(image, whole, 1, 1) == ErrorCode::InvalidArgument);
    CHECK(error(out, whole, 1, 1) == ErrorCode::InvalidArgument);
}

} // namespace raster_resize_tests_file
