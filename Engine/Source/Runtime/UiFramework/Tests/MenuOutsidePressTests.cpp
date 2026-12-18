#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/InputAdapter.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Popups/MenuAnchor.h>

// 메뉴 바깥 누름이다(Docs/Design/UiToolkit 20.15절 — UE 메뉴 stack은 누름을 아래 위젯에 보낸 뒤
// 초점이 메뉴 밖으로 가면 닫는다, 47장 UP2c). 메뉴 층은 hit되지 않아 메뉴 밖은 아래 요소가 hover·
// 누름을 받는다. 안·밖은 라우팅 전에 잡은 누름 경로로 정한다.

namespace rocks::ui {

namespace menu_outside_press_tests_file {

// 누르면 문맥 메뉴를 연다(다른 노드 위 오른쪽 클릭처럼 누름 처리기가 메뉴를 여는 요소).
class MenuOpener final : public Frame {
    ROCKS_UI_ELEMENT(MenuOpener, Frame)

public:
    explicit MenuOpener(Allocator& allocator) noexcept : Frame(allocator) {
    }

    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override {
        if (event.type != PointerEventType::Down || menu == nullptr) {
            return {};
        }

        opened = static_cast<bool>(menu->OpenAt({}, event.userId, FocusCause::Pointer));
        return {.handled = true};
    }

    MenuAnchor* menu = nullptr;
    bool opened = false;
};

// 누르는 순간 메뉴를 닫는다(누름에서 실행하고 메뉴를 닫는 항목 — 층이 해제되어 이 요소의 부모
// 사슬이 끊긴다).
class MenuCloser final : public Frame {
    ROCKS_UI_ELEMENT(MenuCloser, Frame)

public:
    explicit MenuCloser(Allocator& allocator) noexcept : Frame(allocator) {
    }

    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override {
        if (event.type != PointerEventType::Down || menu == nullptr) {
            return {};
        }

        menu->Close();
        return {.handled = true};
    }

    MenuAnchor* menu = nullptr;
};

// 콤보처럼 마우스를 누를 때 여는 anchor다.
class PressAnchor final : public MenuAnchor {
    ROCKS_UI_ELEMENT(PressAnchor, MenuAnchor)

public:
    explicit PressAnchor(Allocator& allocator) noexcept : MenuAnchor(allocator) {
        OpenOnMousePress();
    }
};

constexpr Vec2 MenuArea{200, 120};
constexpr Vec2 MenuSize{40, 40};
constexpr Vec2 InnerMenuSize{10, 10};
constexpr Vec2 AnchorPoint{10, 10};
constexpr Vec2 OtherPoint{110, 10};
constexpr Vec2 OpenerPoint{110, 50};
constexpr Vec2 PlainPoint{170, 10};
// 메뉴(0,20)–(40,60) 안: 안쪽 anchor(0,20)–(10,30), 그 메뉴(0,30)–(10,40).
constexpr Vec2 MenuPoint{20, 40};
constexpr Vec2 InnerAnchorPoint{5, 25};
constexpr Vec2 InnerMenuPoint{5, 35};

// 왼쪽 위 누를 때 여는 anchor(40×20, 메뉴는 그 아래 40×40 — 안 왼쪽 위에 하위 메뉴 anchor),
// 오른쪽 위 버튼, 그 아래 문맥 메뉴를 여는 요소, 오른쪽 끝 기본(누르고 뗌) anchor.
struct MenuBench {
    SystemAllocator allocator;
    Application app{allocator};
    SharedPtr<Overlay> root;
    SharedPtr<MenuAnchor> anchor;
    SharedPtr<MenuAnchor> inner;
    SharedPtr<MenuAnchor> plain;
    SharedPtr<Button> other;
    SharedPtr<MenuOpener> opener;
    SharedPtr<MenuAnchor> context;
    uint32 clicked = 0;

    static Result<SharedPtr<Element>> MakeMenu(Allocator& allocator) noexcept {
        auto menu = SharedPtr<Frame>::TryMake(allocator, allocator);
        if (!menu) {
            return Result<SharedPtr<Element>>::Failure(menu.Error());
        }

        menu.Value()->SetDesiredSize(MenuSize);
        return Result<SharedPtr<Element>>::Success(menu.Value());
    }

    // 메뉴 안 왼쪽 위에 하위 메뉴 anchor를 둔다. 하위 메뉴 내용은 누르면 하위 메뉴를 닫는다.
    Result<SharedPtr<Element>> MakeOuterMenu() noexcept {
        auto menu = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
        if (!menu || !canvas || !inner) {
            return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
        }

        menu.Value()->SetDesiredSize(MenuSize);
        if (auto added = menu.Value()->TryAddChild(canvas.Value()); !added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }

        if (inner->Parent()) {
            (void)inner->Parent()->RemoveChild(*inner);
        }

        if (auto added =
                canvas.Value()->TryAddSlot(inner, {.offset = {0, 0, 10, 10}, .alignment = {}});
            !added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }

        return Result<SharedPtr<Element>>::Success(menu.Value());
    }

    Result<SharedPtr<Element>> MakeInnerMenu() noexcept {
        auto closer = SharedPtr<MenuCloser>::TryMake(allocator, allocator);
        if (!closer) {
            return Result<SharedPtr<Element>>::Failure(closer.Error());
        }

        closer.Value()->SetDesiredSize(InnerMenuSize);
        closer.Value()->menu = inner.Get();
        return Result<SharedPtr<Element>>::Success(closer.Value());
    }

    bool Build() noexcept {
        auto madeRoot = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
        auto madeAnchor = SharedPtr<PressAnchor>::TryMake(allocator, allocator);
        auto madeInner = SharedPtr<MenuAnchor>::TryMake(allocator, allocator);
        auto madePlain = SharedPtr<MenuAnchor>::TryMake(allocator, allocator);
        auto madeOther = SharedPtr<Button>::TryMake(allocator, allocator);
        auto madeOpener = SharedPtr<MenuOpener>::TryMake(allocator, allocator);
        auto madeContext = MenuAnchor::MakeContextAnchor(allocator);
        if (!madeRoot || !canvas || !madeAnchor || !madeInner || !madePlain || !madeOther ||
            !madeOpener || !madeContext) {
            return false;
        }

        root = madeRoot.Value();
        anchor = madeAnchor.Value();
        inner = madeInner.Value();
        plain = madePlain.Value();
        other = madeOther.Value();
        opener = madeOpener.Value();
        context = madeContext.Value();
        anchor->SetMenuFactory(
            MenuAnchor::MenuFactory::CreateLambda([this]() noexcept { return MakeOuterMenu(); }));
        inner->SetMenuFactory(
            MenuAnchor::MenuFactory::CreateLambda([this]() noexcept { return MakeInnerMenu(); }));
        plain->SetMenuFactory(MenuAnchor::MenuFactory::CreateLambda(
            [this]() noexcept { return MakeMenu(allocator); }));
        context->SetMenuFactory(MenuAnchor::MenuFactory::CreateLambda(
            [this]() noexcept { return MakeMenu(allocator); }));
        other->SetOnClicked(Delegate<void()>::CreateLambda([this]() noexcept { ++clicked; }));
        opener->menu = context.Get();
        const bool placed =
            root->TryAddChild(canvas.Value()) &&
            canvas.Value()->TryAddSlot(anchor, {.offset = {0, 0, 40, 20}, .alignment = {}}) &&
            canvas.Value()->TryAddSlot(other, {.offset = {100, 0, 40, 20}, .alignment = {}}) &&
            canvas.Value()->TryAddSlot(opener, {.offset = {100, 40, 40, 20}, .alignment = {}}) &&
            canvas.Value()->TryAddSlot(plain, {.offset = {160, 0, 20, 20}, .alignment = {}}) &&
            canvas.Value()->TryAddSlot(context, {.offset = {150, 40, 0, 0}, .alignment = {}});
        if (!placed) {
            return false;
        }

        app.SetRoot(root);
        return Draw();
    }

    bool Draw() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(MenuArea, {}), 1));
    }

    bool Press(PointerEventType type, Vec2 at,
               PointerSource source = PointerSource::Mouse) noexcept {
        PointerEvent event{type, at};
        event.source = source;
        return static_cast<bool>(app.RoutePointer(event)) && Draw();
    }

    bool Click(Vec2 at, PointerSource source = PointerSource::Mouse) noexcept {
        return Press(PointerEventType::Down, at, source) && Press(PointerEventType::Up, at, source);
    }
};

} // namespace menu_outside_press_tests_file

// 열린 메뉴 밖은 아래 버튼이 hover를 받고, 바깥 누름은 그 버튼에 간 뒤 메뉴를 닫는다(한 번 눌러
// 버튼이 눌린다).
TEST(UiFramework_MenuOutsidePressReachesWidgetBelow) {
    menu_outside_press_tests_file::MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.anchor->Open());
    REQUIRE(bench.Draw());
    REQUIRE(bench.Press(PointerEventType::Move, menu_outside_press_tests_file::OtherPoint));
    CHECK(bench.app.IsHovered(*bench.other));
    CHECK(bench.anchor->IsOpen());

    REQUIRE(bench.Click(menu_outside_press_tests_file::OtherPoint));
    CHECK(!bench.anchor->IsOpen());
    CHECK(bench.clicked == 1);

    // 메뉴 안 누름은 닫지 않는다.
    REQUIRE(bench.anchor->Open());
    REQUIRE(bench.Draw());
    REQUIRE(bench.Click(menu_outside_press_tests_file::MenuPoint));
    CHECK(bench.anchor->IsOpen());
}

// 여는 버튼은 마우스를 누를 때 열고, 열린 동안 누르면 닫고 다시 열지 않는다(UE SComboButton
// ClickMethod MouseDown·ShouldOpenDueToClick).
TEST(UiFramework_MenuAnchorPressTogglesOnDown) {
    menu_outside_press_tests_file::MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Press(PointerEventType::Down, menu_outside_press_tests_file::AnchorPoint));
    CHECK(bench.anchor->IsOpen());
    REQUIRE(bench.Press(PointerEventType::Up, menu_outside_press_tests_file::AnchorPoint));
    CHECK(bench.anchor->IsOpen());

    REQUIRE(bench.Press(PointerEventType::Down, menu_outside_press_tests_file::AnchorPoint));
    CHECK(!bench.anchor->IsOpen());
    REQUIRE(bench.Press(PointerEventType::Up, menu_outside_press_tests_file::AnchorPoint));
    CHECK(!bench.anchor->IsOpen());
}

// 기본 anchor는 Button처럼 누르고 뗄 때 연다 — 누른 채 벗어나면 열지 않는다(20.15절).
TEST(UiFramework_MenuAnchorDefaultOpensOnRelease) {
    menu_outside_press_tests_file::MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Press(PointerEventType::Down, menu_outside_press_tests_file::PlainPoint));
    CHECK(!bench.plain->IsOpen());
    REQUIRE(bench.Press(PointerEventType::Up, menu_outside_press_tests_file::PlainPoint));
    CHECK(bench.plain->IsOpen());

    REQUIRE(bench.Click(menu_outside_press_tests_file::PlainPoint));
    CHECK(!bench.plain->IsOpen());
    REQUIRE(bench.Press(PointerEventType::Down, menu_outside_press_tests_file::PlainPoint));
    REQUIRE(bench.Press(PointerEventType::Up, menu_outside_press_tests_file::OtherPoint));
    CHECK(!bench.plain->IsOpen());
}

// 터치는 뗄 때 활성이다. 열린 동안 anchor를 누름은 메뉴 stack 안이라 닫지 않고, 뗄 때 닫는다.
TEST(UiFramework_MenuAnchorTouchClosesOnRelease) {
    menu_outside_press_tests_file::MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Click(menu_outside_press_tests_file::AnchorPoint, PointerSource::Touch));
    CHECK(bench.anchor->IsOpen());
    REQUIRE(bench.Press(PointerEventType::Down, menu_outside_press_tests_file::AnchorPoint,
                        PointerSource::Touch));
    CHECK(bench.anchor->IsOpen());
    REQUIRE(bench.Press(PointerEventType::Up, menu_outside_press_tests_file::AnchorPoint,
                        PointerSource::Touch));
    CHECK(!bench.anchor->IsOpen());
}

// 누름 처리기가 연 메뉴는 그 누름으로 닫지 않는다(라우팅 중 붙은 관찰자는 이번 누름을 받지
// 않는다). 앞서 열린 메뉴는 닫힌다. 같은 anchor를 닫고 다시 열어도(OpenAt) 열린 채다.
TEST(UiFramework_MenuOpenedByPressStaysOpen) {
    menu_outside_press_tests_file::MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.anchor->Open());
    REQUIRE(bench.Draw());
    REQUIRE(bench.Click(menu_outside_press_tests_file::OpenerPoint));
    CHECK(bench.opener->opened);
    CHECK(!bench.anchor->IsOpen());
    CHECK(bench.context->IsOpen());

    REQUIRE(bench.Click(menu_outside_press_tests_file::OpenerPoint));
    CHECK(bench.context->IsOpen());

    REQUIRE(bench.Click(menu_outside_press_tests_file::OtherPoint));
    CHECK(!bench.context->IsOpen());
    CHECK(bench.clicked == 1);
}

// 하위 메뉴 안 누름은 부모 메뉴 안이다. 그 누름에서 하위 메뉴가 닫혀(층 해제) 누른 요소의 부모
// 사슬이 끊겨도, 라우팅 전에 잡은 누름 경로로 판정해 부모 메뉴는 열린 채다(UP2c 리뷰 M1).
TEST(UiFramework_MenuClosedByItsPressKeepsParentOpen) {
    menu_outside_press_tests_file::MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.anchor->Open());
    REQUIRE(bench.Draw());
    REQUIRE(bench.Click(menu_outside_press_tests_file::InnerAnchorPoint));
    REQUIRE(bench.inner->IsOpen());

    REQUIRE(bench.Press(PointerEventType::Down, menu_outside_press_tests_file::InnerMenuPoint));
    CHECK(!bench.inner->IsOpen());
    CHECK(bench.anchor->IsOpen());
    REQUIRE(bench.Press(PointerEventType::Up, menu_outside_press_tests_file::InnerMenuPoint));
    CHECK(bench.anchor->IsOpen());
}

// 부모 메뉴의 다른 곳을 누르면 하위 메뉴만 닫힌다(UE OnMenuContentLostFocus — 새 초점이 든 메뉴
// 아래 하위 메뉴만 닫는다).
TEST(UiFramework_SubMenuClosesOnParentMenuPress) {
    menu_outside_press_tests_file::MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.anchor->Open());
    REQUIRE(bench.Draw());
    REQUIRE(bench.Click(menu_outside_press_tests_file::InnerAnchorPoint));
    REQUIRE(bench.inner->IsOpen());

    REQUIRE(bench.Click(menu_outside_press_tests_file::MenuPoint));
    CHECK(!bench.inner->IsOpen());
    CHECK(bench.anchor->IsOpen());
}

// 알림 중에 붙인 관찰자(관찰자가 연 메뉴)는 거절되지 않고 알림 뒤 붙는다 — 이번 누름은 받지
// 않고 다음 바깥 누름에 닫힌다(UP2c 리뷰 L1).
TEST(UiFramework_PressObserverAddedDuringNotifyWatchesNextPress) {
    menu_outside_press_tests_file::MenuBench bench;
    REQUIRE(bench.Build());
    bool opened = false;
    auto observer = bench.app.AddPressObserver(Application::PressObserver::CreateLambda(
        [&bench, &opened](const PointerEvent&, Span<const SharedPtr<Element>>) noexcept {
            if (!opened) {
                opened = static_cast<bool>(bench.context->Open());
            }
        }));
    REQUIRE(observer);

    REQUIRE(bench.Click(menu_outside_press_tests_file::OtherPoint));
    CHECK(opened);
    CHECK(bench.context->IsOpen());

    REQUIRE(bench.Click(menu_outside_press_tests_file::OtherPoint));
    CHECK(!bench.context->IsOpen());
    CHECK(bench.clicked == 2);
    bench.app.RemovePressObserver(observer.Value());
}

// 여는 버튼(누를 때 활성)은 capture하지 않아, 누른 채 끌어 메뉴 항목 위에서 떼면 그 항목이
// 실행된다(UE MouseDown 버튼과 MouseUp 항목 — 20.15절, UP2c 리뷰 M1).
TEST(UiFramework_MenuDragFromOpenerActivatesItem) {
    menu_outside_press_tests_file::MenuBench bench;
    REQUIRE(bench.Build());
    uint32 itemClicks = 0;
    bench.anchor->SetMenuFactory(MenuAnchor::MenuFactory::CreateLambda(
        [&bench, &itemClicks]() noexcept -> Result<SharedPtr<Element>> {
            auto item = SharedPtr<Button>::TryMake(bench.allocator, bench.allocator);
            if (!item) {
                return Result<SharedPtr<Element>>::Failure(item.Error());
            }

            item.Value()->SetDesiredSize(menu_outside_press_tests_file::MenuSize);
            if (auto set = item.Value()->SetInputMethods(ButtonClickMethod::Up,
                                                         ButtonClickMethod::DownAndUp,
                                                         ButtonPressMethod::DownAndUp);
                !set) {
                return Result<SharedPtr<Element>>::Failure(set.Error());
            }

            item.Value()->SetOnClicked(
                Delegate<void()>::CreateLambda([&itemClicks]() noexcept { ++itemClicks; }));
            return Result<SharedPtr<Element>>::Success(item.Value());
        }));
    REQUIRE(bench.Press(PointerEventType::Move, menu_outside_press_tests_file::AnchorPoint));
    REQUIRE(bench.Press(PointerEventType::Down, menu_outside_press_tests_file::AnchorPoint));
    CHECK(bench.anchor->IsOpen());
    CHECK(!bench.app.HasAnyPointerCapture());
    CHECK(bench.anchor->IsPressed());
    REQUIRE(bench.Press(PointerEventType::Move, menu_outside_press_tests_file::MenuPoint));
    // 떠나면 여는 버튼의 눌림이 풀린다.
    CHECK(!bench.anchor->IsPressed());
    REQUIRE(bench.Press(PointerEventType::Up, menu_outside_press_tests_file::MenuPoint));
    CHECK(itemClicks == 1);
}

// 창이 초점을 잃으면(다른 창을 누름·앱 전환) 열린 메뉴와 하위 메뉴를 모두 닫는다(UE
// FMenuStack::OnWindowActivated — 메뉴가 아닌 창이 활성화되면 DismissAll). 창 테두리 누름도 닫는다.
TEST(UiFramework_MenuClosesWhenWindowLosesFocus) {
    menu_outside_press_tests_file::MenuBench bench;
    REQUIRE(bench.Build());
    InputAdapter adapter(bench.app);
    REQUIRE(bench.anchor->Open());
    REQUIRE(bench.Draw());
    REQUIRE(bench.inner->Open());
    REQUIRE(bench.Draw());
    REQUIRE(bench.app.HasOpenPopups());

    REQUIRE(adapter.Route(input::InputEvent::FocusLost()));
    REQUIRE(bench.Draw());
    CHECK(!bench.inner->IsOpen());
    CHECK(!bench.anchor->IsOpen());
    CHECK(!bench.app.HasOpenPopups());

    REQUIRE(bench.plain->Open());
    REQUIRE(bench.Draw());
    input::InputEvent frame;
    frame.type = input::InputEventType::NonClientPressed;
    REQUIRE(adapter.Route(frame));
    REQUIRE(bench.Draw());
    CHECK(!bench.plain->IsOpen());
}

// 초점 밖 Esc(20.15절 — Strata STD239): 마우스로 연 메뉴는 초점을 넣지 않으므로 초점이 메뉴 밖에
// 남는다. 그래도 Esc가 메뉴를 닫고, 그 Esc는 초점 요소에 가지 않는다(소비). 닫힌 뒤 Esc는 평소대로
// 초점 요소에 간다(전처리기를 뗐다).
TEST(UiFramework_MenuClosesOnEscapeWithFocusOutside) {
    menu_outside_press_tests_file::MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.app.SetFocus(0, bench.other, FocusCause::Pointer));
    REQUIRE(bench.plain->Open());
    REQUIRE(bench.Draw());
    REQUIRE(bench.app.GetFocus(0) == bench.other);
    auto routed = bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape));
    REQUIRE(routed);
    CHECK(routed.Value());
    CHECK(!bench.plain->IsOpen());
    CHECK(bench.app.GetFocus(0) == bench.other);
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Escape)));
    REQUIRE(bench.Draw());
    auto after = bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape));
    REQUIRE(after);
    CHECK(!after.Value());

    // 하위 메뉴까지 연 stack도 초점이 밖이면 Esc 하나로 닫힌다(바깥 쪽 anchor가 먼저 받는다).
    REQUIRE(bench.anchor->Open());
    REQUIRE(bench.Draw());
    REQUIRE(bench.inner->Open());
    REQUIRE(bench.Draw());
    REQUIRE(bench.app.SetFocus(0, bench.other, FocusCause::Pointer));
    auto stack = bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape));
    REQUIRE(stack);
    CHECK(stack.Value());
    REQUIRE(bench.Draw());
    CHECK(!bench.anchor->IsOpen());
    CHECK(!bench.inner->IsOpen());
    CHECK(!bench.app.HasOpenPopups());

    // 초점이 메뉴 stack 안(하위 메뉴 anchor)이면 전처리기는 비켜서고 평소 길이 닫는다.
    REQUIRE(bench.anchor->Open());
    REQUIRE(bench.Draw());
    REQUIRE(bench.inner->Open());
    REQUIRE(bench.Draw());
    REQUIRE(bench.app.SetFocus(0, bench.inner, FocusCause::Navigation));
    auto inside = bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape));
    REQUIRE(inside);
    CHECK(inside.Value());
    REQUIRE(bench.Draw());
    CHECK(!bench.inner->IsOpen());
}

} // namespace rocks::ui
