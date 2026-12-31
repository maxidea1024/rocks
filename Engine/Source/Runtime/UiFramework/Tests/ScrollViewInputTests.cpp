#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Scrolling/ScrollView.h>

namespace rocks::ui {

TEST(UiFramework_HorizontalScrollUsesContentCoordinatesAndTracksCapturedDrag) {
    SystemAllocator allocator;
    auto stack = SharedPtr<StackPanel>::TryMake(allocator, allocator, StackDirection::Horizontal);
    auto scroll = SharedPtr<ScrollView>::TryMake(allocator, allocator, StackDirection::Horizontal);
    REQUIRE(stack && scroll);
    for (int i = 0; i < 4; ++i) {
        auto item = SharedPtr<Frame>::TryMake(allocator, allocator);
        REQUIRE(item);
        item.Value()->SetDesiredSize({40, 20});
        REQUIRE(stack.Value()->TryAddChild(item.Value()));
    }

    auto& view = *scroll.Value();
    REQUIRE(view.TryAddChild(stack.Value()));
    view.SetRightDragScrolling(true);
    view.ScrollToEnd();
    Application app(allocator);
    app.SetRoot(scroll.Value());
    auto geometry = Geometry::Root({60, 20}, {});
    REQUIRE(app.UpdatePaintCache(geometry, 1));
    CHECK(view.GetScrollOffset() == 100);
    const auto& first = *stack.Value()->ChildAt(0);
    REQUIRE(view.ScrollIntoView(first, ScrollIntoViewAlignment::Start));
    CHECK(view.GetScrollOffset() == 0);
    REQUIRE(app.UpdatePaintCache(geometry, 1));
    int changed = 0;
    view.SetOnUserScrolled(
        Delegate<void(float)>::CreateLambda([&changed](float) noexcept { ++changed; }));
    PointerEvent event{PointerEventType::Down, {45, 6}};
    event.button = input::MouseButton::Right;
    REQUIRE(app.RoutePointer(event));
    CHECK(view.IsScrolling() && app.HasMouseCapture(view, 0, 0));
    event.type = PointerEventType::Move;
    event.position = {15, 6};
    REQUIRE(app.RoutePointer(event));
    CHECK(changed == 1 && view.GetScrollOffset() == 30);
    event.type = PointerEventType::Up;
    REQUIRE(app.RoutePointer(event));
    CHECK(!view.IsScrolling() && !app.HasMouseCapture(view, 0, 0));
    CHECK(view.GetViewFraction() == 0.375f && view.GetViewOffsetFraction() == 0.1875f);
}

namespace scroll_view_input_tests_file {

// 폭이 반이면 높이가 두 배다(줄바꿈 글).
class Wrapping final : public Element {
    ROCKS_UI_ELEMENT(Wrapping, Element)

public:
    explicit Wrapping(Allocator& allocator) noexcept : Element(allocator) {
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return {100, 40};
    }

    Vec2 MeasureForWidth(float width) noexcept override {
        return {width, 4000.0f / width};
    }
};

} // namespace scroll_view_input_tests_file

using scroll_view_input_tests_file::Wrapping;

TEST(UiFramework_ScrollViewMeasuresItsContentForAWidth) {
    SystemAllocator allocator;
    auto content = SharedPtr<Wrapping>::TryMake(allocator, allocator);
    auto down = SharedPtr<ScrollView>::TryMake(allocator, allocator, StackDirection::Vertical);
    auto across = SharedPtr<ScrollView>::TryMake(allocator, allocator, StackDirection::Horizontal);
    REQUIRE(content && down && across);
    ScrollView& view = *down.Value();
    CHECK(view.MeasureForWidth(50) == Vec2{});
    view.SetScrollBarPlacement(ScrollBarPlacement::Overlay);
    REQUIRE(view.TryAddChild(content.Value()));
    REQUIRE(view.Prepass(1));
    CHECK(view.MeasureForWidth(50).y == 80 && view.MeasureForWidth(200).y == 20);
    // 자리를 차지하는 막대가 늘 보이면 그만큼 좁은 폭에서 잰다.
    view.SetScrollBarPlacement(ScrollBarPlacement::Reserve);
    view.SetScrollBarVisibility(ScrollBarVisibility::Always);
    CHECK(view.MeasureForWidth(50).y > 80 && view.MeasureForWidth(50).x == 50);
    // 접힌 내용은 높이가 없다.
    content.Value()->SetVisibility(Visibility::Collapsed);
    REQUIRE(view.Prepass(1));
    CHECK(view.MeasureForWidth(50).y == 0);

    // 가로로 스크롤하면 폭이 높이를 바꾸지 않는다.
    auto wide = SharedPtr<Wrapping>::TryMake(allocator, allocator);
    REQUIRE(wide && across.Value()->TryAddChild(wide.Value()));
    REQUIRE(across.Value()->Prepass(1));
    CHECK(across.Value()->MeasureForWidth(50) == across.Value()->GetDesiredSize());
}

} // namespace rocks::ui
