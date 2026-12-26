#include <Core/Memory/SystemAllocator.h>
#include <Core/ScopeExit.h>
#include <Core/Text/NamePool.h>
#include <Input/InputState.h>
#include <InputActions/PlayerActionInput.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiScreens/ScreenStackWidget.generated.h>
#include <UiScreens/ScreenSwitcherWidget.generated.h>
#include <UiScreens/ScreenTabListWidget.generated.h>
#include <UiScreens/HardwareVisibilityWidget.generated.h>
#include <UiScreens/Screen.generated.h>
#include <UiScreens/PlayerActionInputKeys.h>
#include <UiScreens/ScreenActionMetadata.generated.h>
#include <UiScreens/ScreenActionMetadata.h>
#include <UiScreens/ScreenInputConfig.generated.h>
#include <UiScreens/ScreenInputRouter.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/WidgetSwitcherWidget.generated.h>

namespace rocks::ui {

namespace {

constexpr Guid CommonScreenContextId{0x55473243, 1};
constexpr TextLiteral CommonScreenInventoryText = Loc("Test.UiScreens.Inventory", "Inventory");

// action을 keyNames(UE 키 이름)에 묶은 컨텍스트 bundle이다.
bool CommonScreenBundle(Allocator& allocator, Guid action, Span<const char* const> keyNames,
                        input::InputContextBundle& bundle) noexcept {
    bundle.id = CommonScreenContextId;
    input::InputActionData data(allocator);
    data.id = action;
    if (!bundle.actions.TryPushBack(Move(data))) {
        return false;
    }

    for (const char* name : keyNames) {
        input::InputBinding binding(allocator);
        binding.action = action;
        if (!binding.key.TryAssign(name) || !bundle.data.bindings.TryPushBack(Move(binding))) {
            return false;
        }
    }

    return true;
}

// 컨텍스트를 넣고 바로 다시 만든다(바인딩이 생긴다).
bool CommonScreenBindAction(Allocator& allocator, input::PlayerActionInput& actions, Guid action,
                            Span<const char* const> keyNames) noexcept {
    input::InputContextBundle bundle(allocator);
    if (!CommonScreenBundle(allocator, action, keyNames, bundle) ||
        !actions.AddContext(Move(bundle), 0)) {
        return false;
    }

    return static_cast<bool>(actions.ApplyPendingChanges(input::InputState{}, 0, nullptr));
}

} // namespace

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
    // 동작 키는 InputActions 바인딩이다(51.6절 "UG2c 세부").
    input::PlayerActionInput actions(allocator);
    const char* const keyNames[] = {"A", "Gamepad_FaceButton_Top"};
    REQUIRE(
        CommonScreenBindAction(allocator, actions, action, Span<const char* const>(keyNames, 2)));
    PlayerActionInputKeys keys(actions);
    router.SetActionKeys(&keys);
    REQUIRE(router.AddMapping({domain, action, 0}));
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
    // 앱이 살아 있을 때 놓아야 해체 통지가 전달된다.
    hintView.Value().Reset();
    entry.Value().Reset();
    app.Shutdown();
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
    // 앱이 살아 있을 때 놓아야 해체 통지가 전달된다.
    view.Value().Reset();
    app.Shutdown();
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

// 패드 이름(51.7절 UG3a 3항 — UE SetGamepadInputType): 정하면 같은 이름이어도 지금 장치로 알린다.
TEST(UiScreens_DeviceStateGamepadNameNotifiesEvenWhenUnchanged) {
    SystemAllocator allocator;
    ScreenDeviceState state(allocator, ScreenInputDevice::Gamepad);
    uint32 changes = 0;
    ScreenInputDevice last = ScreenInputDevice::KeyboardMouse;
    REQUIRE(state.OnChanged().TryAddLambda([&](ScreenInputDevice device) noexcept {
        ++changes;
        last = device;
    }));
    CHECK(state.GamepadName().IsEmpty());
    REQUIRE(state.SetGamepadName("XSX"));
    CHECK(changes == 1 && last == ScreenInputDevice::Gamepad && state.GamepadName() == "XSX");
    REQUIRE(state.SetGamepadName("XSX"));
    CHECK(changes == 2 && state.GamepadName() == "XSX");
}

// 지원 장치(51.7절 UG3a 3항 — UE SupportsInputType): 지원 밖 장치로는 바뀌지 않고, 지금 장치가
// 지원 밖이 되면 fallback으로 옮겨 알리며, fallback이 지원 밖이거나 마스크가 범위 밖이면 거부한다.
// release가 아닌 빌드는 Touch를 늘 지원한다.
TEST(UiScreens_DeviceStateSupportedDevicesGateSwitches) {
    SystemAllocator allocator;
    ScreenDeviceState state(allocator, ScreenInputDevice::KeyboardMouse);
    uint32 changes = 0;
    REQUIRE(state.OnChanged().TryAddLambda([&](ScreenInputDevice) noexcept { ++changes; }));
    CHECK(state.SupportedDevices() == AllScreenInputDevices);

    const uint8 gamepadOnly = ScreenInputDeviceBit(ScreenInputDevice::Gamepad);
    CHECK(state.SetSupportedDevices(gamepadOnly, ScreenInputDevice::KeyboardMouse).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(state.SetSupportedDevices(0x80, ScreenInputDevice::Gamepad).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(state.Device() == ScreenInputDevice::KeyboardMouse && changes == 0);

    REQUIRE(state.SetSupportedDevices(gamepadOnly, ScreenInputDevice::Gamepad));
    CHECK(state.Device() == ScreenInputDevice::Gamepad && changes == 1);
    state.SetDevice(ScreenInputDevice::KeyboardMouse);
    CHECK(state.Device() == ScreenInputDevice::Gamepad && changes == 1);
    CHECK(!state.Supports(ScreenInputDevice::KeyboardMouse));

#if ROCKS_BUILD_RELEASE
    CHECK(!state.Supports(ScreenInputDevice::Touch));
#else
    CHECK(state.Supports(ScreenInputDevice::Touch));
    state.SetDevice(ScreenInputDevice::Touch);
    CHECK(state.Device() == ScreenInputDevice::Touch && changes == 2);
#endif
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
        // 패드 이름만 바뀐 알림은 라우터 장치 바뀜이 아니다(51.7절 UG3a 3항).
        REQUIRE(state.Value()->SetGamepadName("PS5"));
        CHECK(router.Device() == ScreenInputDevice::Gamepad && changes == 1);
        REQUIRE(router.Route(input::InputEvent::KeyDown(input::Key::A)));
        CHECK(state.Value()->Device() == ScreenInputDevice::KeyboardMouse &&
              router.Device() == ScreenInputDevice::KeyboardMouse && changes == 2);
    }

    app.SetRoot({});
}

} // namespace rocks::ui

namespace rocks::ui {

// UG2c1: 화면 동작은 리바인딩한 키를 따르고, 키 원천이 없거나 키가 없는 동작은 맞지 않는다.
TEST(UiScreens_ScreenActionFollowsRebindingAndKeylessActionsMatchNothing) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    ObjectRegistry objects(allocator, types, {0x534352, 16});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto stackRoot =
        objects.NewObject<ScreenStackWidget>(access, GeneratedType<ScreenStackWidget>::Id());
    REQUIRE(stackRoot);
    auto stackRef = objects.ResolveForWrite<ScreenStackWidget>(access, stackRoot.Value().Handle());
    REQUIRE(stackRef);
    auto* stack = stackRef.Value().Get().Value();
    Application app(allocator);
    REQUIRE(stack->BindPlayer(0));
    auto entry = stack->TakeElement(objects);
    REQUIRE(entry);
    app.SetRoot(entry.Value());
    ScreenInputRouter router(allocator, app, *stack->NativeContainer());
    auto pushed = stack->PushScreen(ClassRef<Screen>::Of<Screen>());
    REQUIRE(pushed);
    auto page = objects.ResolveForWrite<Screen>(access, pushed.Value());
    REQUIRE(page);
    // GameAndMenu라 맞지 않은 누름은 막지 않는다(결과로 맞춤을 본다).
    ScreenInputConfig config;
    config.mode = ScreenInputMode::GameAndMenu;
    page.Value().Get().Value()->SetInputConfig(config);
    constexpr Guid confirm{5, 6};
    constexpr Guid keyless{7, 8};
    uint32 confirms = 0;
    uint32 keylessCalls = 0;
    REQUIRE(page.Value().Get().Value()->BindAction(
        confirm, Delegate<bool()>::CreateLambda([&confirms]() noexcept {
            ++confirms;
            return true;
        })));
    REQUIRE(page.Value().Get().Value()->BindAction(
        keyless, Delegate<bool()>::CreateLambda([&keylessCalls]() noexcept {
            ++keylessCalls;
            return true;
        })));
    REQUIRE(router.AddMapping({Guid{}, keyless, 1}));
    REQUIRE(router.AddMapping({Guid{}, confirm, 0}));
    CHECK(router.AddMapping({Guid{}, confirm, 2}).Error() == ErrorCode::AlreadyExists);
    CHECK(router.AddMapping({Guid{}, Guid{}, 0}).Error() == ErrorCode::InvalidArgument);

    // 키 원천이 없으면 맞추지 않는다.
    auto unmatched = router.Route(input::InputEvent::KeyDown(input::Key::E));
    REQUIRE(unmatched);
    CHECK(!unmatched.Value() && confirms == 0);

    input::PlayerActionInput actions(allocator);
    const char* const original[] = {"E"};
    REQUIRE(
        CommonScreenBindAction(allocator, actions, confirm, Span<const char* const>(original, 1)));
    PlayerActionInputKeys keys(actions);
    router.SetActionKeys(&keys);
    auto matched = router.Route(input::InputEvent::KeyDown(input::Key::E));
    REQUIRE(matched);
    CHECK(matched.Value() && confirms == 1 && keylessCalls == 0);
    // 반복은 새 누름이 아니다.
    input::InputEvent repeat = input::InputEvent::KeyDown(input::Key::E);
    repeat.repeat = true;
    REQUIRE(router.Route(repeat));
    CHECK(confirms == 1);

    // 리바인딩: 같은 컨텍스트 데이터를 R·마우스 오른쪽으로 바꾸면 다음 다시 만들기부터 따른다.
    input::InputContextBundle rebound(allocator);
    const char* const rebind[] = {"R", "RightMouseButton"};
    REQUIRE(CommonScreenBundle(allocator, confirm, Span<const char* const>(rebind, 2), rebound));
    REQUIRE(actions.UpdateContext(Move(rebound)));
    REQUIRE(actions.ApplyPendingChanges(input::InputState{}, 0, nullptr));
    REQUIRE(router.Route(input::InputEvent::KeyDown(input::Key::E)));
    CHECK(confirms == 1);
    REQUIRE(router.Route(input::InputEvent::KeyDown(input::Key::R)));
    CHECK(confirms == 2);
    input::InputEvent rightDown;
    rightDown.type = input::InputEventType::MouseDown;
    rightDown.mouseButton = input::MouseButton::Right;
    auto mouse = router.Route(rightDown);
    REQUIRE(mouse);
    CHECK(mouse.Value() && confirms == 3 && keylessCalls == 0);

    REQUIRE(router.RemoveMapping(Guid{}, confirm));
    CHECK(router.RemoveMapping(Guid{}, confirm).Error() == ErrorCode::NotFound);
    REQUIRE(router.Route(input::InputEvent::KeyDown(input::Key::R)));
    CHECK(confirms == 3);
    router.SetActionKeys(nullptr);
    REQUIRE(stack->ClearScreens());
    // 앱이 살아 있을 때 놓아야 해체 통지가 전달된다.
    entry.Value().Reset();
    app.Shutdown();
}

// 액션 표시 자료(51.7절 UG3b 2·3항): 평가기 표의 액션 설명, PlayerMappingSettings::metadata의
// ScreenActionMetadata, 지금 키(같은 키는 한 번)를 준다. metadata가 없으면 기본값(우선순위 0·
// generic)이고, 표에 없는 액션은 거짓이다.
TEST(UiScreens_ActionKeysInfoReadsDescriptionMetadataAndKeys) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    constexpr Guid inventory{0x55473362, 11};
    constexpr Guid plain{0x55473362, 12};
    input::InputContextBundle bundle(allocator);
    const char* const inventoryKeys[] = {"I", "Gamepad_Special_Right", "I"};
    REQUIRE(CommonScreenBundle(allocator, inventory, Span<const char* const>(inventoryKeys, 3),
                               bundle));
    input::InputActionSettings& settings = bundle.actions[0].settings;
    settings.description = CommonScreenInventoryText;
    input::PlayerMappingSettings& mapping = settings.mappingSettings.Emplace(allocator);
    REQUIRE(mapping.name.TryAssign("Inventory"));
    REQUIRE(mapping.metadata.Emplace<ScreenActionMetadata>(types, allocator));
    ScreenActionMetadata* metadata = mapping.metadata.Get<ScreenActionMetadata>();
    REQUIRE(metadata != nullptr);
    metadata->navBarPriority = 7;
    metadata->isGenericInputAction = false;

    input::InputActionData other(allocator);
    other.id = plain;
    REQUIRE(bundle.actions.TryPushBack(Move(other)));
    input::InputBinding otherBinding(allocator);
    otherBinding.action = plain;
    REQUIRE(otherBinding.key.TryAssign("Escape"));
    REQUIRE(bundle.data.bindings.TryPushBack(Move(otherBinding)));

    input::PlayerActionInput actions(allocator);
    REQUIRE(actions.AddContext(Move(bundle), 0));
    REQUIRE(actions.ApplyPendingChanges(input::InputState{}, 0, nullptr));
    PlayerActionInputKeys keys(actions);

    ScreenActionInfo info(allocator);
    auto known = keys.InfoFor(inventory, info);
    REQUIRE(known);
    CHECK(known.Value());
    REQUIRE(info.keys.Size() == 2);
    CHECK(info.keys[0] == input::InputKey::FromKey(input::Key::I));
    CHECK(info.description.SourcePattern() == CommonScreenInventoryText.Source());
    CHECK(info.navBarPriority == 7 && !info.isGeneric);

    known = keys.InfoFor(plain, info);
    REQUIRE(known);
    CHECK(known.Value());
    REQUIRE(info.keys.Size() == 1);
    CHECK(info.keys[0] == input::InputKey::FromKey(input::Key::Escape));
    CHECK(info.description.IsEmpty() && info.navBarPriority == 0 && info.isGeneric);

    known = keys.InfoFor(Guid{0x55473362, 13}, info);
    REQUIRE(known);
    CHECK(!known.Value());
    CHECK(info.keys.Size() == 1);
}

// metadata 칸이 비었거나 다른 struct면 기본값이다(3abe2574c 리뷰 시험 C). 주입 전용 액션(바인딩
// 없이 InjectValue로 표에 든 것)도 표시 자료가 있다(리뷰 시험 B — UG3b 3항 "모든 action").
TEST(UiScreens_ActionInfoDefaultsAndInjectedActions) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    constexpr Guid empty{0x55473362, 31};
    constexpr Guid foreign{0x55473362, 32};
    constexpr Guid injected{0x55473362, 33};
    input::InputContextBundle bundle(allocator);
    const char* const emptyKeys[] = {"E"};
    REQUIRE(CommonScreenBundle(allocator, empty, Span<const char* const>(emptyKeys, 1), bundle));
    input::PlayerMappingSettings& emptyMapping =
        bundle.actions[0].settings.mappingSettings.Emplace(allocator);
    REQUIRE(emptyMapping.name.TryAssign("Empty"));

    input::InputActionData other(allocator);
    other.id = foreign;
    input::PlayerMappingSettings& foreignMapping =
        other.settings.mappingSettings.Emplace(allocator);
    REQUIRE(foreignMapping.name.TryAssign("Foreign"));
    REQUIRE(foreignMapping.metadata.Emplace<ScreenInputConfig>(types, allocator));
    REQUIRE(bundle.actions.TryPushBack(Move(other)));
    input::InputBinding foreignBinding(allocator);
    foreignBinding.action = foreign;
    REQUIRE(foreignBinding.key.TryAssign("F"));
    REQUIRE(bundle.data.bindings.TryPushBack(Move(foreignBinding)));

    input::PlayerActionInput actions(allocator);
    REQUIRE(actions.AddContext(Move(bundle), 0));
    REQUIRE(actions.ApplyPendingChanges(input::InputState{}, 0, nullptr));
    PlayerActionInputKeys keys(actions);
    ScreenActionInfo info(allocator);
    const Guid defaulted[] = {empty, foreign};
    for (const Guid& action : defaulted) {
        auto known = keys.InfoFor(action, info);
        REQUIRE(known);
        CHECK(known.Value() && info.navBarPriority == 0 && info.isGeneric);
    }

    CHECK(!keys.InfoFor(injected, info).Value());
    input::InputActionData injectOnly(allocator);
    injectOnly.id = injected;
    injectOnly.settings.description = CommonScreenInventoryText;
    REQUIRE(actions.InjectValue(injectOnly, input::InputValue::FromBool(true)));
    auto known = keys.InfoFor(injected, info);
    REQUIRE(known);
    CHECK(known.Value() && info.keys.IsEmpty());
    CHECK(info.description.SourcePattern() == CommonScreenInventoryText.Source());
}

namespace {

// 주입을 받거나 거절하는 입력 호스트다(설정 적용은 하지 않는다).
class CommonScreenInjectHost final : public ScreenInputHost {
public:
    void SetIgnoreMoveInput(bool) noexcept override {
    }

    void SetIgnoreLookInput(bool) noexcept override {
    }

    void ApplyViewportInput(const ScreenInputConfig&, bool) noexcept override {
    }

    void FlushPressedKeys() noexcept override {
    }

    bool InjectScreenAction(Guid action) noexcept override {
        ++offers;
        last = action;
        return accept;
    }

    bool accept = true;
    uint32 offers = 0;
    Guid last{};
};

} // namespace

// generic 아닌 동작(51.7절 UG3b 7항, "UG3b3 구현 세부"): 활성 화면에 바인딩이 있으면 호스트에
// 주입하고 콜백을 부르지 않는다. 호스트가 없거나 거절하면 콜백이다(Warning은 라우터마다 한 번).
// 화면에 바인딩이 없거나 domain이 다르면 주입하지 않는다. IsGenericAction은 표에 없는 action에
// 참이다.
TEST(UiScreens_NonGenericActionGoesToInputHost) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    ObjectRegistry objects(allocator, types, {0x534352, 17});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto stackRoot =
        objects.NewObject<ScreenStackWidget>(access, GeneratedType<ScreenStackWidget>::Id());
    REQUIRE(stackRoot);
    auto stackRef = objects.ResolveForWrite<ScreenStackWidget>(access, stackRoot.Value().Handle());
    REQUIRE(stackRef);
    auto* stack = stackRef.Value().Get().Value();
    Application app(allocator);
    REQUIRE(stack->BindPlayer(0));
    auto entry = stack->TakeElement(objects);
    REQUIRE(entry);
    app.SetRoot(entry.Value());
    ScreenInputRouter router(allocator, app, *stack->NativeContainer());
    auto pushed = stack->PushScreen(ClassRef<Screen>::Of<Screen>());
    REQUIRE(pushed);
    auto page = objects.ResolveForWrite<Screen>(access, pushed.Value());
    REQUIRE(page);
    Screen& screen = *page.Value().Get().Value();
    ScreenInputConfig config;
    config.mode = ScreenInputMode::GameAndMenu;
    screen.SetInputConfig(config);

    constexpr Guid leave{0x55473363, 1};
    constexpr Guid otherDomain{0x55473363, 2};
    input::InputContextBundle bundle(allocator);
    const char* const leaveKeys[] = {"E"};
    REQUIRE(CommonScreenBundle(allocator, leave, Span<const char* const>(leaveKeys, 1), bundle));
    input::PlayerMappingSettings& mapping =
        bundle.actions[0].settings.mappingSettings.Emplace(allocator);
    REQUIRE(mapping.name.TryAssign("Leave"));
    REQUIRE(mapping.metadata.Emplace<ScreenActionMetadata>(types, allocator));
    mapping.metadata.Get<ScreenActionMetadata>()->isGenericInputAction = false;
    input::PlayerActionInput actions(allocator);
    REQUIRE(actions.AddContext(Move(bundle), 0));
    REQUIRE(actions.ApplyPendingChanges(input::InputState{}, 0, nullptr));
    PlayerActionInputKeys keys(actions);
    CHECK(!keys.IsGenericAction(leave));
    CHECK(keys.IsGenericAction(Guid{0x55473363, 9}));
    router.SetActionKeys(&keys);

    uint32 calls = 0;
    REQUIRE(screen.BindAction(leave, Delegate<bool()>::CreateLambda([&calls]() noexcept {
                                  ++calls;
                                  return true;
                              })));
    REQUIRE(router.AddMapping({Guid{}, leave, 0}));
    CHECK(stack->NativeContainer()->HasBoundAction(Guid{}, leave));
    CHECK(!stack->NativeContainer()->HasBoundAction(otherDomain, leave));

    // 호스트가 없으면 콜백으로 처리한다.
    REQUIRE(router.Route(input::InputEvent::KeyDown(input::Key::E)).Value());
    CHECK(calls == 1);

    CommonScreenInjectHost host;
    router.SetInputHost(&host);
    auto routed = router.Route(input::InputEvent::KeyDown(input::Key::E));
    REQUIRE(routed);
    CHECK(routed.Value() && calls == 1 && host.offers == 1 && host.last == leave);

    host.accept = false;
    REQUIRE(router.Route(input::InputEvent::KeyDown(input::Key::E)).Value());
    CHECK(calls == 2 && host.offers == 2);

    // 화면에 바인딩이 없으면 주입하지 않는다(HandleAction으로 간다).
    host.accept = true;
    CHECK(screen.UnbindAction(leave));
    REQUIRE(router.Route(input::InputEvent::KeyDown(input::Key::E)));
    CHECK(host.offers == 2 && calls == 2);
    // domain이 다른 mapping도 주입하지 않는다.
    REQUIRE(screen.BindAction(leave, Delegate<bool()>::CreateLambda([&calls]() noexcept {
                                  ++calls;
                                  return true;
                              })));
    REQUIRE(router.RemoveMapping(Guid{}, leave));
    REQUIRE(router.AddMapping({otherDomain, leave, 0}));
    REQUIRE(router.Route(input::InputEvent::KeyDown(input::Key::E)));
    CHECK(host.offers == 2 && calls == 2);

    router.SetInputHost(nullptr);
    router.SetActionKeys(nullptr);
    REQUIRE(stack->ClearScreens());
    // 앱이 살아 있을 때 놓아야 해체 통지가 전달된다.
    entry.Value().Reset();
    app.Shutdown();
}

} // namespace rocks::ui
