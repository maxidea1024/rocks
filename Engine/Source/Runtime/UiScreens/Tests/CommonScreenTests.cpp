#include <Core/Memory/SystemAllocator.h>
#include <Core/ScopeExit.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/Test.h>
#include <UiScreens/ScreenStackWidget.generated.h>
#include <UiScreens/ScreenSwitcherWidget.generated.h>
#include <UiScreens/ScreenTabListWidget.generated.h>
#include <UiScreens/HardwareVisibilityWidget.generated.h>
#include <UiScreens/Screen.generated.h>
#include <UiScreens/ScreenInputRouter.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/WidgetSwitcherWidget.generated.h>

namespace rocks::ui {

TEST(UiScreens_ReflectedStackRoutesOnlyActiveActionsAndUpdatesDeviceVisibility) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    ObjectRegistry objects(allocator, types, {0x534352, 14});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto stackRoot =
        objects.NewObject<ScreenStackWidget>(access, GeneratedType<ScreenStackWidget>::Id());
    auto hintRoot = objects.NewObject<HardwareVisibilityWidget>(
        access, GeneratedType<HardwareVisibilityWidget>::Id());
    REQUIRE(stackRoot && hintRoot);
    auto stackRef = objects.ResolveForWrite<ScreenStackWidget>(access, stackRoot.Value().Handle());
    auto hintRef =
        objects.ResolveForWrite<HardwareVisibilityWidget>(access, hintRoot.Value().Handle());
    REQUIRE(stackRef && hintRef);
    auto* stack = stackRef.Value().Get().Value();
    auto* hint = hintRef.Value().Get().Value();
    Application app(allocator);
    REQUIRE(stack->BindPlayer(3));
    auto entry = stack->TakeElement(objects);
    REQUIRE(entry);
    app.SetRoot(entry.Value());
    auto activeContainer = stack->NativeContainer();
    ScreenInputRouter router(allocator, app, *activeContainer);
    auto state = router.ObserveDevice();
    REQUIRE(state);
    REQUIRE(hint->SetDeviceMask(2));
    REQUIRE(hint->SetDeviceState(state.Value()));
    auto hintView = hint->TakeElement(objects);
    REQUIRE(hintView);
    CHECK(hintView.Value()->GetVisibility() == Visibility::Collapsed);
    const auto type = ClassRef<Screen>::Of<Screen>();
    auto first = stack->PushScreen(type);
    REQUIRE(first);
    auto page = objects.ResolveForWrite<Screen>(access, first.Value());
    REQUIRE(page);
    constexpr Guid domain{1, 2};
    constexpr Guid action{3, 4};
    page.Value().Get().Value()->SetActionDomain(domain);
    uint32 calls = 0;
    REQUIRE(page.Value().Get().Value()->BindAction(
        action, Delegate<bool()>::CreateLambda([&calls]() noexcept {
            ++calls;
            return true;
        })));
    REQUIRE(router.AddMapping({domain, action, input::Key::A, input::GamepadButton::North}));
    REQUIRE(router.Route(input::InputEvent::KeyDown(input::Key::A)));
    CHECK(calls == 1);
    auto second = stack->PushScreen(type);
    REQUIRE(second && stack->ScreenCount() == 2);
    REQUIRE(router.Route(input::InputEvent::KeyDown(input::Key::A)));
    CHECK(calls == 1);
    REQUIRE(stack->RemoveScreen(second.Value()));
    input::GamepadSnapshot pad{};
    pad.connected = true;
    pad.buttons = 1u << static_cast<uint32>(input::GamepadButton::North);
    REQUIRE(router.Route(input::InputEvent::Gamepad(0, pad)));
    CHECK(calls == 2 && hintView.Value()->GetVisibility() == Visibility::SelfHitTestInvisible);
    REQUIRE(router.Route(input::InputEvent::KeyDown(input::Key::A)));
    CHECK(hintView.Value()->GetVisibility() == Visibility::Collapsed);
    REQUIRE(stack->ClearScreens());
    CHECK(stack->ActiveScreen().IsNull());
    app.SetRoot({});
}

TEST(UiScreens_NamedTabChangesSwitcherPageAndSkipsDisabledTab) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    RegistryOptions options;
    options.names = &names;
    ObjectRegistry objects(allocator, types, {0x534352, 15}, options);
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto treeRoot = objects.NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id());
    REQUIRE(treeRoot);
    auto borrowed = objects.ResolveForWrite<WidgetTree>(access, treeRoot.Value().Handle());
    REQUIRE(borrowed);
    auto* tree = borrowed.Value().Get().Value();
    auto tabs = tree->ConstructWidget(objects, GeneratedType<ScreenTabListWidget>::Id(), "Tabs");
    auto switcher =
        tree->ConstructWidget(objects, GeneratedType<WidgetSwitcherWidget>::Id(), "Switcher");
    auto first = tree->ConstructWidget(objects, GeneratedType<ButtonWidget>::Id(), "FirstPage");
    auto second = tree->ConstructWidget(objects, GeneratedType<ButtonWidget>::Id(), "SecondPage");
    REQUIRE(tabs && switcher && first && second);
    auto tabBorrow = objects.ResolveForWrite<ScreenTabListWidget>(access, tabs.Value().Handle());
    auto pageBorrow =
        objects.ResolveForWrite<WidgetSwitcherWidget>(access, switcher.Value().Handle());
    REQUIRE(tabBorrow && pageBorrow);
    auto* bar = tabBorrow.Value().Get().Value();
    auto* pages = pageBorrow.Value().Get().Value();
    auto a = names.TryIntern("Options");
    auto b = names.TryIntern("Controls");
    REQUIRE(a && b);
    REQUIRE(bar->SetLinkedSwitcher(objects, switcher.Value().Handle()));
    REQUIRE(bar->RegisterTab(objects, a.Value(), first.Value().Handle()));
    REQUIRE(bar->RegisterTab(objects, b.Value(), second.Value().Handle()));
    REQUIRE(bar->SetButtonFactory(
        objects, ScreenTabListWidget::ButtonFactory::CreateLambda([&allocator](Name) noexcept {
            auto button = SharedPtr<Button>::TryMake(allocator, allocator);
            if (button) {
                button.Value()->SetDesiredSize({30, 20});
            }

            return button;
        })));
    auto view = bar->TakeElement(objects);
    REQUIRE(view);
    Application app(allocator);
    app.SetRoot(view.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({70, 20}, {}), 1));
    REQUIRE(app.RoutePointer({PointerEventType::Down, {45, 10}, 0}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, {45, 10}, 0}));
    CHECK(pages->ActiveIndex() == 1 && bar->SelectedTab(objects) == b.Value());
    uint32 selectedEvents = 0;
    REQUIRE(
        bar->OnTabSelected().TryAddLambda([&selectedEvents](Name) noexcept { ++selectedEvents; }));
    REQUIRE(pages->SetActiveIndex(0));
    REQUIRE(pages->SetActiveIndex(1));
    CHECK(selectedEvents == 2 && bar->SelectedTab(objects) == b.Value());
    REQUIRE(bar->SetTabEnabled(a.Value(), false));
    REQUIRE(bar->StepTab(objects, true));
    CHECK(pages->ActiveIndex() == 1);
    REQUIRE(bar->SetTabEnabled(a.Value(), true));
    REQUIRE(bar->StepTab(objects, true));
    CHECK(pages->ActiveIndex() == 0);
    REQUIRE(bar->RemoveTab(objects, b.Value()));
    CHECK(pages->ChildCount() == 1 && bar->Tabs().Size() == 1);
    app.SetRoot({});
}

TEST(UiScreens_SwitcherRestoresExistingScreensByIndex) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    ObjectRegistry objects(allocator, types, {0x534352, 16});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto model =
        objects.NewObject<ScreenSwitcherWidget>(access, GeneratedType<ScreenSwitcherWidget>::Id());
    REQUIRE(model);
    auto pageModel = objects.ResolveForWrite<ScreenSwitcherWidget>(access, model.Value().Handle());
    REQUIRE(pageModel);
    auto* pages = pageModel.Value().Get().Value();
    Application app(allocator);
    REQUIRE(pages->BindPlayer(2));
    auto view = pages->TakeElement(objects);
    REQUIRE(view);
    app.SetRoot(view.Value());
    const auto type = ClassRef<Screen>::Of<Screen>();
    auto first = pages->PushScreen(type);
    auto second = pages->PushScreen(type);
    REQUIRE(first && second);
    CHECK(pages->ActiveScreen() == first.Value());
    REQUIRE(pages->SetActivePage(1));
    CHECK(pages->ActiveScreen() == second.Value() && pages->ScreenCount() == 2);
    REQUIRE(pages->RemoveScreen(first.Value()));
    CHECK(pages->ActiveScreen() == second.Value() && pages->ScreenCount() == 1);
    REQUIRE(pages->ClearScreens());
    app.SetRoot({});
}

// 장치 직접 지정(UE SetCurrentInputType — 39.7절): 다른 장치면 알리고, 같은 장치면 알리지 않는다.
TEST(UiScreens_DeviceStateSetDeviceNotifiesOnlyChanges) {
    SystemAllocator allocator;
    ScreenDeviceState state(allocator, ScreenInputDevice::KeyboardMouse);
    uint32 changes = 0;
    ScreenInputDevice last = ScreenInputDevice::KeyboardMouse;
    REQUIRE(state.OnChanged().TryAddLambda([&](ScreenInputDevice device) noexcept {
        ++changes;
        last = device;
    }));
    state.SetDevice(ScreenInputDevice::KeyboardMouse);
    CHECK(changes == 0);
    state.SetDevice(ScreenInputDevice::Gamepad);
    CHECK(changes == 1 && last == ScreenInputDevice::Gamepad &&
          state.Device() == ScreenInputDevice::Gamepad);
    state.SetDevice(ScreenInputDevice::Gamepad);
    CHECK(changes == 1);
}

// 바깥에서 정한 장치를 라우터가 따른다(39.7절): 상태를 Gamepad로 정하면 라우터 장치·알림도
// Gamepad이고, 그 뒤 키보드 입력은 상태를 KeyboardMouse로 되돌린다.
TEST(UiScreens_RouterFollowsExternalDeviceState) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    ObjectRegistry objects(allocator, types, {0x534352, 31});
    ObjectAccessScope scope(objects.OwnerAccess());
    Application app(allocator);
    ROCKS_ON_SCOPE_EXIT {
        app.Shutdown();
    };
    auto stack = SharedPtr<ScreenStack>::TryMake(allocator, objects, 0u);
    REQUIRE(stack);
    app.SetRoot(stack.Value());
    {
        ScreenInputRouter router(allocator, app, *stack.Value());
        uint32 changes = 0;
        router.SetOnDeviceChanged(Delegate<void(ScreenInputDevice)>::CreateLambda(
            [&changes](ScreenInputDevice) noexcept { ++changes; }));
        auto state = router.ObserveDevice();
        REQUIRE(state);
        state.Value()->SetDevice(ScreenInputDevice::Gamepad);
        CHECK(router.Device() == ScreenInputDevice::Gamepad && changes == 1);
        REQUIRE(router.Route(input::InputEvent::KeyDown(input::Key::A)));
        CHECK(state.Value()->Device() == ScreenInputDevice::KeyboardMouse &&
              router.Device() == ScreenInputDevice::KeyboardMouse && changes == 2);
    }

    app.SetRoot({});
}

} // namespace rocks::ui
