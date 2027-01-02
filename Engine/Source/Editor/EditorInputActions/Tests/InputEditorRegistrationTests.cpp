#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/InputEditorRegistration.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetInlineCreateArgs.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <InputActions/Haptics/HapticAttenuation.generated.h>
#include <InputActions/Haptics/HapticAttenuation.h>
#include <InputActions/Haptics/HapticEffectAsset.generated.h>
#include <InputActions/Haptics/HapticEffectAsset.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputAction.h>
#include <InputActions/InputActionsModule.h>
#include <InputActions/InputContext.generated.h>
#include <InputActions/InputContext.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>

// 입력 편집기 등록 시험이다(Docs/Design/InputActions 9.3절 — IA6c2): 종류·창·메뉴를 올리고 놓기,
// 실패 되돌리기, 새 에셋 만들기, 고른 액션으로 컨텍스트 만들기.
using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::editor_session_test;
using editor::AssetKindRegistry;
using editor::EditorNotifications;
using editor::InputEditorRegistration;
using editor::ShellAssetBrowsing;
using editor::ShellExtensions;

namespace input_editor_registration_tests_file {

namespace {

struct EditorShellScene {
    explicit EditorShellScene(AssetEnv& target) noexcept
        : env(target), scene(target, "input-editor", "input-editor-engine"),
          extensions(target.allocator), menus(target.allocator), kinds(target.allocator),
          registration(target.allocator) {
        ready = input::RegisterInputActionsTypes(env.modules).IsOk() &&
                scene.Prepare(env, nullptr) && scene.Open(env);
        extensions.AttachAssetSession(&scene.session);
        kinds.SetTypes(&env.types);
        kinds.AttachMenus(&menus);
    }

    ~EditorShellScene() noexcept {
        registration.Release();
        kinds.AttachMenus(nullptr);
        kinds.SetTypes(nullptr);
        extensions.AttachAssetSession(nullptr);
    }

    InputEditorRegistration::Shell Shell() noexcept {
        return {.extensions = extensions,
                .kinds = kinds,
                .menus = menus,
                .notifications = notifications};
    }

    // type의 메뉴에 만들기 묶음이 있는지다.
    bool HasCreateSection(TypeId type) noexcept {
        String name(env.allocator);
        Array<editor::MenuOutlineItem> items(env.allocator);
        if (!kinds.MenuName(type, name) || !menus.Outline(name.View(), items)) {
            return false;
        }

        for (const editor::MenuOutlineItem& item : items) {
            if (item.kind == editor::MenuOutlineKind::Section && item.name == "GetAssetActions") {
                return true;
            }
        }

        return false;
    }

    // path의 색인 항목 id다. 없으면 null이다.
    AssetId At(StringView path) noexcept {
        auto parsed = ParseLogicalPath(env.allocator, path);
        if (!parsed) {
            return AssetId{};
        }

        auto entry = scene.session.Service().Index().FindByPath(parsed.Value());
        return entry ? entry.Value()->id : AssetId{};
    }

    // 컨텍스트의 매핑이 actions 차례인지다.
    bool Maps(AssetId id, Span<const AssetId> actions) noexcept {
        EditorPackageSet& packages = scene.session.Packages();
        auto opened = packages.Open(id);
        auto object =
            opened ? packages.Registry().FindChild(packages.Access(), opened.Value(), StringView())
                   : Result<ObjectHandle>::Failure(opened.Error());
        const auto* context =
            object ? Pointer<input::InputContext>(packages.Registry(), object.Value()) : nullptr;
        if (context == nullptr || context->data.bindings.Size() != actions.Size()) {
            return false;
        }

        for (usize index = 0; index < actions.Size(); ++index) {
            if (context->data.bindings[index].action != actions[index].value) {
                return false;
            }
        }

        return true;
    }

    AssetEnv& env;
    SessionScene scene;
    ShellExtensions extensions;
    editor::MenuRegistry menus;
    AssetKindRegistry kinds;
    EditorNotifications notifications;
    InputEditorRegistration registration;
    bool ready = false;
};

// 이름 짓기를 받아 두는 에셋 브라우저다.
class NamingBrowser final : public editor::AssetBrowsingProvider {
public:
    explicit NamingBrowser(Allocator& allocator) noexcept : folder(allocator), name(allocator) {
    }

    Result<void> SelectedAssets(Array<AssetId>&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> ShowAssets(Span<const AssetId>) noexcept override {
        return Result<void>::Success();
    }

    Result<void> ImportInto(StringView) noexcept override {
        return Result<void>::Success();
    }

    Result<void> BeginCreate(editor::AssetInlineCreateArgs&& args) noexcept override {
        type = args.type;
        create = Move(args.create);
        const Result<void> kept = folder.TryAssign(args.folder);
        return kept ? name.TryAssign(args.name) : Result<void>::Failure(kept.Error());
    }

    String folder;
    String name;
    TypeId type{};
    editor::AssetCreator create;
};

} // namespace

// 종류 넷이 이름·범주·만들기·창을 갖고, 만들기 묶음은 액션 메뉴에만 있다. 놓으면 남지 않는다.
TEST(InputEditorRegistration_RegistersKindsAndEditors) {
    AssetEnv env;
    EditorShellScene shell(env);
    REQUIRE(shell.ready);
    REQUIRE(shell.registration.Register(shell.Shell(), {}));
    CHECK(shell.registration.IsRegistered());

    struct Expected {
        TypeId type;
        StringView name;
        StringView section;
        StringView editor;
        bool createsContext;
    };
    const Expected expected[] = {
        {ObjectTypeIdOf<input::InputAction>(), "Input Action", "Input Actions",
         editor::InputActionEditorName, true},
        {ObjectTypeIdOf<input::InputContext>(), "Input Context", "Input Actions",
         editor::InputContextEditorName, false},
        {ObjectTypeIdOf<input::HapticEffectAsset>(), "Haptic Effect", "Haptics",
         editor::HapticEffectEditorName, false},
        {ObjectTypeIdOf<input::HapticAttenuation>(), "Haptic Attenuation", "Haptics", "", false}};
    CHECK(shell.kinds.Count() == InputEditorRegistration::KindCount);
    for (const Expected& each : expected) {
        const editor::AssetKindDesc* kind = shell.kinds.FindExact(each.type);
        REQUIRE(kind != nullptr);
        CHECK(kind->displayName.SourcePattern() == each.name);
        CHECK(kind->createMenu.IsEmpty() && kind->createSection.SourcePattern() == each.section);
        CHECK(kind->categories == editor::AssetCategoryBit(editor::AssetCategory::Input));
        CHECK(kind->create.IsBound() && !kind->open.IsBound());
        CHECK(shell.extensions.AssetEditorName(each.type) == each.editor);
        CHECK(shell.HasCreateSection(each.type) == each.createsContext);
        // 미리 재생은 진동만 한다.
        const bool isPlayable = each.type == ObjectTypeIdOf<input::HapticEffectAsset>();
        CHECK(kind->preview.toggle.IsBound() == isPlayable);
        CHECK(kind->preview.isPlaying.IsBound() == isPlayable);
    }

    CHECK(shell.extensions.TryoutExtensionCount() == 1);

    CHECK(shell.registration.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    shell.registration.Release();
    CHECK(!shell.registration.IsRegistered() && shell.kinds.Count() == 0);
    CHECK(shell.extensions.TryoutExtensionCount() == 0);
    for (const Expected& each : expected) {
        CHECK(shell.extensions.AssetEditorName(each.type).IsEmpty());
    }

    // 놓은 뒤 다시 올릴 수 있다.
    CHECK(shell.registration.Register(shell.Shell(), {}));
    CHECK(shell.HasCreateSection(ObjectTypeIdOf<input::InputAction>()));
}

// 마지막 종류가 이미 있으면 앞서 올린 종류와 창도 남지 않는다.
TEST(InputEditorRegistration_RollsBackOnKindClash) {
    AssetEnv env;
    EditorShellScene shell(env);
    REQUIRE(shell.ready);
    auto clash = shell.kinds.Register({.type = ObjectTypeIdOf<input::HapticAttenuation>(),
                                       .displayName = Text(Invariant("Taken"))});
    REQUIRE(clash);
    CHECK(shell.registration.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(!shell.registration.IsRegistered() && shell.kinds.Count() == 1);
    CHECK(shell.extensions.TryoutExtensionCount() == 0);
    for (const TypeId type :
         {ObjectTypeIdOf<input::InputAction>(), ObjectTypeIdOf<input::InputContext>(),
          ObjectTypeIdOf<input::HapticEffectAsset>()}) {
        CHECK(shell.extensions.AssetEditorName(type).IsEmpty());
    }

    clash.Value().Reset();
    CHECK(shell.registration.Register(shell.Shell(), {}));
}

// 만들기 메뉴로 만든 에셋은 타입 기본값이다. 진동은 채널이 없다. 세션이 없거나 만들 수 없는
// 자리면 오류다.
TEST(InputEditorRegistration_CreatesDefaultAssets) {
    AssetEnv env;
    EditorShellScene shell(env);
    REQUIRE(shell.ready);
    REQUIRE(shell.registration.Register(shell.Shell(), {}));
    const TypeId haptic = ObjectTypeIdOf<input::HapticEffectAsset>();
    for (const TypeId type :
         {ObjectTypeIdOf<input::InputAction>(), ObjectTypeIdOf<input::InputContext>(), haptic,
          ObjectTypeIdOf<input::HapticAttenuation>()}) {
        const auto made = shell.kinds.Create({.path = "/Game/Input/New", .type = type});
        REQUIRE(made);
        CHECK(!made.Value().IsNull());
    }

    CHECK(!shell.At("/Game/Input/New").IsNull() && !shell.At("/Game/Input/New2").IsNull());
    CHECK(shell.kinds.Create({.path = "/Engine/New", .type = haptic}).Error() ==
          ErrorCode::InvalidArgument);
    shell.extensions.AttachAssetSession(nullptr);
    CHECK(shell.kinds.Create({.path = "/Game/Input/New", .type = haptic}).Error() ==
          ErrorCode::NotReady);
}

// 브라우저가 있으면 이름을 짓게 하고, 지은 이름으로 만든다. 없으면 제안한 이름으로 바로 만든다.
TEST(InputEditorRegistration_CreatesContextFromActions) {
    AssetEnv env;
    EditorShellScene shell(env);
    REQUIRE(shell.ready);
    REQUIRE(shell.registration.Register(shell.Shell(), {}));
    const TypeId action = ObjectTypeIdOf<input::InputAction>();
    const auto jump = shell.kinds.Create({.path = "/Game/Input/Jump", .type = action});
    const auto fire = shell.kinds.Create({.path = "/Game/Input/Fire", .type = action});
    REQUIRE(jump && fire);
    const AssetId actions[] = {jump.Value(), fire.Value()};

    ShellAssetBrowsing browsing(env.allocator);
    NamingBrowser browser(env.allocator);
    REQUIRE(browsing.AddProvider(browser, nullptr, {}));
    {
        // 메뉴의 목록은 이름을 짓기 전에 사라진다.
        Array<AssetId> menu(env.allocator);
        REQUIRE(menu.TryAppend(actions));
        shell.registration.CreateContextFrom(menu.View(), &browsing);
    }

    CHECK(browser.folder.View() == "/Game/Input" && browser.name.View() == "JumpContext");
    CHECK(browser.type == ObjectTypeIdOf<input::InputContext>());
    CHECK(shell.At("/Game/Input/JumpContext").IsNull());
    REQUIRE(browser.create.IsBound());
    const auto named = browser.create.Execute({.path = "/Game/Input/OnFoot", .type = browser.type});
    REQUIRE(named);
    CHECK(shell.At("/Game/Input/OnFoot") == named.Value());
    CHECK(shell.Maps(named.Value(), actions));

    shell.registration.CreateContextFrom(actions, nullptr);
    const AssetId direct = shell.At("/Game/Input/JumpContext");
    REQUIRE(!direct.IsNull());
    CHECK(shell.Maps(direct, actions));

    // 세션이 없거나 고른 것이 없으면 아무것도 만들지 않는다.
    shell.registration.CreateContextFrom({}, nullptr);
    shell.extensions.AttachAssetSession(nullptr);
    shell.registration.CreateContextFrom(actions, nullptr);
    CHECK(shell.At("/Game/Input/JumpContext1").IsNull());
    browsing.RemoveProvider(browser);
}

// 이름을 짓는 사이에 등록을 놓으면 그 뒤에 지은 이름으로 아무것도 만들지 않는다.
TEST(InputEditorRegistration_ReleaseEndsTheNaming) {
    AssetEnv env;
    EditorShellScene shell(env);
    REQUIRE(shell.ready);
    REQUIRE(shell.registration.Register(shell.Shell(), {}));
    const auto jump = shell.kinds.Create(
        {.path = "/Game/Input/Jump", .type = ObjectTypeIdOf<input::InputAction>()});
    REQUIRE(jump);
    ShellAssetBrowsing browsing(env.allocator);
    NamingBrowser browser(env.allocator);
    REQUIRE(browsing.AddProvider(browser, nullptr, {}));
    const AssetId actions[] = {jump.Value()};
    shell.registration.CreateContextFrom(actions, &browsing);
    REQUIRE(browser.create.IsBound());
    shell.registration.Release();
    const auto late = browser.create.Execute({.path = "/Game/Input/Late", .type = browser.type});
    CHECK(late.Error() == ErrorCode::Cancelled && shell.At("/Game/Input/Late").IsNull());
    browsing.RemoveProvider(browser);
}

} // namespace input_editor_registration_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
