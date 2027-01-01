#include "../Private/Shell/ShellPixelChecks.h"

#include <TestSupport/Test.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>

using namespace rocks;
using namespace rocks::editor;
namespace shell_pixel_checks_tests_file {

namespace {

constexpr uint32 ImageWidth = 32;
constexpr uint32 ImageHeight = 16;
constexpr usize RgbaBytes = 4;
constexpr Color Background{20, 20, 20, 255};
constexpr Color Panel{36, 36, 36, 255};
constexpr Color Ink{220, 220, 220, 255};

// 한 색으로 채운 그림이다.
struct TestImage {
    explicit TestImage(Allocator& allocator) noexcept : rgba(allocator) {
    }

    bool Fill(Color color) noexcept {
        if (!rgba.TryResize(static_cast<usize>(ImageWidth) * ImageHeight * RgbaBytes)) {
            return false;
        }

        Paint({0, 0, ImageWidth, ImageHeight}, color);
        return true;
    }

    void Paint(const PixelRect& rect, Color color) noexcept {
        for (uint32 y = rect.top; y < rect.bottom; ++y) {
            for (uint32 x = rect.left; x < rect.right; ++x) {
                const usize offset = (static_cast<usize>(y) * ImageWidth + x) * RgbaBytes;
                rgba[offset] = color.r;
                rgba[offset + 1] = color.g;
                rgba[offset + 2] = color.b;
                rgba[offset + 3] = color.a;
            }
        }
    }

    ShellImageView View() const noexcept {
        return {rgba.View(), ImageWidth, ImageHeight};
    }

    Array<uint8> rgba;
};

constexpr PixelRect Area{4, 2, 28, 14};

} // namespace

// 그림을 늘이거나 줄여 그렸는지를 칸 평균으로 본다. 흰 칸·뒤집은 그림·너무 작은 칸은 거짓이다.
TEST(ShellPixelChecks_ShowsScaledPicture) {
    constexpr PixelRect Whole{0, 0, ImageWidth, ImageHeight};
    constexpr PixelRect RightHalf{ImageWidth / 2, 0, ImageWidth, ImageHeight};
    SystemAllocator allocator;
    TestImage picture(allocator);
    REQUIRE(picture.Fill(Panel));
    picture.Paint(RightHalf, Ink);

    TestImage shown(allocator);
    REQUIRE(shown.Fill(Background));
    // 가로만 반으로 줄여 (8, 0)에 그린 그림이다. 가장자리 화소가 달라도 된다.
    constexpr PixelRect Place{8, 0, 24, ImageHeight};
    shown.Paint({8, 0, 16, ImageHeight}, Panel);
    shown.Paint({16, 0, 24, ImageHeight}, Ink);
    shown.Paint({8, 0, 9, 1}, Background);
    CHECK(ShowsScaledPicture(shown.View(), Place, picture.View()));
    CHECK(ShowsScaledPicture(picture.View(), Whole, picture.View()));

    CHECK(!ShowsScaledPicture(shown.View(), {12, 0, 28, ImageHeight}, picture.View()));
    CHECK(!ShowsScaledPicture(shown.View(), {8, 0, 16, ImageHeight}, picture.View()));
    CHECK(!ShowsScaledPicture(shown.View(), {}, picture.View()));
    CHECK(!ShowsScaledPicture(shown.View(), {24, 0, ImageWidth + 8, ImageHeight}, picture.View()));
    REQUIRE(shown.Fill({255, 255, 255, 255}));
    CHECK(!ShowsScaledPicture(shown.View(), Place, picture.View()));
}

TEST(ShellPixelChecksFailOnBackgroundOnlyImage) {
    SystemAllocator allocator;
    TestImage image(allocator);
    REQUIRE(image.Fill(Background));
    CHECK(!IsPaintedOver(image.View(), Area, Background));
    CHECK(!HasMarksOnOwnBackground(image.View(), Area));
}

TEST(ShellPixelChecksFailOnPlainPanelWithoutText) {
    SystemAllocator allocator;
    TestImage image(allocator);
    REQUIRE(image.Fill(Background));
    image.Paint(Area, Panel);
    CHECK(IsPaintedOver(image.View(), Area, Background));
    // 바탕만 칠하고 글자가 없으면 그린 것이 아니다.
    CHECK(!HasMarksOnOwnBackground(image.View(), Area));
}

TEST(ShellPixelChecksPassWhenTextIsDrawn) {
    SystemAllocator allocator;
    TestImage image(allocator);
    REQUIRE(image.Fill(Background));
    image.Paint(Area, Panel);
    image.Paint({10, 6, 12, 8}, Ink);
    CHECK(IsPaintedOver(image.View(), Area, Background));
    CHECK(HasMarksOnOwnBackground(image.View(), Area));
}

TEST(ShellPixelChecksToleranceAndEmptyRects) {
    SystemAllocator allocator;
    TestImage image(allocator);
    REQUIRE(image.Fill(Background));
    // 허용 차이 안의 흔들림은 같은 색이다.
    const Color nearBackground{static_cast<uint8>(Background.r + ShellPixelTolerance), Background.g,
                               Background.b, 255};
    const Color farBackground{static_cast<uint8>(Background.r + ShellPixelTolerance + 1),
                              Background.g, Background.b, 255};
    CHECK(SameShellColor(Background, nearBackground));
    CHECK(!SameShellColor(Background, farBackground));
    image.Paint(Area, nearBackground);
    CHECK(!IsPaintedOver(image.View(), Area, Background));
    // 빈 rect·너무 작은 rect는 거짓이다.
    CHECK(!IsPaintedOver(image.View(), {5, 5, 5, 9}, Background));
    CHECK(!HasMarksOnOwnBackground(image.View(), {5, 5, 7, 9}));
}

// 허용 차이를 넘게 다른 픽셀만 세고, 크기가 다르면 모두 센다.
TEST(ShellPixelChecksCountChangedPixels) {
    SystemAllocator allocator;
    TestImage before(allocator);
    TestImage after(allocator);
    REQUIRE(before.Fill(Background) && after.Fill(Background));
    CHECK(CountChangedPixels(before.View(), after.View(), ShellPixelTolerance) == 0);
    after.Paint({2, 3, 7, 5}, Ink);
    after.Paint({10, 3, 12, 5}, {static_cast<uint8>(Background.r + ShellPixelTolerance),
                                 Background.g, Background.b, 255});
    CHECK(CountChangedPixels(before.View(), after.View(), ShellPixelTolerance) == 10);
    ShellImageView narrow = after.View();
    narrow.width = ImageWidth / 2;
    CHECK(CountChangedPixels(before.View(), narrow, ShellPixelTolerance) ==
          ImageWidth / 2 * ImageHeight);
}

TEST(ShellPixelChecksClampBoundsToImage) {
    const PixelRect inside = ToPixelRect({{-3.0f, 2.5f}, {40.0f, 9.0f}}, ImageWidth, ImageHeight);
    CHECK(inside.left == 0);
    CHECK(inside.top == 3);
    CHECK(inside.right == ImageWidth);
    CHECK(inside.bottom == 9);
}

// 소수 자리의 경계는 그리기와 같은 쪽으로 맞춘다. 버리면 한 화소 어긋난 자리를 본다.
TEST(ShellPixelChecksSnapBoundsLikePainting) {
    const PixelRect down = ToPixelRect({{4.25f, 2.49f}, {20.25f, 10.49f}}, ImageWidth, ImageHeight);
    CHECK(down.left == 4 && down.top == 2 && down.right == 20 && down.bottom == 10);
    const PixelRect up = ToPixelRect({{4.5f, 2.75f}, {20.5f, 10.75f}}, ImageWidth, ImageHeight);
    CHECK(up.left == 5 && up.top == 3 && up.right == 21 && up.bottom == 11);
}

} // namespace shell_pixel_checks_tests_file
