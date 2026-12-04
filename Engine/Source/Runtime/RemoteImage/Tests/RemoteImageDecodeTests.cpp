#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 디코드 변환 helper는 모듈 내부(detail)다 — 단일 실행 파일 구성에서만 직접 시험한다.
#if ROCKS_MONOLITHIC
#include <RemoteImage/Private/RemoteImageDecode.h>

namespace remote_image_decode_tests_file {

using namespace rocks;
using namespace rocks::image;

constexpr usize Rgba = 4;

// 16비트 채널은 가장 가까운 8비트로 반올림한다((v + 128) / 257). 회색은 세 색 칸에 복사하고 알파가
// 없으면 불투명이다.
TEST(RemoteImageDecode_ConvertsEveryFormatToRgba8) {
    uint8 out[2 * Rgba]{};

    constexpr uint8 g8[] = {7, 250};
    REQUIRE(image::detail::ConvertToRgba8(raster::PixelFormat::G8, g8, 2, out));
    CHECK(out[0] == 7 && out[1] == 7 && out[2] == 7 && out[3] == 255);
    CHECK(out[4] == 250 && out[7] == 255);

    constexpr uint8 ga8[] = {50, 200, 9, 0};
    REQUIRE(image::detail::ConvertToRgba8(raster::PixelFormat::GA8, ga8, 2, out));
    CHECK(out[0] == 50 && out[1] == 50 && out[2] == 50 && out[3] == 200);
    CHECK(out[4] == 9 && out[7] == 0);

    // little-endian 16비트: 0xFFFF → 255, 25700(= 100 × 257) → 100, 0x0000 → 0, 129 → 1(반올림
    // 경계).
    constexpr uint8 g16[] = {0xff, 0xff, 0x64, 0x64};
    REQUIRE(image::detail::ConvertToRgba8(raster::PixelFormat::G16, g16, 2, out));
    CHECK(out[0] == 255 && out[3] == 255);
    CHECK(out[4] == 100 && out[5] == 100 && out[6] == 100 && out[7] == 255);

    constexpr uint8 ga16[] = {0x00, 0x00, 0x81, 0x00, 0xff, 0xff, 0x00, 0x00};
    REQUIRE(image::detail::ConvertToRgba8(raster::PixelFormat::GA16, ga16, 2, out));
    CHECK(out[0] == 0 && out[3] == 1);
    CHECK(out[4] == 255 && out[7] == 0);

    constexpr uint8 rgba16[] = {0xff, 0xff, 0x64, 0x64, 0x00, 0x00, 0x7f, 0x00,
                                0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff};
    REQUIRE(image::detail::ConvertToRgba8(raster::PixelFormat::RGBA16, rgba16, 2, out));
    CHECK(out[0] == 255 && out[1] == 100 && out[2] == 0 && out[3] == 0);
    CHECK(out[4] == 0 && out[5] == 0 && out[6] == 255 && out[7] == 255);
}

TEST(RemoteImageDecode_ConvertRejectsInvalidInput) {
    uint8 out[Rgba]{};
    constexpr uint8 one[] = {1};
    CHECK(image::detail::ConvertToRgba8(raster::PixelFormat::Invalid, one, 1, out).Error() ==
          ErrorCode::Unsupported);
    CHECK(image::detail::ConvertToRgba8(raster::PixelFormat::GA8, one, 1, out).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(image::detail::ConvertToRgba8(raster::PixelFormat::G8, one, 2, out).Error() ==
          ErrorCode::InvalidArgument);
}

// 축소는 알파로 가중한다: 불투명 빨강과 완전 투명 파랑의 평균은 반투명 빨강이다(파랑이 번지지
// 않는다).
TEST(RemoteImageDecode_ThumbnailWeightsColorByAlpha) {
    SystemAllocator allocator;
    auto budget = SharedPtr<BudgetAllocator>::TryMake(allocator, allocator, 1024 * 1024);
    REQUIRE(budget);
    image::detail::RemoteImagePixels pixels(budget.Value(), Array<uint8>(allocator));
    constexpr uint8 source[] = {255, 0, 0, 255, 0, 0, 255, 0};
    REQUIRE(pixels.rgba.TryAppend(source));
    pixels.width = 2;
    pixels.height = 1;
    REQUIRE(image::detail::MakeThumbnail(1, pixels));
    REQUIRE(pixels.width == 1 && pixels.height == 1 && pixels.rgba.Size() == Rgba);
    CHECK(pixels.rgba[0] == 255 && pixels.rgba[1] == 0 && pixels.rgba[2] == 0);
    CHECK(pixels.rgba[3] == 128);

    // 완전히 투명한 영역은 색 0이다(나눌 알파가 없다).
    constexpr uint8 clear[] = {10, 20, 30, 0, 40, 50, 60, 0};
    pixels.rgba.Clear();
    REQUIRE(pixels.rgba.TryAppend(clear));
    pixels.width = 2;
    pixels.height = 1;
    REQUIRE(image::detail::MakeThumbnail(1, pixels));
    CHECK(pixels.rgba[0] == 0 && pixels.rgba[1] == 0 && pixels.rgba[2] == 0 && pixels.rgba[3] == 0);

    // 한도가 0이거나 이미 작으면 그대로 둔다.
    REQUIRE(image::detail::MakeThumbnail(0, pixels));
    REQUIRE(image::detail::MakeThumbnail(4, pixels));
    CHECK(pixels.width == 1 && pixels.height == 1);
}

} // namespace remote_image_decode_tests_file

#endif
