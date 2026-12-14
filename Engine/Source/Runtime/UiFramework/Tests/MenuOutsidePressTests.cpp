#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Popups/MenuAnchor.h>

// 메뉴 바깥 누름이다(Docs/Design/UiToolkit 20.15절 — UE 메뉴 stack은 누름을 아래 위젯에 보낸 뒤
// 초점이 메뉴 밖으로 가면 닫는다, 47장 UP2c). 메뉴 층은 hit되지 않아 메뉴 밖은 아래 요소가 hover·
// 누름을 받는다.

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

constexpr Vec2 MenuArea{200, 120};
constexpr Vec2 MenuSize{40, 40};
constexpr Vec2 AnchorPoint{10, 10};
constexpr Vec2 OtherPoint{110, 10};
constexpr Vec2 OpenerPoint{110, 50};
constexpr Vec2 MenuPoint{20, 40};

// 왼쪽 위 anchor(40×20, 메뉴는 그 아래 40×40), 오른쪽 위 버튼, 그 아래 문맥 메뉴를 여는 요소.
struct MenuBench {
    SystemAllocator allocator;
    Application app{allocator};
    SharedPtr<Overlay> root;
    SharedPtr<MenuAnchor> anchor;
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

    bool Build() noexcept {
        auto madeRoot = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
        auto madeAnchor = SharedPtr<MenuAnchor>::TryMake(allocator, allocator);
        auto madeOther = SharedPtr<Button>::TryMake(allocator, allocator);
        auto madeOpener = SharedPtr<MenuOpener>::TryMake(allocator, allocator);
        auto madeContext = MenuAnchor::MakeContextAnchor(allocator);
        if (!madeRoot || !canvas || !madeAnchor || !madeOther || !madeOpener || !madeContext) {
            return false;
        }

        root = madeRoot.Value();
        anchor = madeAnchor.Value();
        other = madeOther.Value();
        opener = madeOpener.Value();
        context = madeContext.Value();
        anchor->SetMenuFactory(MenuAnchor::MenuFactory::CreateLambda(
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

// anchor는 마우스를 누를 때 열고, 열린 동안 누르면 닫고 다시 열지 않는다(UE SComboButton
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

} // namespace rocks::ui
