#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>

namespace rocks::ui {

TEST(UiFramework_ButtonBalancesPressReleaseAndHonorsInputMethods) {
    SystemAllocator allocator;
    Button button(allocator);
    REQUIRE(button.Arrange(Geometry::Root({40, 24}, {})));
    uint32 presses = 0, releases = 0, clicks = 0;
    button.SetOnPressed(Delegate<void()>::CreateLambda([&]() noexcept { ++presses; }));
    button.SetOnReleased(Delegate<void()>::CreateLambda([&]() noexcept { ++releases; }));
    button.SetOnClicked(Delegate<void()>::CreateLambda([&]() noexcept { ++clicks; }));
    REQUIRE(button.SetInputMethods(ButtonClickMethod::Down, ButtonClickMethod::Precise,
                                   ButtonPressMethod::Down));
    // Down 활성은 capture하지 않는다(UE SButton — 여는 버튼에서 끌어 메뉴 항목에서 뗄 수 있게).
    const PointerReply downReply = button.OnPointerEvent({PointerEventType::Down, {5, 5}});
    REQUIRE(downReply.handled);
    CHECK(!downReply.capture);
    CHECK(presses == 1 && clicks == 1);
    button.OnPointerCaptureLost(PointerSource::Mouse, 0, 0);
    CHECK(releases == 1 && !button.IsPressed());
    button.OnPointerCaptureLost(PointerSource::Mouse, 0, 0);
    CHECK(releases == 1);
    REQUIRE(button.OnPointerEvent({PointerEventType::Down, {5, 5}, 1, 0, PointerSource::Touch})
                .handled);
    REQUIRE(button.OnPointerEvent({PointerEventType::Move, {20, 5}, 1, 0, PointerSource::Touch})
                .releaseCapture);
    CHECK(presses == 2 && releases == 2 && clicks == 1);
    REQUIRE(button.SendKey(0, input::InputEvent::KeyDown(input::Key::Space)).IsHandled());
    CHECK(clicks == 2 && presses == 3);
    button.SetFocusable(false);
    CHECK(releases == 3 && !button.SupportsKeyboardFocus());
    CHECK(!button.SendKey(0, input::InputEvent::KeyUp(input::Key::Space)).IsHandled());
    REQUIRE(button.SetInputMethods(ButtonClickMethod::Up, ButtonClickMethod::DownAndUp,
                                   ButtonPressMethod::Up));
    // 누름 없는 마우스 뗌은 hover 중일 때만 활성한다(UE IsHovered — 20.15절).
    CHECK(!button.OnPointerEvent({PointerEventType::Up, {5, 5}}).handled);
    CHECK(clicks == 2);
    button.OnMouseEnter(0);
    REQUIRE(button.OnPointerEvent({PointerEventType::Up, {5, 5}}).handled);
    CHECK(clicks == 3);
    button.OnMouseLeave(0);
}

// Down 활성으로 누른 채 커서가 떠나면 눌림을 푼다(capture가 없어 뗌을 못 받을 수 있다 — UE
// SButton::OnMouseLeave).
TEST(UiFramework_ButtonDownMethodReleasesOnLeave) {
    SystemAllocator allocator;
    Button button(allocator);
    REQUIRE(button.Arrange(Geometry::Root({40, 24}, {})));
    uint32 releases = 0;
    button.SetOnReleased(Delegate<void()>::CreateLambda([&]() noexcept { ++releases; }));
    REQUIRE(button.SetInputMethods(ButtonClickMethod::Down, ButtonClickMethod::DownAndUp,
                                   ButtonPressMethod::DownAndUp));
    button.OnMouseEnter(0);
    REQUIRE(button.OnPointerEvent({PointerEventType::Down, {5, 5}}).handled);
    CHECK(button.IsPressed());
    button.OnMouseLeave(0);
    CHECK(!button.IsPressed() && releases == 1);
    // 기본(누르고 뗌)은 capture가 있어 떠나도 눌림을 쥔다.
    REQUIRE(button.SetInputMethods(ButtonClickMethod::DownAndUp, ButtonClickMethod::DownAndUp,
                                   ButtonPressMethod::DownAndUp));
    button.OnMouseEnter(0);
    REQUIRE(button.OnPointerEvent({PointerEventType::Down, {5, 5}}).capture);
    button.OnMouseLeave(0);
    CHECK(button.IsPressed());
    button.OnPointerCaptureLost(PointerSource::Mouse, 0, 0);
    REQUIRE(!button.IsPressed());
    // 터치는 Down·Precise 활성이어도 capture한다 — Rocks 터치에는 이탈이 없어 이탈로 눌림을 풀 수
    // 없다(20.15절). 뗌이 capture로 돌아와 눌림을 푼다.
    REQUIRE(button.SetInputMethods(ButtonClickMethod::Down, ButtonClickMethod::Down,
                                   ButtonPressMethod::DownAndUp));
    const PointerReply touchDown =
        button.OnPointerEvent({PointerEventType::Down, {5, 5}, 1, 0, PointerSource::Touch});
    CHECK(touchDown.handled && touchDown.capture);
    REQUIRE(button.OnPointerEvent({PointerEventType::Up, {60, 5}, 1, 0, PointerSource::Touch})
                .releaseCapture);
    CHECK(!button.IsPressed());
    REQUIRE(button.SetInputMethods(ButtonClickMethod::Down, ButtonClickMethod::Precise,
                                   ButtonPressMethod::DownAndUp));
    CHECK(button.OnPointerEvent({PointerEventType::Down, {5, 5}, 1, 0, PointerSource::Touch})
              .capture);
    button.OnPointerCaptureLost(PointerSource::Touch, 0, 1);
    CHECK(!button.IsPressed());
}

// 누름 없는 뗌의 hover는 뗀 사용자의 것이다 — 다른 사용자의 커서가 위에 있어도 실행하지
// 않는다(20.15절).
TEST(UiFramework_ButtonUnpressedReleaseUsesTheReleasingUsersHover) {
    SystemAllocator allocator;
    auto made = SharedPtr<Button>::TryMake(allocator, allocator);
    REQUIRE(made);
    SharedPtr<Button> button = Move(made.Value());
    uint32 clicks = 0;
    button->SetOnClicked(Delegate<void()>::CreateLambda([&]() noexcept { ++clicks; }));
    REQUIRE(button->SetInputMethods(ButtonClickMethod::Up, ButtonClickMethod::DownAndUp,
                                    ButtonPressMethod::Up));
    Application app(allocator);
    app.SetRoot(button);
    REQUIRE(app.UpdatePaintCache(Geometry::Root({40, 24}, {}), 1));
    // 사용자 1의 커서만 버튼 위다.
    REQUIRE(app.RoutePointer({PointerEventType::Move, {5, 5}, 0, 1}));
    REQUIRE(app.IsHovered(*button, 1) && !app.IsHovered(*button, 0));
    CHECK(!button->OnPointerEvent({PointerEventType::Up, {5, 5}, 0, 0}).handled);
    CHECK(clicks == 0);
    CHECK(button->OnPointerEvent({PointerEventType::Up, {5, 5}, 0, 1}).handled);
    CHECK(clicks == 1);
    app.Shutdown();
}

TEST(UiFramework_ButtonPaintsFirstHoverAndLastLeaveAcrossUsers) {
    SystemAllocator allocator;
    Button button(allocator);
    REQUIRE(button.Arrange(Geometry::Root({16, 16}, {})));
    uint32 enters = 0, leaves = 0;
    button.SetOnHovered(Delegate<void()>::CreateLambda([&]() noexcept { ++enters; }));
    button.SetOnUnhovered(Delegate<void()>::CreateLambda([&]() noexcept { ++leaves; }));
    button.OnMouseEnter(0);
    button.OnMouseEnter(1);
    button.OnMouseLeave(0);
    CHECK(button.IsHovered() && enters == 1 && leaves == 0);
    PaintList list(allocator);
    REQUIRE(button.OnPaint(list, 0));
    REQUIRE(list.Boxes().Size() == 1);
    // 올림 상태는 기본 스타일의 올림 brush(RB(Hover, 4, Input, 1))다.
    CHECK(list.Boxes()[0].color == DefaultThemeColors().Get(ThemeSlot::Hover));
    button.OnMouseLeave(1);
    CHECK(!button.IsHovered() && leaves == 1);
}

} // namespace rocks::ui
