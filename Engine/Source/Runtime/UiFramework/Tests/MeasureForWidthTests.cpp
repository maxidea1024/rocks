#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/WrapStack.h>

// 폭을 주고 높이를 재는 배치 요소들의 시험이다(Docs/Design/UiToolkit 38.7절). 내용은 줄을 바꾸는
// 글처럼 폭이 좁으면 높아진다.

namespace rocks::ui {

namespace measure_for_width_tests_file {

// 넓이가 1000으로 늘 같은 요소다. 원하는 크기는 100x10이다.
class AreaElement final : public Element {
    ROCKS_UI_ELEMENT(AreaElement, Element)

public:
    explicit AreaElement(Allocator& allocator) noexcept : Element(allocator) {
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return {100, 10};
    }

    Vec2 MeasureForWidth(float width) noexcept override {
        return {width, 1000 / width};
    }
};

template <class T>
SharedPtr<T> Make(Allocator& allocator) noexcept {
    auto made = SharedPtr<T>::TryMake(allocator, allocator);
    CHECK(made);
    return Move(made.Value());
}

TEST(UiFramework_SizeBoxMeasuresItsContentForAWidth) {
    SystemAllocator allocator;
    auto box = Make<SizeBox>(allocator);
    CHECK(box->MeasureForWidth(50) == Vec2{});
    REQUIRE(box->TryAddChild(Make<AreaElement>(allocator)));
    REQUIRE(box->Prepass(1));
    CHECK(box->MeasureForWidth(50) == Vec2(50, 20));

    // 최대 폭과 정한 폭이 내용의 폭이다.
    REQUIRE(box->SetSizeRange({0, 0}, {25, 1000}));
    CHECK(box->MeasureForWidth(50) == Vec2(25, 40));
    REQUIRE(box->SetWidthOverride(20));
    CHECK(box->MeasureForWidth(50) == Vec2(20, 50));
    REQUIRE(box->SetHeightOverride(7));
    CHECK(box->MeasureForWidth(50) == Vec2(20, 7));

    // 여백은 내용의 폭에서 뺀다.
    box->ClearHeightOverride();
    box->ClearWidthOverride();
    REQUIRE(box->SetSizeRange({0, 0}, {1000, 1000}));
    REQUIRE(box->ChildAt(0)->SetSlotPlacement({.padding = {5, 1, 5, 2}}));
    CHECK(box->MeasureForWidth(50) == Vec2(50, 28));
    box->ChildAt(0)->SetVisibility(Visibility::Collapsed);
    REQUIRE(box->Prepass(1));
    CHECK(box->MeasureForWidth(50) == Vec2{});
}

TEST(UiFramework_OverlayMeasuresTheTallestChildForAWidth) {
    SystemAllocator allocator;
    auto overlay = Make<Overlay>(allocator);
    auto fixed = Make<SizeBox>(allocator);
    REQUIRE(fixed->SetWidthOverride(30));
    REQUIRE(fixed->SetHeightOverride(15));
    REQUIRE(overlay->TryAddChild(Make<AreaElement>(allocator)));
    REQUIRE(overlay->TryAddChild(fixed));
    REQUIRE(overlay->Prepass(1));
    CHECK(overlay->MeasureForWidth(50) == Vec2(50, 20));
    CHECK(overlay->MeasureForWidth(200) == Vec2(200, 15));
}

TEST(UiFramework_WrapStackMeasuresItsLinesForAWidth) {
    SystemAllocator allocator;
    auto made = SharedPtr<WrapStack>::TryMake(allocator, allocator, StackDirection::Horizontal);
    REQUIRE(made);
    WrapStack& wrap = *made.Value();
    for (usize i = 0; i < 3; ++i) {
        auto box = Make<SizeBox>(allocator);
        REQUIRE(box->SetWidthOverride(40));
        REQUIRE(box->SetHeightOverride(10));
        REQUIRE(wrap.TryAddChild(box));
    }

    REQUIRE(wrap.SetSpacing({5, 4}));
    wrap.SetUseAllottedSize(true);
    REQUIRE(wrap.Prepass(1));
    CHECK(wrap.MeasureForWidth(130) == Vec2(130, 10));
    CHECK(wrap.MeasureForWidth(100) == Vec2(85, 24));
    CHECK(wrap.MeasureForWidth(40) == Vec2(40, 38));

    // 정한 길이로 나누는 것은 폭과 무관하다.
    wrap.SetUseAllottedSize(false);
    REQUIRE(wrap.SetPreferredExtent(90));
    REQUIRE(wrap.Prepass(1));
    CHECK(wrap.MeasureForWidth(500) == wrap.GetDesiredSize());
}

// 넘치지 않아도 남는 폭을 받는 칸은 그 폭으로 잰다.
TEST(UiFramework_HorizontalStackMeasuresFillChildrenForTheirShare) {
    SystemAllocator allocator;
    auto row = Make<HorizontalStack>(allocator);
    auto fixed = Make<SizeBox>(allocator);
    REQUIRE(fixed->SetWidthOverride(50));
    REQUIRE(row->TryAddSlot(fixed, {}));
    REQUIRE(row->TryAddSlot(Make<AreaElement>(allocator), Fill(1)));
    REQUIRE(row->Prepass(1));
    CHECK(row->MeasureForWidth(100).y == 20.0f);
    CHECK(row->MeasureForWidth(250).y == 5.0f);
    CHECK(row->MeasureForWidth(250).x == 150.0f);

    // 칸의 최대·최소 폭과 내용에 따라 나누는 칸도 배치와 같다.
    REQUIRE(row->SetSlotLayout(*row->ChildAt(1),
                               {.rule = StackSizeRule::Fill, .weight = 1, .maxSize = 25}));
    CHECK(row->MeasureForWidth(250).y == 40.0f);
    REQUIRE(
        row->SetSlotLayout(*row->ChildAt(1), {.rule = StackSizeRule::FillContent, .weight = 1}));
    CHECK(row->MeasureForWidth(100).y == 20.0f);
}

} // namespace measure_for_width_tests_file

} // namespace rocks::ui
