#include <Core/ScopeExit.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiScreens/ScreenDeviceKeys.h>
#include <UiScreens/ScreenInputRouter.h>
#include <UiScreens/Screen.generated.h>
#include <UiWidget/Core/WidgetAsset.h>
#include <UiWidget/Core/WidgetAsset.generated.h>

#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Controls/SliderWidget.generated.h>
#include <UiWidget/Core/NamedSlotWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Layout/BorderWidget.generated.h>
#include <UiWidget/ViewModel/ViewModelAssetData.generated.h>

namespace rocks::ui {

namespace {

constexpr TextLiteral ScreenTestsSaveText = Loc("Test.UiScreens.QuickSave", "Quick Save");

} // namespace

TEST(UiScreens_StackQueuePoolAndBackArePlayerScoped) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    ObjectRegistry objects(allocator, types, {0x534352, 1});
    ObjectAccessScope scope(objects.OwnerAccess());
    Application app(allocator);
    // 뒤에 선언한 컨테이너가 부서지며 미룬 통지를 넣으므로, 앱보다 먼저 그 통지를 돌린다
    // (Docs/Design/UiToolkit 21.4절).
    ROCKS_ON_SCOPE_EXIT {
        app.Shutdown();
    };
    auto stack = SharedPtr<ScreenStack>::TryMake(allocator, objects, 7u);
    REQUIRE(stack);
    app.SetRoot(stack.Value());
    ScreenInputRouter router(allocator, app, *stack.Value());
    auto first = stack.Value()->AddScreen(ClassRef<Screen>::Of<Screen>());
    auto second = stack.Value()->AddScreen(ClassRef<Screen>::Of<Screen>());
    REQUIRE(first && second);
    CHECK(stack.Value()->ActiveScreen() == second.Value());
    REQUIRE(router.Route(input::InputEvent::KeyDown(input::Key::Escape)).Value());
    CHECK(stack.Value()->ActiveScreen() == first.Value());
    auto reused = stack.Value()->AddScreen(ClassRef<Screen>::Of<Screen>());
    REQUIRE(reused);
    CHECK(reused.Value() == second.Value());
    input::GamepadSnapshot pad{};
    pad.connected = true;
    pad.buttons = 1u << static_cast<uint32>(input::GamepadButton::East);
    REQUIRE(router.Route(input::InputEvent::Gamepad(0, pad)).Value());
    REQUIRE(router.Route(input::InputEvent::Gamepad(0, pad)).Value());
    CHECK(router.Device() == ScreenInputDevice::Gamepad);
    CHECK(stack.Value()->ActiveScreen() == first.Value());
    REQUIRE(stack.Value()->RemoveScreen(first.Value()));
    CHECK(!router.Route(input::InputEvent::KeyDown(input::Key::Escape)).Value());
    auto queue = SharedPtr<ScreenQueue>::TryMake(allocator, objects, 7u);
    REQUIRE(queue);
    app.SetRoot(queue.Value());
    auto a = queue.Value()->AddScreen(ClassRef<Screen>::Of<Screen>());
    auto b = queue.Value()->AddScreen(ClassRef<Screen>::Of<Screen>());
    REQUIRE(a && b);
    CHECK(queue.Value()->ActiveScreen() == a.Value());
    REQUIRE(queue.Value()->Back().Value());
    CHECK(queue.Value()->ActiveScreen() == b.Value());
    app.SetRoot({});
}

TEST(UiScreens_AssetBindsIndependentInstancesAndRestoresFocus) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    ObjectRegistry source(allocator, types, {0x534352, 2});
    ObjectRegistry game(allocator, types, {0x534352, 3});
    Guid targetId{};
    WidgetTemplate compiled(allocator);
    {
        const auto access = source.OwnerAccess();
        ObjectAccessScope scope(access);
        auto asset = source.NewObject<WidgetAsset>(access, GeneratedType<WidgetAsset>::Id());
        REQUIRE(asset);
        auto editor = source.ResolveForWrite<WidgetAsset>(access, asset.Value().Handle());
        REQUIRE(editor);
        auto* design = editor.Value().Get().Value();
        design->SetController(ClassRef<UserWidget>::Of<Screen>());
        REQUIRE(design->Initialize(source));
        auto tree = source.ResolveForWrite<WidgetTree>(access, design->Tree());
        REQUIRE(tree);
        auto* hierarchy = tree.Value().Get().Value();
        auto bar = hierarchy->ConstructWidget(source, GeneratedType<SliderWidget>::Id(), "Volume");
        REQUIRE(bar);
        REQUIRE(hierarchy->SetRoot(source, bar.Value().Handle()));
        auto value = source.ResolveForWrite<SliderWidget>(access, bar.Value().Handle());
        REQUIRE(value);
        REQUIRE(value.Value().Get().Value()->SetValue(0.5f));
        targetId = value.Value().Get().Value()->StableId();
        Guid focusField{};
        for (const auto& field : GeneratedType<Screen>::Schema().fields) {
            if (StringView(field.toolName.Data(), field.toolName.Size()) == "focusTarget") {
                focusField = field.id;
            }
        }

        REQUIRE(focusField != Guid{});
        REQUIRE(design->AddBinding({focusField, targetId, false}));
        auto built = design->Compile(source, allocator);
        REQUIRE(built);
        compiled = Move(built.Value());
    }

    {
        const auto access = game.OwnerAccess();
        ObjectAccessScope scope(access);
        auto first = compiled.Instantiate(game);
        auto second = compiled.Instantiate(game);
        REQUIRE(first && second);
        auto a = game.ResolveForWrite<Screen>(access, first.Value().Handle());
        auto b = game.ResolveForWrite<Screen>(access, second.Value().Handle());
        REQUIRE(a && b);
        auto* firstScreen = a.Value().Get().Value();
        auto* secondScreen = b.Value().Get().Value();
        CHECK(firstScreen->FocusTarget() != secondScreen->FocusTarget());
        auto slider = game.ResolveForWrite<SliderWidget>(access, firstScreen->FocusTarget());
        auto other = game.Resolve<SliderWidget>(access, secondScreen->FocusTarget());
        REQUIRE(slider && other);
        CHECK(slider.Value().Get().Value()->StableId() == targetId);
        REQUIRE(slider.Value().Get().Value()->SetValue(0.25f));
        CHECK(other.Value().Get().Value()->Value() == 0.5f);
        Application app(allocator);
        // 뒤에 선언한 컨테이너가 부서지며 미룬 통지를 넣으므로, 앱보다 먼저 그 통지를 돌린다
        // (Docs/Design/UiToolkit 21.4절).
        ROCKS_ON_SCOPE_EXIT {
            app.Shutdown();
        };
        auto stack = SharedPtr<ScreenStack>::TryMake(allocator, game, 3u);
        REQUIRE(stack);
        app.SetRoot(stack.Value());
        REQUIRE(stack.Value()->AddScreen(first.Value().Handle()));
        auto original = app.GetFocus(3);
        REQUIRE(original);
        CHECK(!app.GetFocus(0));
        REQUIRE(stack.Value()->AddScreen(second.Value().Handle()));
        CHECK(firstScreen->IsActive() == false && secondScreen->IsActive());
        REQUIRE(secondScreen->Dismiss());
        CHECK(app.GetFocus(3).Get() == original.Get());
        app.SetRoot({});
    }
}

// 바인딩 표시 값(Docs/Design/UiToolkit 51.7절 UG3b 1항): 두 인자 판은 기본값이고 표시 값 판·
// SetActionDisplay가 바꾼다. 바인딩·표시 값·domain·뒤로 표시 값을 API로 바꿀 때마다 revision이
// 오르고, 실패한 바꾸기는 올리지 않는다.
TEST(UiScreens_ScreenActionDisplayValuesRaiseBindingRevision) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    ObjectRegistry objects(allocator, types, {0x534352, 2});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto made = objects.NewObject<Screen>(access, GeneratedType<Screen>::Id());
    REQUIRE(made);
    auto resolved = objects.ResolveForWrite<Screen>(access, made.Value().Handle());
    REQUIRE(resolved);
    Screen& screen = *resolved.Value().Get().Value();
    constexpr Guid confirm{0x55473362, 1};
    constexpr Guid quickSave{0x55473362, 2};
    const auto handled = []() noexcept { return true; };
    CHECK(screen.BindingRevision() == 0);

    REQUIRE(screen.BindAction(confirm, Delegate<bool()>::CreateLambda(handled)));
    CHECK(screen.BindingRevision() == 1);
    const ScreenActionDisplay* display = screen.FindActionDisplay(confirm);
    REQUIRE(display != nullptr);
    CHECK(display->displayInActionBar && display->displayName.IsEmpty());
    CHECK(display->exemptDevices == ScreenActionDisplay::DefaultExemptDevices);

    ScreenActionDisplay hidden;
    hidden.displayInActionBar = false;
    hidden.exemptDevices = 0;
    REQUIRE(screen.BindAction(quickSave, Delegate<bool()>::CreateLambda(handled), hidden));
    CHECK(screen.BindingRevision() == 2);
    CHECK(screen.BindAction(quickSave, Delegate<bool()>::CreateLambda(handled), hidden).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(screen.BindingRevision() == 2);
    display = screen.FindActionDisplay(quickSave);
    REQUIRE(display != nullptr);
    CHECK(!display->displayInActionBar && display->exemptDevices == 0);

    ScreenActionDisplay named;
    named.displayName = ScreenTestsSaveText;
    CHECK(screen.SetActionDisplay(Guid{0x55473362, 9}, named).Error() == ErrorCode::NotFound);
    CHECK(screen.BindingRevision() == 2);
    REQUIRE(screen.SetActionDisplay(quickSave, named));
    CHECK(screen.BindingRevision() == 3);
    display = screen.FindActionDisplay(quickSave);
    REQUIRE(display != nullptr);
    CHECK(display->displayInActionBar &&
          display->displayName.SourcePattern() == ScreenTestsSaveText.Source());

    screen.SetActionDomain(Guid{0x55473362, 3});
    CHECK(screen.BindingRevision() == 4);
    CHECK(!screen.DisplayBackInActionBar() && screen.OverrideBackDisplayName().IsEmpty());
    screen.SetDisplayBackInActionBar(true);
    screen.SetOverrideBackDisplayName(ScreenTestsSaveText);
    CHECK(screen.BindingRevision() == 6);
    CHECK(screen.DisplayBackInActionBar());
    CHECK(screen.OverrideBackDisplayName().SourcePattern() == ScreenTestsSaveText.Source());

    CHECK(screen.UnbindAction(quickSave));
    CHECK(screen.BindingRevision() == 7);
    CHECK(screen.FindActionDisplay(quickSave) == nullptr);
    CHECK(!screen.UnbindAction(quickSave));
    CHECK(screen.BindingRevision() == 7);
}

// 뒤로 key는 Escape·패드 East에 더해 모바일 뒤로(UE Android_Back)다(51.7절 UG3b 5항). 반복은 새
// 누름이 아니다.
TEST(UiScreens_RouterBackKeysIncludeMobileBack) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    ObjectRegistry objects(allocator, types, {0x534352, 3});
    ObjectAccessScope scope(objects.OwnerAccess());
    Application app(allocator);
    ROCKS_ON_SCOPE_EXIT {
        app.Shutdown();
    };
    auto stack = SharedPtr<ScreenStack>::TryMake(allocator, objects, 7u);
    REQUIRE(stack);
    app.SetRoot(stack.Value());
    ScreenInputRouter router(allocator, app, *stack.Value());
    auto device = router.ObserveDevice();
    REQUIRE(device);
    auto first = stack.Value()->AddScreen(ClassRef<Screen>::Of<Screen>());
    auto second = stack.Value()->AddScreen(ClassRef<Screen>::Of<Screen>());
    REQUIRE(first && second);
    input::InputEvent repeat = input::InputEvent::KeyDown(input::Key::Back);
    repeat.repeat = true;
    REQUIRE(router.Route(repeat));
    CHECK(stack.Value()->ActiveScreen() == second.Value());
    // 모바일 뒤로는 기기 단추라 장치를 Touch로 본다(UE IsMobileGamepadKey — 3abe2574c 리뷰 M2).
    CHECK(device.Value()->Device() == ScreenInputDevice::Touch);
    REQUIRE(router.Route(input::InputEvent::KeyDown(input::Key::A)));
    CHECK(device.Value()->Device() == ScreenInputDevice::KeyboardMouse);
    REQUIRE(router.Route(input::InputEvent::KeyDown(input::Key::Back)).Value());
    CHECK(stack.Value()->ActiveScreen() == first.Value());
    CHECK(device.Value()->Device() == ScreenInputDevice::Touch);

    // Game 입력 모드 화면에서는 뒤로 key도 게임 몫이다(화면 뒤로 가기 없음 — 장치는 본다).
    auto third = stack.Value()->AddScreen(ClassRef<Screen>::Of<Screen>());
    REQUIRE(third);
    {
        auto gameScreen = objects.ResolveForWrite<Screen>(objects.OwnerAccess(), third.Value());
        REQUIRE(gameScreen);
        ScreenInputConfig game;
        game.mode = ScreenInputMode::Game;
        gameScreen.Value().Get().Value()->SetInputConfig(game);
    }

    REQUIRE(router.Route(input::InputEvent::KeyDown(input::Key::A)));
    auto gameBack = router.Route(input::InputEvent::KeyDown(input::Key::Back));
    REQUIRE(gameBack);
    CHECK(!gameBack.Value() && stack.Value()->ActiveScreen() == third.Value());
    CHECK(device.Value()->Device() == ScreenInputDevice::Touch);
    app.SetRoot({});
}

// 장치 key 규칙(51.7절 "UG3b2 구현 세부" 2항 — UE IsKeyValidForInputType·GetFirstKeyForInputType):
// 키보드·마우스는 터치도 패드도 아닌 key, 첫 key는 순서대로, 뒤로 key는 라우터와 같다.
TEST(UiScreens_ScreenDeviceKeyRules) {
    const input::InputKey space = input::InputKey::FromKey(input::Key::Space);
    const input::InputKey wheel = input::InputKey::FromMouseAxis(input::MouseAxisKey::MouseWheel);
    const input::InputKey south = input::InputKey::FromGamepadButton(input::GamepadButton::South);
    const input::InputKey stick =
        input::InputKey::FromGamepadAxis(input::GamepadAxisKey::LeftStick);
    const input::InputKey finger = input::InputKey::FromTouch(0);
    CHECK(IsKeyForScreenDevice(space, ScreenInputDevice::KeyboardMouse));
    CHECK(IsKeyForScreenDevice(wheel, ScreenInputDevice::KeyboardMouse));
    CHECK(!IsKeyForScreenDevice(south, ScreenInputDevice::KeyboardMouse));
    CHECK(!IsKeyForScreenDevice(finger, ScreenInputDevice::KeyboardMouse));
    CHECK(IsKeyForScreenDevice(stick, ScreenInputDevice::Gamepad));
    CHECK(!IsKeyForScreenDevice(space, ScreenInputDevice::Gamepad));
    CHECK(IsKeyForScreenDevice(finger, ScreenInputDevice::Touch));
    const auto pinch = input::InputKey::FromGesture(input::TouchGesture::Pinch);
    CHECK(IsKeyForScreenDevice(pinch, ScreenInputDevice::Touch));
    CHECK(!IsKeyForScreenDevice(pinch, ScreenInputDevice::KeyboardMouse));
    CHECK(!IsKeyForScreenDevice(pinch, ScreenInputDevice::Gamepad));
    CHECK(!IsKeyForScreenDevice(input::InputKey{}, ScreenInputDevice::KeyboardMouse));

    const input::InputKey keys[] = {south, space, stick};
    CHECK(FirstKeyForScreenDevice(keys, ScreenInputDevice::Gamepad) == south);
    CHECK(FirstKeyForScreenDevice(keys, ScreenInputDevice::KeyboardMouse) == space);
    CHECK(FirstKeyForScreenDevice(keys, ScreenInputDevice::Touch).kind ==
          input::InputKeyKind::None);

    CHECK(IsScreenBackKey(input::InputKey::FromKey(input::Key::Escape)));
    CHECK(IsScreenBackKey(input::InputKey::FromKey(input::Key::Back)));
    CHECK(IsScreenBackKey(input::InputKey::FromGamepadButton(input::GamepadButton::East)));
    CHECK(!IsScreenBackKey(south));
    CHECK(ScreenBackKeyFor(ScreenInputDevice::KeyboardMouse) ==
          input::InputKey::FromKey(input::Key::Escape));
    CHECK(ScreenBackKeyFor(ScreenInputDevice::Gamepad) ==
          input::InputKey::FromGamepadButton(input::GamepadButton::East));
    CHECK(ScreenBackKeyFor(ScreenInputDevice::Touch) == input::InputKey::FromKey(input::Key::Back));
}

// 같은 값을 다시 넣는 setter는 바인딩 revision을 올리지 않는다(UE SetDisplayName·
// SetDisplayInActionBar도 다를 때만 알린다 — 3abe2574c 리뷰 M3). 장치 bit 밖 exemptDevices는
// InvalidArgument이고 바인딩은 그대로다(리뷰 L5).
TEST(UiScreens_ScreenActionSettersSkipSameValues) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    ObjectRegistry objects(allocator, types, {0x534352, 4});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto made = objects.NewObject<Screen>(access, GeneratedType<Screen>::Id());
    REQUIRE(made);
    auto resolved = objects.ResolveForWrite<Screen>(access, made.Value().Handle());
    REQUIRE(resolved);
    Screen& screen = *resolved.Value().Get().Value();
    constexpr Guid confirm{0x55473362, 21};
    constexpr Guid bad{0x55473362, 22};
    const auto handled = []() noexcept { return true; };

    ScreenActionDisplay outOfRange;
    outOfRange.exemptDevices = static_cast<uint8>(AllScreenInputDevices + 1);
    CHECK(screen.BindAction(bad, Delegate<bool()>::CreateLambda(handled), outOfRange).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(screen.FindActionDisplay(bad) == nullptr && screen.BindingRevision() == 0);

    ScreenActionDisplay named;
    named.displayName = ScreenTestsSaveText;
    REQUIRE(screen.BindAction(confirm, Delegate<bool()>::CreateLambda(handled), named));
    CHECK(screen.BindingRevision() == 1);
    CHECK(screen.SetActionDisplay(confirm, outOfRange).Error() == ErrorCode::InvalidArgument);
    CHECK(screen.BindingRevision() == 1);
    REQUIRE(screen.SetActionDisplay(confirm, named));
    CHECK(screen.BindingRevision() == 1);
    screen.SetActionDomain(Guid{});
    screen.SetDisplayBackInActionBar(false);
    screen.SetOverrideBackDisplayName(Text{});
    CHECK(screen.BindingRevision() == 1);

    screen.SetOverrideBackDisplayName(ScreenTestsSaveText);
    CHECK(screen.BindingRevision() == 2);
    screen.SetOverrideBackDisplayName(ScreenTestsSaveText);
    screen.SetDisplayBackInActionBar(true);
    screen.SetDisplayBackInActionBar(true);
    CHECK(screen.BindingRevision() == 3);
    ScreenActionDisplay hidden = named.Clone();
    hidden.displayInActionBar = false;
    REQUIRE(screen.SetActionDisplay(confirm, hidden));
    CHECK(screen.BindingRevision() == 4);
}

// 파생 WidgetAsset 결합(Docs/Design/UiToolkit/51-Ut5Completion/51.08-Ug4Design.ko.md UG4a 3항):
// 부모 결합은 부모 트리 Widget을, 파생 에셋의 결합은 자기 slot 내용을 푼다. 같은 필드를 사슬에서
// 두 번 결합하면 AlreadyExists, 파생 컨트롤러가 부모 컨트롤러의 파생이 아니면 TypeMismatch다.
TEST(UiScreens_DerivedAssetBindingsResolveAcrossTheChain) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    ObjectRegistry source(allocator, types, {0x534352, 10});
    ObjectRegistry game(allocator, types, {0x534352, 11});
    Guid focusField{};
    for (const auto& field : GeneratedType<Screen>::Schema().fields) {
        if (StringView(field.toolName.Data(), field.toolName.Size()) == "focusTarget") {
            focusField = field.id;
        }
    }

    REQUIRE(focusField != Guid{});
    const auto access = source.OwnerAccess();
    Array<RootRef<WidgetAsset>> keep(allocator);
    // 부모: Frame(Border) 안에 slot Body, 컨트롤러 Screen.
    const auto makeAsset = [&](ClassRef<UserWidget> controller) noexcept -> ObjectHandle {
        auto made = source.NewObject<WidgetAsset>(access, GeneratedType<WidgetAsset>::Id());
        if (!made) {
            return ObjectHandle{};
        }

        auto asset = source.ResolveForWrite<WidgetAsset>(access, made.Value().Handle());
        if (!asset || !asset.Value().Get().Value()->Initialize(source)) {
            return ObjectHandle{};
        }

        asset.Value().Get().Value()->SetController(controller);
        const ObjectHandle handle = made.Value().Handle();
        return keep.TryPushBack(Move(made.Value())) ? handle : ObjectHandle{};
    };
    const auto construct = [&](ObjectHandle asset, TypeId type, StringView name) noexcept {
        auto widgetAsset = source.Resolve<WidgetAsset>(access, asset);
        auto tree = widgetAsset ? source.ResolveForWrite<WidgetTree>(
                                      access, widgetAsset.Value().Get().Value()->Tree())
                                : Result<Borrow<WidgetTree>>::Failure(widgetAsset.Error());
        auto made = tree ? tree.Value().Get().Value()->ConstructWidget(source, type, name)
                         : Result<RootRef<Widget>>::Failure(tree.Error());
        return made ? made.Value().Handle() : ObjectHandle{};
    };
    const auto stableId = [&](ObjectHandle widget) noexcept {
        auto value = source.Resolve<Widget>(access, widget);
        return value ? value.Value().Get().Value()->StableId() : Guid{};
    };
    const auto compile = [&](ObjectHandle asset) noexcept {
        auto widgetAsset = source.Resolve<WidgetAsset>(access, asset);
        return widgetAsset ? widgetAsset.Value().Get().Value()->Compile(source, allocator)
                           : Result<WidgetTemplate>::Failure(widgetAsset.Error());
    };
    const auto edit = [&](ObjectHandle asset, auto&& fn) noexcept {
        auto widgetAsset = source.ResolveForWrite<WidgetAsset>(access, asset);
        return widgetAsset && fn(*widgetAsset.Value().Get().Value());
    };
    const auto editTree = [&](ObjectHandle asset, auto&& fn) noexcept {
        auto widgetAsset = source.Resolve<WidgetAsset>(access, asset);
        auto tree = widgetAsset ? source.ResolveForWrite<WidgetTree>(
                                      access, widgetAsset.Value().Get().Value()->Tree())
                                : Result<Borrow<WidgetTree>>::Failure(widgetAsset.Error());
        return tree && fn(*tree.Value().Get().Value());
    };

    WidgetTemplate parentBound(allocator);
    WidgetTemplate childBound(allocator);
    Guid frameId{};
    Guid volumeId{};
    {
        ObjectAccessScope scope(access);
        const ObjectHandle parent = makeAsset(ClassRef<UserWidget>::Of<Screen>());
        const ObjectHandle frame = construct(parent, GeneratedType<BorderWidget>::Id(), "Frame");
        const ObjectHandle body = construct(parent, GeneratedType<NamedSlotWidget>::Id(), "Body");
        REQUIRE(!frame.IsNull() && !body.IsNull());
        {
            auto border = source.ResolveForWrite<BorderWidget>(access, frame);
            REQUIRE(border);
            REQUIRE(border.Value().Get().Value()->SetContent(source, body));
        }

        REQUIRE(editTree(
            parent, [&](WidgetTree& tree) noexcept { return tree.SetRoot(source, frame).IsOk(); }));
        frameId = stableId(frame);

        // 자식: slot Body에 Volume(Slider), 컨트롤러 Screen.
        const auto makeChild = [&](ObjectHandle base, ClassRef<UserWidget> controller,
                                   StringView name) noexcept -> ObjectHandle {
            const ObjectHandle child = makeAsset(controller);
            const ObjectHandle slider = construct(child, GeneratedType<SliderWidget>::Id(), name);
            const bool linked = !slider.IsNull() && edit(child, [&](WidgetAsset& asset) noexcept {
                return asset.SetParentAsset(source, base).IsOk();
            }) && editTree(child, [&](WidgetTree& tree) noexcept {
                return tree.SetNamedSlotContent(source, "Body", slider).IsOk();
            });
            return linked ? child : ObjectHandle{};
        };

        // 부모 결합: focusTarget → Frame(부모 트리).
        REQUIRE(edit(parent, [&](WidgetAsset& asset) noexcept {
            return asset.AddBinding({focusField, frameId, false}).IsOk();
        }));
        const ObjectHandle first = makeChild(parent, ClassRef<UserWidget>::Of<Screen>(), "Volume");
        REQUIRE(!first.IsNull());
        auto built = compile(first);
        REQUIRE(built);
        parentBound = Move(built.Value());

        // 사슬에서 같은 필드를 두 번 결합하면 AlreadyExists다.
        const ObjectHandle second = makeChild(parent, ClassRef<UserWidget>::Of<Screen>(), "Level");
        REQUIRE(!second.IsNull());
        const ObjectHandle level = [&]() noexcept {
            auto widgetAsset = source.Resolve<WidgetAsset>(access, second);
            auto tree =
                widgetAsset
                    ? source.Resolve<WidgetTree>(access, widgetAsset.Value().Get().Value()->Tree())
                    : Result<Borrow<WidgetTree>>::Failure(widgetAsset.Error());
            return tree ? tree.Value().Get().Value()->NamedSlotContent("Body") : ObjectHandle{};
        }();
        REQUIRE(edit(second, [&](WidgetAsset& asset) noexcept {
            return asset.AddBinding({focusField, stableId(level), false}).IsOk();
        }));
        auto repeated = compile(second);
        REQUIRE(!repeated);
        CHECK(repeated.Error() == ErrorCode::AlreadyExists);
        {
            WidgetCompileDiagnostic diagnostic(allocator);
            auto widgetAsset = source.Resolve<WidgetAsset>(access, second);
            REQUIRE(widgetAsset);
            CHECK(!widgetAsset.Value().Get().Value()->Compile(source, allocator, nullptr,
                                                              &diagnostic));
            CHECK(diagnostic.code == WidgetCompileDiagnosticCode::BindingInvalid);
            CHECK(diagnostic.field == focusField);
        }

        // 부모 결합을 지운 부모 사본 대신: 결합 없는 새 부모로 자식 결합이 자기 slot 내용을 푼다.
        const ObjectHandle plain = makeAsset(ClassRef<UserWidget>::Of<Screen>());
        const ObjectHandle plainFrame =
            construct(plain, GeneratedType<BorderWidget>::Id(), "Frame");
        const ObjectHandle plainBody =
            construct(plain, GeneratedType<NamedSlotWidget>::Id(), "Body");
        {
            auto border = source.ResolveForWrite<BorderWidget>(access, plainFrame);
            REQUIRE(border);
            REQUIRE(border.Value().Get().Value()->SetContent(source, plainBody));
        }

        REQUIRE(editTree(plain, [&](WidgetTree& tree) noexcept {
            return tree.SetRoot(source, plainFrame).IsOk();
        }));
        const ObjectHandle third = makeChild(plain, ClassRef<UserWidget>::Of<Screen>(), "Volume");
        REQUIRE(!third.IsNull());
        const ObjectHandle volume = [&]() noexcept {
            auto widgetAsset = source.Resolve<WidgetAsset>(access, third);
            auto tree =
                widgetAsset
                    ? source.Resolve<WidgetTree>(access, widgetAsset.Value().Get().Value()->Tree())
                    : Result<Borrow<WidgetTree>>::Failure(widgetAsset.Error());
            return tree ? tree.Value().Get().Value()->NamedSlotContent("Body") : ObjectHandle{};
        }();
        volumeId = stableId(volume);
        REQUIRE(edit(third, [&](WidgetAsset& asset) noexcept {
            return asset.AddBinding({focusField, volumeId, false}).IsOk();
        }));
        auto own = compile(third);
        REQUIRE(own);
        childBound = Move(own.Value());

        // 파생 컨트롤러가 부모 컨트롤러(Screen)의 파생이 아니면 TypeMismatch다.
        const ObjectHandle mismatched =
            makeChild(plain, ClassRef<UserWidget>::Of<UserWidget>(), "Other");
        REQUIRE(!mismatched.IsNull());
        auto wrong = compile(mismatched);
        REQUIRE(!wrong);
        CHECK(wrong.Error() == ErrorCode::TypeMismatch);
        {
            WidgetCompileDiagnostic diagnostic(allocator);
            auto widgetAsset = source.Resolve<WidgetAsset>(access, mismatched);
            REQUIRE(widgetAsset);
            CHECK(!widgetAsset.Value().Get().Value()->Compile(source, allocator, nullptr,
                                                              &diagnostic));
            CHECK(diagnostic.code == WidgetCompileDiagnosticCode::ControllerMismatch);
        }

        // 필수 결합의 대상이 트리에 없으면 RUI1001이다(대상 widget·field).
        {
            constexpr Guid Missing{0x5255493130303100ull, 1};
            ObjectHandle data;
            REQUIRE(edit(third, [&](WidgetAsset& asset) noexcept {
                auto created =
                    asset.CreateExtension(source, GeneratedType<ViewModelAssetData>::Id());
                data = created ? created.Value().Handle() : ObjectHandle{};
                return created.IsOk();
            }));
            {
                auto models = source.ResolveForWrite<ViewModelAssetData>(access, data);
                REQUIRE(models);
                REQUIRE(models.Value().Get().Value()->AddBinding(
                    {.id = Missing,
                     .sourceKind = ViewModelSourceKind::Self,
                     .sourceField = focusField,
                     .widget = Missing,
                     .targetField = focusField,
                     .mode = ViewModelBindingMode::OneTime}));
            }

            WidgetCompileDiagnostic diagnostic(allocator);
            auto widgetAsset = source.Resolve<WidgetAsset>(access, third);
            REQUIRE(widgetAsset);
            CHECK(!widgetAsset.Value().Get().Value()->Compile(source, allocator, nullptr,
                                                              &diagnostic));
            CHECK(diagnostic.code == WidgetCompileDiagnosticCode::BindingTargetMissing);
            CHECK(diagnostic.widget == Missing);
        }
    }

    ObjectAccessScope scope(game.OwnerAccess());
    auto fromParent = parentBound.Instantiate(game);
    auto fromChild = childBound.Instantiate(game);
    REQUIRE(fromParent && fromChild);
    auto parentScreen = game.Resolve<Screen>(game.OwnerAccess(), fromParent.Value().Handle());
    auto childScreen = game.Resolve<Screen>(game.OwnerAccess(), fromChild.Value().Handle());
    REQUIRE(parentScreen && childScreen);
    auto focused =
        game.Resolve<Widget>(game.OwnerAccess(), parentScreen.Value().Get().Value()->FocusTarget());
    auto own =
        game.Resolve<Widget>(game.OwnerAccess(), childScreen.Value().Get().Value()->FocusTarget());
    REQUIRE(focused && own);
    CHECK(focused.Value().Get().Value()->StableId() == frameId);
    CHECK(own.Value().Get().Value()->StableId() == volumeId);
}

} // namespace rocks::ui
