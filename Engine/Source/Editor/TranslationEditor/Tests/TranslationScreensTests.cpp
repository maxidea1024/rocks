#include "TranslationEditorTestSupport.h"

#include "../Private/TranslationScreens.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Platform/Memory.h>

// 문구가 보이던 화면의 그림이다(Docs/Design/Localization 7.10절 "LZ18d 구현 규칙"): 자르기, 테두리,
// 파일 이름, 저장과 읽기.
using namespace rocks;

namespace translation_screens_tests_file {

namespace {

constexpr uint32 ScreenTestPixelBytes = 4;
constexpr uint8 ScreenTestOutline[] = {255, 106, 0, 255};

// 픽셀마다 자리를 적은 창 그림이다(x 아래 8비트, y 아래 8비트, 둘의 위 비트, 알파 0).
struct ScreenTestWindow {
    ScreenTestWindow(uint32 windowWidth, uint32 windowHeight) noexcept
        : pixels(allocator), width(windowWidth), height(windowHeight) {
        CHECK(pixels.TryResize(usize{width} * height * ScreenTestPixelBytes));
        for (uint32 y = 0; y < height; ++y) {
            for (uint32 x = 0; x < width; ++x) {
                uint8* pixel = pixels.Data() + (usize{y} * width + x) * ScreenTestPixelBytes;
                pixel[0] = static_cast<uint8>(x);
                pixel[1] = static_cast<uint8>(y);
                pixel[2] = static_cast<uint8>((x >> 8) | ((y >> 8) << 4));
                pixel[3] = 0;
            }
        }
    }

    editor::TextPick Pick(Box2<float> area) const noexcept {
        return {.text = text,
                .context = context,
                .pixels = pixels.View(),
                .width = width,
                .height = height,
                .area = area};
    }

    mutable SystemAllocator allocator;
    Text text = Loc("TranslationScreensTest.Text", "Text");
    TextContextSnapshot context = TextContextSnapshot::Source();
    Array<uint8> pixels;
    uint32 width;
    uint32 height;
};

const uint8* PixelAt(const raster::RasterImage& image, uint32 x, uint32 y) noexcept {
    return image.pixels.Data() + (usize{y} * image.width + x) * ScreenTestPixelBytes;
}

bool IsOutline(const raster::RasterImage& image, uint32 x, uint32 y) noexcept {
    const uint8* pixel = PixelAt(image, x, y);
    return pixel[0] == ScreenTestOutline[0] && pixel[1] == ScreenTestOutline[1] &&
           pixel[2] == ScreenTestOutline[2] && pixel[3] == ScreenTestOutline[3];
}

// 그림의 (x, y)가 창의 (windowX, windowY)이고 불투명한지다.
bool ShowsWindow(const raster::RasterImage& image, uint32 x, uint32 y, uint32 windowX,
                 uint32 windowY) noexcept {
    const uint8* pixel = PixelAt(image, x, y);
    return pixel[0] == static_cast<uint8>(windowX) && pixel[1] == static_cast<uint8>(windowY) &&
           pixel[2] == static_cast<uint8>((windowX >> 8) | ((windowY >> 8) << 4)) &&
           pixel[3] == 255;
}

} // namespace

// 레이블이 가운데 오고, 레이블에서 2픽셀 떨어진 자리에 2픽셀 테두리가 있다.
TEST(TranslationScreens_CropAroundTheLabel) {
    const ScreenTestWindow window(1600, 900);
    raster::RasterImage image(window.allocator);
    REQUIRE(editor::MakeTranslationScreen(window.Pick({{760, 440}, {840, 460}}), image));
    CHECK(image.width == editor::TranslationScreenWidth);
    CHECK(image.height == editor::TranslationScreenHeight);
    // 가운데가 (800, 450)이므로 그림은 창의 (480, 270)에서 시작한다.
    CHECK(ShowsWindow(image, 0, 0, 480, 270));
    CHECK(ShowsWindow(image, 639, 359, 1119, 629));
    CHECK(ShowsWindow(image, 280, 170, 760, 440) && ShowsWindow(image, 278, 168, 758, 438));
    CHECK(IsOutline(image, 277, 180) && IsOutline(image, 276, 180));
    CHECK(ShowsWindow(image, 275, 180, 755, 450));
    CHECK(ShowsWindow(image, 361, 180, 841, 450));
    CHECK(IsOutline(image, 362, 180) && IsOutline(image, 363, 180));
    CHECK(ShowsWindow(image, 364, 180, 844, 450));
    CHECK(IsOutline(image, 320, 166) && IsOutline(image, 320, 167));
    CHECK(IsOutline(image, 320, 192) && IsOutline(image, 320, 193));
}

// 창 가장자리에서는 창 안으로 밀고, 창이 작으면 창 전체다. 레이블이 크면 여백까지 넓힌다.
TEST(TranslationScreens_StayInsideTheWindow) {
    const ScreenTestWindow window(1600, 900);
    raster::RasterImage image(window.allocator);
    REQUIRE(editor::MakeTranslationScreen(window.Pick({{0, 0}, {50, 20}}), image));
    CHECK(ShowsWindow(image, 0, 0, 0, 0) && IsOutline(image, 52, 0));
    REQUIRE(editor::MakeTranslationScreen(window.Pick({{1580.5f, 880}, {1700, 950}}), image));
    CHECK(image.width == 640 && ShowsWindow(image, 639, 359, 1599, 899));
    // 1580.5는 1580 픽셀부터다.
    CHECK(ShowsWindow(image, 618, 350, 1578, 890) && IsOutline(image, 617, 350));

    REQUIRE(editor::MakeTranslationScreen(window.Pick({{300, 100}, {1100, 600}}), image));
    CHECK(image.width == 864 && image.height == 564);
    CHECK(ShowsWindow(image, 0, 0, 268, 68));

    const ScreenTestWindow small(200, 100);
    REQUIRE(editor::MakeTranslationScreen(small.Pick({{10, 10}, {60, 30}}), image));
    CHECK(image.width == 200 && image.height == 100 && ShowsWindow(image, 199, 99, 199, 99));

    // 창 밖의 레이블과 크기가 맞지 않는 그림이다.
    CHECK(!editor::MakeTranslationScreen(small.Pick({{300, 10}, {360, 30}}), image));
    CHECK(!editor::MakeTranslationScreen(small.Pick({{60, 10}, {10, 30}}), image));
    auto wrong = small.Pick({{10, 10}, {60, 30}});
    wrong.height = 99;
    CHECK(!editor::MakeTranslationScreen(wrong, image));
    CHECK(!editor::MakeTranslationScreen(
        {.text = small.text, .context = small.context, .area = {{10, 10}, {60, 30}}}, image));
}

// 저장한 그림을 같은 픽셀로 읽는다. 키마다 파일이 다르고, 다시 저장하면 바뀐다.
TEST(TranslationScreens_KeepOneFileForEachKey) {
    const texttooltest::CommandScratch scratch;
    SystemAllocator allocator;
    editor::TranslationScreens screens(allocator, platform::PhysicalFileSystem());
    REQUIRE(screens.SetRoot(scratch.View()));
    raster::RasterImage read(allocator);
    auto found = screens.Load("Game.Open", read);
    CHECK(found && !found.Value());

    const ScreenTestWindow window(120, 80);
    raster::RasterImage image(allocator);
    REQUIRE(editor::MakeTranslationScreen(window.Pick({{10, 10}, {60, 30}}), image));
    REQUIRE(screens.Save("Game.Open", image));
    found = screens.Load("Game.Open", read);
    REQUIRE(found && found.Value());
    CHECK(read.width == 120 && read.height == 80);
    REQUIRE(read.pixels.Size() == image.pixels.Size());
    CHECK(platform::MemoryEquals(read.pixels.Data(), image.pixels.Data(), read.pixels.Size()));
    found = screens.Load("Game.open", read);
    CHECK(found && !found.Value());

    const ScreenTestWindow other(90, 80);
    REQUIRE(editor::MakeTranslationScreen(other.Pick({{10, 10}, {60, 30}}), image));
    REQUIRE(screens.Save("Game.Open", image));
    found = screens.Load("Game.Open", read);
    CHECK(found && found.Value() && read.width == 90);

    String path(allocator);
    REQUIRE(screens.PathOf("Game.Open", path));
    CHECK(path.View().StartsWith(scratch.View()));
    CHECK(path.View().Find("/Saved/Localization/Screens/Game_Open-") != IndexNone);
    CHECK(path.View().EndsWith(".png"));

    // 긴 키와 파일 이름에 쓸 수 없는 글자다.
    String longKey(allocator);
    for (uint32 at = 0; at < 100; ++at) {
        REQUIRE(longKey.TryAppend("a:/"));
    }

    REQUIRE(screens.Save(longKey.View(), image));
    REQUIRE(longKey.TryAppend("b"));
    found = screens.Load(longKey.View(), read);
    CHECK(found && !found.Value());
}

// 깨진 파일은 오류이고 그대로 둔다.
TEST(TranslationScreens_ReportABrokenFile) {
    const texttooltest::CommandScratch scratch;
    SystemAllocator allocator;
    editor::TranslationScreens screens(allocator, platform::PhysicalFileSystem());
    REQUIRE(screens.SetRoot(scratch.View()));
    String path(allocator);
    REQUIRE(screens.PathOf("Game.Open", path));
    const StringView relative = translation_editor_test::RelativeTo(scratch, path.View());
    scratch.Write(relative, "not a picture");
    raster::RasterImage read(allocator);
    const auto found = screens.Load("Game.Open", read);
    CHECK(!found && found.Error() == ErrorCode::CorruptData);
    CHECK(scratch.Read(relative).View() == "not a picture");
}

} // namespace translation_screens_tests_file
