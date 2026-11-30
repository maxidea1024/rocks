#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Checkerboard.h>
#include <UiCore/ColorWheelImage.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreStyles.h>

using namespace rocks;
using namespace rocks::ui;

// 색 선택 기반 시험이다(Docs/Design/UiToolkit 25.2절 UW4p0): 그라데이션 기록(칸·축·끝 색·둥근 칸의
// UV 구간·한 명령)과 정점 색, 체크무늬, 색상환 생성 화소, 스타일 등록을 단언한다. 끝 색 불투명도는
// 갤러리 견본(UW4p1 — 비활성 행)이 본다.

namespace {

constexpr LinearColor Red{1, 0, 0, 1};
constexpr LinearColor Green{0, 1, 0, 1};
constexpr LinearColor Blue{0, 0, 1, 1};
constexpr usize RgbaBytes = 4;

Geometry Area(float width, float height) noexcept {
    return Geometry::Root({width, height}, {});
}

} // namespace

TEST(UiCore_GradientRecordsOneCellPerStopPair) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const GradientStop stops[] = {{0.0f, Red}, {0.25f, Green}, {0.25f, Green}, {1.0f, Blue}};
    REQUIRE(list.TryAddGradient(Area(100, 20), stops, GradientAxis::Horizontal, {}, 3));
    // 길이 0인 칸(0.25 → 0.25)은 기록하지 않는다.
    const Span<const PaintBox> boxes = list.Boxes();
    REQUIRE(boxes.Size() == 2);
    CHECK(boxes[0].gradientAxis == GradientAxis::Horizontal && boxes[0].layer == 3);
    CHECK(boxes[0].color == Red && boxes[0].endColor == Green);
    CHECK(boxes[0].geometry.size == Vec2(25, 20) && !boxes[0].roundedBox);
    CHECK(boxes[1].color == Green && boxes[1].endColor == Blue);
    CHECK(boxes[1].geometry.size == Vec2(75, 20));
    CHECK(boxes[1].geometry.render.Apply({}) == Vec2(25, 0));
    // 정점 색: 가로는 왼쪽 두 모서리가 시작 색, 오른쪽 두 모서리가 끝 색이다.
    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    const Span<const DrawVertex> vertices = batch.Vertices();
    REQUIRE(vertices.Size() == 8);
    CHECK(vertices[0].color == Red && vertices[3].color == Red);
    CHECK(vertices[1].color == Green && vertices[2].color == Green);
}

TEST(UiCore_GradientVerticalAndRoundedCellsShareTheWholeShape) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const GradientStop stops[] = {{0.0f, Red}, {0.5f, Green}, {1.0f, Blue}};
    const Vec4 radius{4, 4, 4, 4};
    REQUIRE(list.TryAddGradient(Area(20, 40), stops, GradientAxis::Vertical, radius, 0));
    const Span<const PaintBox> boxes = list.Boxes();
    REQUIRE(boxes.Size() == 2);
    // 모든 칸이 전체 크기·전체 반경이고 UV가 칸의 구간이다(이음새 없음).
    for (const PaintBox& box : boxes) {
        CHECK(box.roundedBox && box.roundedSize == Vec2(20, 40) && box.cornerRadius == radius);
    }

    CHECK(boxes[0].uvStart == Vec2(0, 0) && boxes[0].uvEnd == Vec2(1, 0.5f));
    CHECK(boxes[1].uvStart == Vec2(0, 0.5f) && boxes[1].uvEnd == Vec2(1, 1));
    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    // 같은 모양이라 한 명령이다.
    REQUIRE(batch.Commands().Size() == 1);
    CHECK(batch.Commands()[0].indexCount == 12);
    // 세로는 위 두 모서리가 시작 색, 아래 두 모서리가 끝 색이다.
    const Span<const DrawVertex> vertices = batch.Vertices();
    CHECK(vertices[0].color == Red && vertices[1].color == Red);
    CHECK(vertices[2].color == Green && vertices[3].color == Green);
}

TEST(UiCore_GradientRejectsBadInput) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const GradientStop stops[] = {{0.0f, Red}, {1.0f, Blue}};
    REQUIRE(list.TryAddGradient(Area(10, 10), stops, GradientAxis::Horizontal, {}, 0));
    REQUIRE(list.Boxes().Size() == 1);
    const GradientStop one[] = {{0.0f, Red}};
    const GradientStop backwards[] = {{0.5f, Red}, {0.25f, Blue}};
    const GradientStop outside[] = {{0.0f, Red}, {1.5f, Blue}};
    CHECK(!list.TryAddGradient(Area(10, 10), one, GradientAxis::Horizontal, {}, 0));
    CHECK(!list.TryAddGradient(Area(10, 10), backwards, GradientAxis::Horizontal, {}, 0));
    CHECK(!list.TryAddGradient(Area(10, 10), outside, GradientAxis::Horizontal, {}, 0));
    CHECK(!list.TryAddGradient(Area(10, 10), stops, GradientAxis::None, {}, 0));
    CHECK(list.Boxes().Size() == 1);
}

TEST(UiCore_CheckerboardRecordsBaseAndDarkCells) {
    SystemAllocator allocator;
    PaintList list(allocator);
    // 20×10: 칸 8이라 3열 × 2줄, 어두운 칸은 (1,0)·(0,1)·(2,1) 셋 + 밝은 바탕 하나.
    REQUIRE(PaintCheckerboard(list, Area(20, 10), {}, 0));
    const Span<const PaintBox> boxes = list.Boxes();
    REQUIRE(boxes.Size() == 4);
    CHECK(boxes[0].color == LinearColor::FromSRGB(CheckerLightSrgb));
    CHECK(boxes[0].geometry.size == Vec2(20, 10));
    CHECK(boxes[1].color == LinearColor::FromSRGB(CheckerDarkSrgb));
    CHECK(boxes[1].geometry.render.Apply({}) == Vec2(8, 0));
    // 끝 칸은 크기 안으로 자른다(2열 2줄 칸은 4×2).
    CHECK(boxes[3].geometry.render.Apply({}) == Vec2(16, 8) &&
          boxes[3].geometry.size == Vec2(4, 2));
    // 둥글면 칸도 전체 모양의 UV 구간이다.
    PaintList rounded(allocator);
    REQUIRE(PaintCheckerboard(rounded, Area(16, 16), {4, 4, 4, 4}, 0));
    const Span<const PaintBox> cells = rounded.Boxes();
    REQUIRE(cells.Size() == 3);
    CHECK(cells[1].roundedBox && cells[1].roundedSize == Vec2(16, 16));
    CHECK(cells[1].uvStart == Vec2(0.5f, 0) && cells[1].uvEnd == Vec2(1, 0.5f));
    CHECK(!PaintCheckerboard(rounded, Area(16, 16), {-1, 0, 0, 0}, 0));
}

TEST(UiCore_ColorWheelPixelsMatchTheSelectedHueAndSaturation) {
    SystemAllocator allocator;
    constexpr uint32 Side = 64;
    Array<uint8> pixels(allocator);
    REQUIRE(pixels.TryResize(Side * Side * RgbaBytes));
    for (uint8& byte : pixels) {
        byte = 0;
    }

    GenerateColorWheelPixels(Side, Side, pixels.View());
    const auto at = [&](uint32 x, uint32 y) noexcept {
        const uint8* p = pixels.Data() + (y * Side + x) * RgbaBytes;
        return Color(p[0], p[1], p[2], p[3]);
    };
    // 가운데 근처는 흰색에 가깝다(S ≈ 0).
    const Color center = at(Side / 2, Side / 2);
    CHECK(center.r > 240 && center.g > 240 && center.b > 240 && center.a == 255);
    // 화소 중심의 선형 HSV(각, 반지름 비율, 1)을 sRGB로 바꾼 값과 1단계 안에서 같다.
    const float radius = static_cast<float>(Side) * 0.5f;
    const auto matches = [&](uint32 x, uint32 y) noexcept {
        const float dx = static_cast<float>(x) + 0.5f - radius;
        const float dy = static_cast<float>(y) + 0.5f - radius;
        float hue = math::RadiansToDegrees(math::Atan2(dy, dx));
        if (hue < 0) {
            hue += 360.0f;
        }

        const float saturation = math::Min(math::Sqrt(dx * dx + dy * dy) / radius, 1.0f);
        const Color expected = LinearColor(hue, saturation, 1.0f, 1.0f).HSVToLinearRGB().ToSRGB();
        const Color actual = at(x, y);
        const uint8 channels[][2] = {
            {actual.r, expected.r}, {actual.g, expected.g}, {actual.b, expected.b}};
        for (const auto& pair : channels) {
            const int32 step = static_cast<int32>(pair[0]) - static_cast<int32>(pair[1]);
            if (step < -1 || step > 1) {
                return false;
            }
        }

        return true;
    };
    // 오른쪽(H = 0 — 빨강 쪽), 아래(화면 y 아래 — H = 90), 왼쪽 위, 반지름 절반.
    CHECK(matches(Side - 2, Side / 2) && at(Side - 2, Side / 2).r == 255);
    CHECK(matches(Side / 2, Side - 2) && at(Side / 2, Side - 2).g == 255);
    CHECK(matches(Side / 4, Side / 4));
    CHECK(matches(Side / 2 + Side / 4, Side / 2));
    // 원 밖 구석은 투명이다.
    CHECK(at(0, 0).a == 0);
}

TEST(UiCore_ColorPickerStyleIsRegisteredWithUeValues) {
    SystemAllocator allocator;
    StyleSet styles(allocator);
    REQUIRE(AddCoreStyles(styles));
    const ColorPickerStyle* picker = styles.Find<ColorPickerStyle>("ColorPicker");
    REQUIRE(picker);
    CHECK(*picker == DefaultColorPickerStyle());
    CHECK(picker->inputBorder.cornerRadii == Vec4(4, 4, 4, 4) &&
          picker->inputBorder.outlineWidth == 1.0f);
    CHECK(picker->recessedBackground.cornerRadii == Vec4(8, 8, 8, 8));
    CHECK(picker->selectorSize == Vec2(8, 8));
}
