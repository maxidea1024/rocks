#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Checkerboard.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Colors/ColorBlock.h>
#include <UiFramework/Colors/ColorPickerMath.h>

// 색 견본 시험이다(Docs/Design/UiToolkit 25.3절 — UE SColorBlock): 알파 표시 모드(긴 축 분할),
// 알파 배경, HDR 스톱 셋(가운데 알파), sRGB 끔 표시, HSV 받기, 누름 콜백.

namespace rocks::ui {

namespace {

constexpr Vec4 Radius{4, 4, 4, 4};

// 견본 하나를 size로 배치하고 그린 목록이다.
struct BlockBench {
    explicit BlockBench(Allocator& allocator) noexcept : list(allocator) {
        auto made = SharedPtr<ColorBlock>::TryMake(allocator, allocator);
        if (made) {
            block = made.Value();
        }
    }

    Result<void> Paint(Vec2 size) noexcept {
        list.Clear();
        auto arranged = block->Arrange(Geometry::Root(size, {}));
        if (!arranged) {
            return arranged;
        }

        return block->OnPaint(list, 0);
    }

    PaintList list;
    SharedPtr<ColorBlock> block;
};

} // namespace

TEST(UiFramework_ColorBlockCombinedFillsTheWholeRoundedShape) {
    SystemAllocator allocator;
    BlockBench bench(allocator);
    REQUIRE(bench.block);
    CHECK(bench.block->ComputeDesiredSize(1) == ColorBlockDefaultSize);
    REQUIRE(bench.block->SetColor({0.2f, 0.4f, 0.6f, 0.5f}));
    REQUIRE(bench.block->SetCornerRadius(Radius));
    REQUIRE(bench.Paint({40, 20}));
    const Span<const PaintBox> boxes = bench.list.Boxes();
    REQUIRE(boxes.Size() == 1);
    CHECK(boxes[0].color == LinearColor(0.2f, 0.4f, 0.6f, 0.5f));
    CHECK(boxes[0].gradientAxis == GradientAxis::None);
    CHECK(boxes[0].roundedBox && boxes[0].roundedSize == Vec2(40, 20) &&
          boxes[0].cornerRadius == Radius);
    CHECK(!bench.block->SetColor({platform::PlatformMath::QuietNaN<float>(), 0, 0, 1}));
    CHECK(!bench.block->SetCornerRadius({-1, 0, 0, 0}));
}

TEST(UiFramework_ColorBlockSeparatesAlphaAlongTheLongAxis) {
    SystemAllocator allocator;
    BlockBench bench(allocator);
    REQUIRE(bench.block);
    REQUIRE(bench.block->SetColor({1, 0, 0, 0.25f}));
    bench.block->SetShowAlphaBackground(true);
    bench.block->SetAlphaMode(ColorBlockAlphaMode::Separate);
    REQUIRE(bench.Paint({32, 16}));
    // 체크무늬(밝은 바탕 + 어두운 칸 — 4열 × 2줄의 절반 4칸) 뒤에 두 구간이다.
    Span<const PaintBox> boxes = bench.list.Boxes();
    REQUIRE(boxes.Size() == 1 + 4 + 2);
    CHECK(boxes[0].color == LinearColor::FromSRGB(CheckerLightSrgb));
    const PaintBox& front = boxes[5];
    const PaintBox& back = boxes[6];
    CHECK(front.color.a == 0.25f && back.color.a == 1.0f);
    CHECK(front.geometry.size == Vec2(16, 16) && back.geometry.render.Apply({}) == Vec2(16, 0));
    // 세로로 긴 견본은 위·아래로 나뉜다. SeparateReverse는 앞이 불투명이다.
    bench.block->SetAlphaMode(ColorBlockAlphaMode::SeparateReverse);
    bench.block->SetShowAlphaBackground(false);
    REQUIRE(bench.Paint({10, 30}));
    boxes = bench.list.Boxes();
    REQUIRE(boxes.Size() == 2);
    CHECK(boxes[0].color.a == 1.0f && boxes[1].color.a == 0.25f);
    CHECK(boxes[0].geometry.size == Vec2(10, 15) &&
          boxes[1].geometry.render.Apply({}) == Vec2(0, 15));
    // Ignore는 불투명 하나이고 알파 배경을 그리지 않는다.
    bench.block->SetShowAlphaBackground(true);
    bench.block->SetAlphaMode(ColorBlockAlphaMode::Ignore);
    REQUIRE(bench.Paint({10, 10}));
    REQUIRE(bench.list.Boxes().Size() == 1);
    CHECK(bench.list.Boxes()[0].color.a == 1.0f);
}

TEST(UiFramework_ColorBlockShowsHdrOverflowWithThreeStops) {
    SystemAllocator allocator;
    BlockBench bench(allocator);
    REQUIRE(bench.block);
    REQUIRE(bench.block->SetColor({2.0f, 1.0f, 0.5f, 0.75f}));
    REQUIRE(bench.Paint({40, 10}));
    const Span<const PaintBox> boxes = bench.list.Boxes();
    REQUIRE(boxes.Size() == 2);
    // 양 끝 = rgb / max, 가운데 = 1로 자른 원색(알파 min(1, 0.75 × 2) = 1).
    CHECK(boxes[0].color == LinearColor(1.0f, 0.5f, 0.25f, 0.75f));
    CHECK(boxes[0].endColor == LinearColor(1.0f, 1.0f, 0.5f, 1.0f));
    CHECK(boxes[0].gradientAxis == GradientAxis::Horizontal);
    CHECK(boxes[1].color == boxes[0].endColor && boxes[1].endColor == boxes[0].color);
}

TEST(UiFramework_ColorBlockDisplaysHsvAndNonSrgbValues) {
    SystemAllocator allocator;
    BlockBench bench(allocator);
    REQUIRE(bench.block);
    // HSV(120, 1, 1)은 초록이다. S > 1은 자른다(25.2절).
    bench.block->SetColorIsHsv(true);
    REQUIRE(bench.block->SetColor({120.0f, 1.5f, 1.0f, 1.0f}));
    CHECK(AreColorsNearlyEqual(bench.block->DisplayedColor(), {0, 1, 0, 1}));
    // sRGB 표시를 끄면 값을 sRGB 바이트로 보고 디코딩한다(UE ToFColor(false)).
    bench.block->SetColorIsHsv(false);
    REQUIRE(bench.block->SetColor({0.5f, 0.5f, 0.5f, 1.0f}));
    bench.block->SetUseSrgb(false);
    REQUIRE(bench.Paint({10, 10}));
    REQUIRE(bench.list.Boxes().Size() == 1);
    const LinearColor expected =
        LinearColor::FromSRGB(LinearColor(0.5f, 0.5f, 0.5f, 1).QuantizeRound());
    CHECK(AreColorsNearlyEqual(bench.list.Boxes()[0].color, expected));
}

TEST(UiFramework_ColorBlockHandlesPressesOnlyWhenBound) {
    SystemAllocator allocator;
    BlockBench bench(allocator);
    REQUIRE(bench.block);
    REQUIRE(bench.Paint({10, 10}));
    const PointerEvent down{.type = PointerEventType::Down, .position = {5, 5}};
    CHECK(!bench.block->OnPointerEvent(down).handled);
    int presses = 0;
    bench.block->SetOnPressed(Delegate<void(const PointerEvent&)>::CreateLambda(
        [&](const PointerEvent&) noexcept { ++presses; }));
    CHECK(bench.block->OnPointerEvent(down).handled && presses == 1);
}

} // namespace rocks::ui
