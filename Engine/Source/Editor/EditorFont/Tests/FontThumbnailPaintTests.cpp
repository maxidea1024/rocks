#include "../Private/FontThumbnailPaint.h"
#include "FontFaceTestBench.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <RasterCodec/RasterDecode.h>
#include <TestSupport/Test.h>
#include <TextLayout/FontFaceData.h>

// 글꼴 썸네일의 그림이다(Docs/Design/Font 17.8절): face마다 한 줄, 크기를 따라 바뀌는 글자,
// 오른쪽부터 읽는 이름, 읽지 못하는 face, 마스크와 거리장 페이지, 큰 페이지의 축소.
#if ROCKS_WITH_EDITOR_DATA

namespace font_thumbnail_paint_tests_file {

using namespace rocks;
using editor::FontPageShape;
using editor::PaintFontNames;
using editor::PaintFontPage;

namespace {

constexpr uint32 ImageSize = 256;

// 글자가 놓인 자리다. right·bottom은 마지막 다음 화소다.
struct Ink {
    uint32 left = ImageSize;
    uint32 top = ImageSize;
    uint32 right = 0;
    uint32 bottom = 0;

    bool IsEmpty() const noexcept {
        return right == 0;
    }
};

Ink FindInk(const raster::RasterImage& image) noexcept {
    Ink ink;
    for (uint32 y = 0; y < image.height; ++y) {
        for (uint32 x = 0; x < image.width; ++x) {
            const uint8* const pixel =
                image.pixels.Data() + (static_cast<usize>(y) * image.width + x) * 4;
            CHECK(pixel[3] == 255);
            if (pixel[0] < 128) {
                continue;
            }

            ink.left = x < ink.left ? x : ink.left;
            ink.top = y < ink.top ? y : ink.top;
            ink.right = x + 1 > ink.right ? x + 1 : ink.right;
            ink.bottom = y + 1 > ink.bottom ? y + 1 : ink.bottom;
        }
    }

    return ink;
}

struct PaintRig {
    PaintRig() noexcept : bytes(allocator) {
        ready = textlayouttest::EnsureTextLibraries() &&
                textlayouttest::ReadTestFile(font_import_test::RobotoPath, bytes);
    }

    text::FontFaceDesc Face(Span<const uint8> content) noexcept {
        auto data = text::FontFaceData::TryCreate(allocator, content);
        CHECK(data);
        return {.data = data ? Move(data.Value()) : SharedPtr<const text::FontFaceData>()};
    }

    SystemAllocator allocator;
    Array<uint8> bytes;
    bool ready = false;
};

} // namespace

TEST(FontThumbnailPaint_DrawsOneLinePerFace) {
    PaintRig rig;
    REQUIRE(rig.ready);
    const text::FontFaceDesc faces[] = {rig.Face(rig.bytes.View()), rig.Face(rig.bytes.View())};
    raster::RasterImage one(rig.allocator);
    REQUIRE(PaintFontNames(rig.allocator, "Title", Span<const text::FontFaceDesc>(faces, 1),
                           ImageSize, nullptr, one));
    REQUIRE(one.width == ImageSize && one.height == ImageSize);
    const Ink line = FindInk(one);
    REQUIRE(!line.IsEmpty());
    // 28pt는 37픽셀 em이다. 한 줄은 왼쪽 위에 있다.
    CHECK(line.left < 8 && line.bottom < 48 && line.right < 128);

    raster::RasterImage two(rig.allocator);
    REQUIRE(PaintFontNames(rig.allocator, "Title", faces, ImageSize, nullptr, two));
    const Ink lines = FindInk(two);
    CHECK(lines.top == line.top && lines.left == line.left && lines.right == line.right &&
          lines.bottom > line.bottom + 24 && lines.bottom < 96);

    // 그림이 작으면 글자도 그만큼 작다.
    raster::RasterImage half(rig.allocator);
    REQUIRE(PaintFontNames(rig.allocator, "Title", Span<const text::FontFaceDesc>(faces, 1),
                           ImageSize / 2, nullptr, half));
    const Ink small = FindInk(half);
    CHECK(half.width == ImageSize / 2 && !small.IsEmpty() && small.right < line.right * 3 / 4 &&
          small.bottom < 24);
}

TEST(FontThumbnailPaint_AlignsRightToLeftNames) {
    PaintRig rig;
    REQUIRE(rig.ready);
    const text::FontFaceDesc faces[] = {rig.Face(rig.bytes.View())};
    raster::RasterImage image(rig.allocator);
    // 히브리 글자다. 글꼴에 없어도 그 face의 대체 글리프로 보인다.
    REQUIRE(PaintFontNames(rig.allocator, "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D", faces, ImageSize,
                           nullptr, image));
    const Ink ink = FindInk(image);
    CHECK(!ink.IsEmpty() && ink.left > ImageSize / 2 && ink.right > ImageSize - 16);
}

TEST(FontThumbnailPaint_SkipsBrokenFaces) {
    PaintRig rig;
    REQUIRE(rig.ready);
    constexpr uint8 Garbage[] = {'n', 'o', 't', ' ', 'a', ' ', 'f', 'o', 'n', 't'};
    const text::FontFaceDesc faces[] = {rig.Face(Garbage), rig.Face(rig.bytes.View())};
    raster::RasterImage image(rig.allocator);
    REQUIRE(PaintFontNames(rig.allocator, "Title", faces, ImageSize, nullptr, image));
    // 건너뛴 줄은 자리도 차지하지 않는다.
    CHECK(!FindInk(image).IsEmpty() && FindInk(image).bottom < 48);

    CHECK(!PaintFontNames(rig.allocator, "Title", Span<const text::FontFaceDesc>(faces, 1),
                          ImageSize, nullptr, image));
    CHECK(PaintFontNames(rig.allocator, "Title", {}, ImageSize, nullptr, image).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(PaintFontNames(rig.allocator, {}, faces, ImageSize, nullptr, image).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(PaintFontNames(rig.allocator, "Title", faces, 0, nullptr, image).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(FontThumbnailPaint_DrawsPages) {
    SystemAllocator allocator;
    // 알파만 글자다. 색은 보지 않는다.
    constexpr FontPageShape Shape{.format = TextureSourceFormat::RGBA8, .width = 4, .height = 1};
    constexpr uint8 Pixels[] = {9, 9, 9, 0, 9, 9, 9, 100, 9, 9, 9, 136, 9, 9, 9, 255};
    raster::RasterImage image(allocator);
    REQUIRE(PaintFontPage(allocator, Shape, Pixels, 0.0f, ImageSize, image));
    REQUIRE(image.width == 4 && image.height == 1 && image.pixels.Size() == 16);
    CHECK(image.pixels[0] == 0 && image.pixels[4] == 100 && image.pixels[9] == 136 &&
          image.pixels[14] == 255 && image.pixels[3] == 255 && image.pixels[15] == 255);

    // 거리장은 0.5가 경계다. 반지름 4면 한 화소가 알파 1/8이다.
    REQUIRE(PaintFontPage(allocator, Shape, Pixels, 4.0f, ImageSize, image));
    CHECK(image.pixels[0] == 0 && image.pixels[4] == 0 && image.pixels[8] > 160 &&
          image.pixels[8] < 255 && image.pixels[12] == 255);

    CHECK(PaintFontPage(allocator, Shape, Span<const uint8>(Pixels, 12), 0.0f, ImageSize, image)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(PaintFontPage(allocator, Shape, Pixels, 0.0f, 0, image).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(FontThumbnailPaint_ShrinksLargePages) {
    SystemAllocator allocator;
    constexpr FontPageShape Shape{
        .format = TextureSourceFormat::RGBA8, .width = 512, .height = 128};
    Array<uint8> pixels(allocator);
    REQUIRE(pixels.TryResize(usize{Shape.width} * Shape.height * 4));
    for (uint8& value : pixels) {
        value = 255;
    }

    raster::RasterImage image(allocator);
    REQUIRE(PaintFontPage(allocator, Shape, pixels.View(), 0.0f, ImageSize, image));
    CHECK(image.width == 256 && image.height == 64 && image.pixels.Size() == 256u * 64 * 4 &&
          image.pixels[0] == 255);
    // 아주 긴 페이지도 짧은 변이 남는다.
    REQUIRE(PaintFontPage(allocator, Shape, pixels.View(), 0.0f, 2, image));
    CHECK(image.width == 2 && image.height == 1);
}

} // namespace font_thumbnail_paint_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
