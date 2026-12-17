#include <Core/ScopeExit.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiScreens/ScreenInputRouter.h>
#include <UiScreens/Screen.generated.h>
#include <UiWidget/Core/WidgetAsset.h>
#include <UiWidget/Core/WidgetAsset.generated.h>

#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Controls/SliderWidget.generated.h>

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
    auto first = stack.Value()->AddScreen(ClassRef<Screen>::Of<Screen>());
    auto second = stack.Value()->AddScreen(ClassRef<Screen>::Of<Screen>());
    REQUIRE(first && second);
    input::InputEvent repeat = input::InputEvent::KeyDown(input::Key::Back);
    repeat.repeat = true;
    REQUIRE(router.Route(repeat));
    CHECK(stack.Value()->ActiveScreen() == second.Value());
    REQUIRE(router.Route(input::InputEvent::KeyDown(input::Key::Back)).Value());
    CHECK(stack.Value()->ActiveScreen() == first.Value());
    app.SetRoot({});
}

} // namespace rocks::ui
