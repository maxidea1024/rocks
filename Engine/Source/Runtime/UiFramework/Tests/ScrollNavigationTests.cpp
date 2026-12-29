#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Scrolling/ScrollBar.h>
#include <UiFramework/Scrolling/ScrollView.h>

// 스크롤 영역 안의 초점 이동과 짧은 트랙의 손잡이를 본다(Docs/Design/UiToolkit 53.20절).

namespace rocks::ui::scroll_navigation_test {

// 초점을 받는 한 칸이다.
class ScrollNavigationCell final : public Frame {
    ROCKS_UI_ELEMENT(ScrollNavigationCell, Frame)

public:
    explicit ScrollNavigationCell(Allocator& allocator) noexcept : Frame(allocator) {
    }

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }
};

SharedPtr<ScrollNavigationCell> AddCell(Allocator& allocator, Element& parent, Vec2 size) noexcept {
    auto cell = SharedPtr<ScrollNavigationCell>::TryMake(allocator, allocator);
    if (!cell) {
        return {};
    }

    cell.Value()->SetDesiredSize(size);
    return parent.TryAddChild(cell.Value()) ? cell.Value() : SharedPtr<ScrollNavigationCell>{};
}

// 스크롤 영역 하나와 그 안에 쌓은 칸들이다.
struct ScrollBench {
    explicit ScrollBench(Allocator& allocator,
                         StackDirection direction = StackDirection::Vertical) noexcept
        : allocator(allocator), app(allocator), direction(direction) {
    }

    // count칸을 쌓고 영역을 앱의 루트로 둔다.
    bool Make(uint32 count, Vec2 cellSize) noexcept {
        auto madeScroll = SharedPtr<ScrollView>::TryMake(allocator, allocator, direction);
        auto madeStack = SharedPtr<StackPanel>::TryMake(allocator, allocator, direction);
        if (!madeScroll || !madeStack || !madeScroll.Value()->TryAddChild(madeStack.Value())) {
            return false;
        }

        scroll = madeScroll.Value();
        stack = madeStack.Value();
        for (uint32 i = 0; i < count; ++i) {
            if (!AddCell(allocator, *stack, cellSize)) {
                return false;
            }
        }

        app.SetRoot(scroll);
        return true;
    }

    SharedPtr<Element> At(usize index) const noexcept {
        return stack->ChildRefAt(index);
    }

    bool Layout(Vec2 size) noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(size, {}), 1));
    }

    bool Press(FocusDirection way) noexcept {
        const auto moved = app.Navigate(0, way, {}, FocusCause::Navigation);
        return moved && moved.Value();
    }

    bool Tab(bool forward = true) noexcept {
        const auto moved = app.MoveFocus(0, forward, false, FocusCause::Navigation);
        return moved && moved.Value();
    }

    Allocator& allocator;
    SharedPtr<ScrollView> scroll;
    SharedPtr<StackPanel> stack;
    Application app;
    StackDirection direction;
};

TEST(UiFramework_ScrollThumbLeavesRoomToDragOnAShortTrack) {
    CHECK(ScrollThumbLength(200, 0.5f) == 100);
    CHECK(ScrollThumbLength(200, 0.01f) == MinScrollThumbLength);
    CHECK(ScrollThumbLength(70, 0.01f) == MinScrollThumbLength);
    CHECK(ScrollThumbLength(20, 0.1f) == 10);
    CHECK(ScrollThumbLength(20, 0.75f) == 15);
    CHECK(ScrollThumbLength(20, 1) == 20);
    CHECK(ScrollThumbLength(0, 0.5f) == 0);

    // 높이 24, 막대 여백 2라서 트랙은 20이고 손잡이는 10이다. 10만큼 끌면 끝까지 간다.
    SystemAllocator allocator;
    ScrollBench bench(allocator);
    REQUIRE(bench.Make(10, {100, 20}));
    REQUIRE(bench.Layout({100, 24}));
    REQUIRE(bench.scroll->GetMaxScrollOffset() == 176);
    PointerEvent event{PointerEventType::Down, {95, 4}};
    event.button = input::MouseButton::Left;
    REQUIRE(bench.app.RoutePointer(event));
    REQUIRE(bench.scroll->IsScrolling());
    event.type = PointerEventType::Move;
    event.position = {95, 14};
    REQUIRE(bench.app.RoutePointer(event));
    CHECK(bench.scroll->GetScrollOffset() == 176);
    event.type = PointerEventType::Up;
    REQUIRE(bench.app.RoutePointer(event));
}

TEST(UiFramework_TabRevealsTheFocusedElementInAScrollView) {
    SystemAllocator allocator;
    ScrollBench bench(allocator);
    REQUIRE(bench.Make(5, {100, 20}));
    const Vec2 view{100, 40};
    REQUIRE(bench.Layout(view));
    // 앞의 둘은 보이므로 움직이지 않는다.
    for (int i = 0; i < 2; ++i) {
        REQUIRE(bench.Tab());
        REQUIRE(bench.Layout(view));
        CHECK(bench.scroll->GetScrollOffset() == 0);
    }

    REQUIRE(bench.Tab());
    REQUIRE(bench.Layout(view));
    CHECK(bench.app.GetFocus(0).Get() == bench.At(2).Get());
    CHECK(bench.scroll->GetScrollOffset() == 20);
    REQUIRE(bench.Tab());
    REQUIRE(bench.Tab());
    REQUIRE(bench.Layout(view));
    CHECK(bench.app.GetFocus(0).Get() == bench.At(4).Get());
    CHECK(bench.scroll->GetScrollOffset() == 60);
    // Shift+Tab으로 거슬러 올라간다. 네 번째 칸은 이미 보인다.
    REQUIRE(bench.Tab(false));
    REQUIRE(bench.Layout(view));
    CHECK(bench.scroll->GetScrollOffset() == 60);
    REQUIRE(bench.Tab(false));
    REQUIRE(bench.Layout(view));
    CHECK(bench.scroll->GetScrollOffset() == 40);
}

TEST(UiFramework_PointerAndDirectFocusDoNotScroll) {
    SystemAllocator allocator;
    ScrollBench bench(allocator);
    REQUIRE(bench.Make(5, {100, 20}));
    const Vec2 view{100, 40};
    REQUIRE(bench.Layout(view));
    REQUIRE(bench.app.SetFocus(0, bench.At(4), FocusCause::Pointer));
    REQUIRE(bench.Layout(view));
    CHECK(bench.scroll->GetScrollOffset() == 0);
    REQUIRE(bench.app.SetFocus(0, bench.At(3), FocusCause::Direct));
    REQUIRE(bench.Layout(view));
    CHECK(bench.scroll->GetScrollOffset() == 0);
    // 코드가 옮기는 초점(기본 원인 Direct)도 스크롤하지 않는다.
    const auto moved = bench.app.MoveFocus(0, true);
    REQUIRE(moved && moved.Value());
    REQUIRE(bench.Layout(view));
    CHECK(bench.app.GetFocus(0).Get() == bench.At(4).Get());
    CHECK(bench.scroll->GetScrollOffset() == 0);
}

TEST(UiFramework_AccessibleFocusRevealsTheElement) {
    SystemAllocator allocator;
    ScrollBench bench(allocator);
    REQUIRE(bench.Make(5, {100, 20}));
    const Vec2 view{100, 40};
    REQUIRE(bench.Layout(view));
    REQUIRE(bench.app.PerformAccessibleAction(bench.At(4), AccessibleAction::Focus));
    REQUIRE(bench.Layout(view));
    CHECK(bench.app.GetFocus(0).Get() == bench.At(4).Get());
    CHECK(bench.scroll->GetScrollOffset() == 60);
}

TEST(UiFramework_ArrowsReachClippedElementsBeforeLeavingTheScrollView) {
    SystemAllocator allocator;
    ScrollBench bench(allocator);
    REQUIRE(bench.Make(4, {100, 20}));
    // 영역(높이 40) 바로 아래에 바깥 칸이 있다. 둘을 감싼 요소는 Down을 바깥 칸으로 보내는
    // 규칙이 있지만, 영역 안에 갈 곳이 있는 동안은 쓰이지 않는다.
    auto root = SharedPtr<StackPanel>::TryMake(allocator, allocator, StackDirection::Vertical);
    REQUIRE(root);
    bench.app.SetRoot({});
    REQUIRE(root.Value()->TryAddSlot(bench.scroll, {.maxSize = 40}));
    const auto outside = AddCell(allocator, *root.Value(), {100, 20});
    REQUIRE(outside);
    const Guid outsideId{7, 7};
    outside->SetNavigationIdentity({}, outsideId);
    REQUIRE(root.Value()->SetNavigationRule(FocusDirection::Down,
                                            {NavigationRule::Explicit, outsideId}));
    bench.app.SetRoot(root.Value());
    const Vec2 view{100, 60};
    REQUIRE(bench.Layout(view));
    REQUIRE(bench.scroll->GetGeometry().size.y == 40);
    REQUIRE(bench.app.SetFocus(0, bench.At(0)));
    for (usize i = 1; i < 4; ++i) {
        REQUIRE(bench.Press(FocusDirection::Down));
        REQUIRE(bench.Layout(view));
        CHECK(bench.app.GetFocus(0).Get() == bench.At(i).Get());
    }

    CHECK(bench.scroll->GetScrollOffset() == 40);
    // 영역 안에 더 갈 곳이 없으니 밖으로 나간다.
    REQUIRE(bench.Press(FocusDirection::Down));
    CHECK(bench.app.GetFocus(0).Get() == outside.Get());
    // 되돌아오면 보이는 마지막 칸이고, 거기서 가려진 위 칸까지 간다.
    for (usize i = 4; i-- > 0;) {
        REQUIRE(bench.Press(FocusDirection::Up));
        REQUIRE(bench.Layout(view));
        CHECK(bench.app.GetFocus(0).Get() == bench.At(i).Get());
    }

    CHECK(bench.scroll->GetScrollOffset() == 0);
}

TEST(UiFramework_HorizontalArrowsReachClippedElements) {
    SystemAllocator allocator;
    ScrollBench bench(allocator, StackDirection::Horizontal);
    REQUIRE(bench.Make(4, {20, 30}));
    const Vec2 view{40, 40};
    REQUIRE(bench.Layout(view));
    REQUIRE(bench.app.SetFocus(0, bench.At(1)));
    // 스크롤 축이 아닌 방향은 움직이지 않는다.
    CHECK(!bench.Press(FocusDirection::Down));
    REQUIRE(bench.Press(FocusDirection::Right));
    REQUIRE(bench.Layout(view));
    CHECK(bench.app.GetFocus(0).Get() == bench.At(2).Get());
    CHECK(bench.scroll->GetScrollOffset() == 20);
}

TEST(UiFramework_StopBoundaryHoldsBeforeTheScrollView) {
    SystemAllocator allocator;
    ScrollBench bench(allocator);
    REQUIRE(bench.Make(4, {100, 20}));
    REQUIRE(bench.Layout({100, 40}));
    REQUIRE(bench.app.SetFocus(0, bench.At(1)));
    // 칸 자신이 경계다. 영역은 그 밖이므로 가려진 칸으로 가지 않는다.
    REQUIRE(bench.At(1)->SetNavigationRule(FocusDirection::Down, {NavigationRule::Stop}));
    CHECK(!bench.Press(FocusDirection::Down));
    CHECK(bench.app.GetFocus(0).Get() == bench.At(1).Get());
}

TEST(UiFramework_ArrowsStartFromAFocusScrolledOutOfView) {
    SystemAllocator allocator;
    ScrollBench bench(allocator);
    REQUIRE(bench.Make(10, {100, 20}));
    const Vec2 view{100, 40};
    REQUIRE(bench.Layout(view));
    // 첫 칸에 초점을 두고 끝까지 스크롤한다. 다음 칸은 보이는 여덟째가 아니라 둘째다.
    REQUIRE(bench.app.SetFocus(0, bench.At(0)));
    REQUIRE(bench.scroll->SetScrollOffset(160));
    REQUIRE(bench.Layout(view));
    REQUIRE(bench.Press(FocusDirection::Down));
    REQUIRE(bench.Layout(view));
    CHECK(bench.app.GetFocus(0).Get() == bench.At(1).Get());
    CHECK(bench.scroll->GetScrollOffset() == 20);
}

TEST(UiFramework_NestedScrollViewsBothRevealTheFocus) {
    SystemAllocator allocator;
    ScrollBench outer(allocator);
    REQUIRE(outer.Make(1, {100, 20}));
    // 바깥 내용(높이 100): 칸 0(0-20), 빈 곳 20, 칸 1(40-60), 높이 40인 안쪽 영역(60-100).
    // 안쪽 내용은 칸 넷(80)이다.
    auto second = SharedPtr<ScrollNavigationCell>::TryMake(allocator, allocator);
    auto inner = SharedPtr<ScrollView>::TryMake(allocator, allocator);
    auto stack = SharedPtr<StackPanel>::TryMake(allocator, allocator, StackDirection::Vertical);
    REQUIRE(second && inner && stack);
    second.Value()->SetDesiredSize({100, 20});
    REQUIRE(outer.stack->TryAddSlot(second.Value(), {.before = 20}));
    REQUIRE(inner.Value()->TryAddChild(stack.Value()));
    REQUIRE(outer.stack->TryAddSlot(inner.Value(), {.maxSize = 40}));
    for (int i = 0; i < 4; ++i) {
        REQUIRE(AddCell(allocator, *stack.Value(), {100, 20}));
    }

    const Vec2 view{100, 40};
    REQUIRE(outer.Layout(view));
    REQUIRE(inner.Value()->GetMaxScrollOffset() == 40);
    REQUIRE(outer.scroll->GetMaxScrollOffset() == 60);
    REQUIRE(outer.app.SetFocus(0, stack.Value()->ChildRefAt(2)));
    REQUIRE(outer.Tab());
    REQUIRE(outer.Layout(view));
    CHECK(outer.app.GetFocus(0).Get() == stack.Value()->ChildAt(3));
    CHECK(inner.Value()->GetScrollOffset() == 40);
    CHECK(outer.scroll->GetScrollOffset() == 60);

    // 안쪽을 끝까지 내린 채 바깥을 처음으로 되돌린다. 안쪽에서 밀려난 첫 칸은 바깥 좌표 20-40에
    // 있어 칸 1보다 가깝지만, 가려져 있으므로 고르지 않는다.
    REQUIRE(outer.scroll->SetScrollOffset(0));
    REQUIRE(outer.Layout(view));
    REQUIRE(outer.app.SetFocus(0, outer.At(0)));
    REQUIRE(outer.Press(FocusDirection::Down));
    REQUIRE(outer.Layout(view));
    CHECK(outer.app.GetFocus(0).Get() == second.Value().Get());
    CHECK(outer.scroll->GetScrollOffset() == 20);
    REQUIRE(outer.Press(FocusDirection::Down));
    CHECK(outer.app.GetFocus(0).Get() == stack.Value()->ChildAt(2));
}

TEST(UiFramework_RevealingATallElementShowsItsStart) {
    SystemAllocator allocator;
    ScrollBench bench(allocator);
    REQUIRE(bench.Make(1, {100, 20}));
    const auto tall = AddCell(allocator, *bench.stack, {100, 90});
    REQUIRE(tall);
    const Vec2 view{100, 40};
    REQUIRE(bench.Layout(view));
    REQUIRE(bench.app.SetFocus(0, bench.At(0)));
    REQUIRE(bench.Tab());
    REQUIRE(bench.Layout(view));
    CHECK(bench.app.GetFocus(0).Get() == tall.Get());
    CHECK(bench.scroll->GetScrollOffset() == 20);
}

} // namespace rocks::ui::scroll_navigation_test
