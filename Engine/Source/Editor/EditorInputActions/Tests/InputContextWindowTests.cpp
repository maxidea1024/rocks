#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/InputEditorRegistration.h"
#include "InputContextScene.h"

#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>
#include <UiFramework/Layout/Frame.h>

// 입력 에셋 창이 공용 Details에 매핑 배치를 거는지 본다(Docs/Design/InputActions 9.2절 — IA6c4b).
using namespace rocks;
using namespace rocks::input_context_test;

namespace input_context_window_tests_file {

namespace {

// 등록한 편집기와, 받은 재료를 적는 Details 공장이다.
struct WindowScene : EditingScene {
    explicit WindowScene(AssetEnv& testEnv) noexcept
        : EditingScene(testEnv), extensions(testEnv.allocator), menus(testEnv.allocator),
          kinds(testEnv.allocator), registration(testEnv.allocator) {
        extensions.AttachAssetSession(&scene.session);
        kinds.SetTypes(&env.types);
        kinds.AttachMenus(&menus);
        auto token = extensions.RegisterAssetDetails(
            {.make = editor::AssetDetailsFactory::CreateLambda(
                 [this](const editor::AssetDetailsArgs& args) noexcept {
                     return MakeDetails(args);
                 })});
        ready = ready && token &&
                registration
                    .Register({.extensions = extensions,
                               .kinds = kinds,
                               .menus = menus,
                               .notifications = notifications},
                              {})
                    .IsOk();
        if (token) {
            details = Move(token.Value());
        }
    }

    ~WindowScene() noexcept {
        registration.Release();
        details.Reset();
        kinds.AttachMenus(nullptr);
        kinds.SetTypes(nullptr);
        extensions.AttachAssetSession(nullptr);
    }

    Result<editor::AssetEditorContent> Open(TypeId type) noexcept {
        editor::AssetEditorArgs args;
        args.details.allocator = &env.allocator;
        args.details.document = target.document;
        args.details.commands = target.commands;
        args.details.object = target.context;
        args.details.assets = &scene.session;
        return extensions.MakeAssetEditor(type, args);
    }

    Result<editor::AssetDetailsContent> MakeDetails(const editor::AssetDetailsArgs& args) noexcept {
        using Content = Result<editor::AssetDetailsContent>;
        layouts = args.instanceLayouts.Size();
        isContextLayout =
            layouts == 1 && args.instanceLayouts[0].type == ObjectTypeIdOf<input::InputContext>();
        auto frame = SharedPtr<ui::Frame>::TryMake(env.allocator, env.allocator);
        if (isRefusing || !frame) {
            return Content::Failure(ErrorCode::NotReady);
        }

        editor::AssetDetailsContent content;
        content.element = SharedPtr<ui::Element>(frame.Value());
        content.release = Delegate<void()>::CreateLambda([this]() noexcept { ++released; });
        return Content::Success(Move(content));
    }

    editor::ShellExtensions extensions;
    editor::MenuRegistry menus;
    editor::AssetKindRegistry kinds;
    editor::EditorNotifications notifications;
    editor::InputEditorRegistration registration;
    editor::ShellExtensionToken details;
    usize layouts = 0;
    uint32 released = 0;
    bool isContextLayout = false;
    bool isRefusing = false;
};

} // namespace

// 입력 컨텍스트 창에만 배치가 걸리고, 창을 닫으면 Details를 한 번 놓는다.
TEST(InputContextWindow_UsesTheMappingLayout) {
    AssetEnv env;
    WindowScene scene(env);
    REQUIRE(scene.ready);
    auto action = scene.Open(ObjectTypeIdOf<input::InputAction>());
    REQUIRE(action);
    CHECK(scene.layouts == 0);
    action.Value().release.ExecuteIfBound();
    CHECK(scene.released == 1);

    auto context = scene.Open(ObjectTypeIdOf<input::InputContext>());
    REQUIRE(context);
    CHECK(scene.isContextLayout);
    context.Value().release.ExecuteIfBound();
    CHECK(scene.released == 2);

    // 놓은 배치는 문서를 듣지 않는다.
    CHECK(editor::AddInputMapping(scene.target, BaseInputMappings, {}));
}

// Details를 만들지 못하면 배치도 남지 않는다.
TEST(InputContextWindow_ReleasesTheLayoutOnFailure) {
    AssetEnv env;
    WindowScene scene(env);
    REQUIRE(scene.ready);
    scene.isRefusing = true;
    CHECK(scene.Open(ObjectTypeIdOf<input::InputContext>()).Error() == ErrorCode::NotReady);
    CHECK(scene.isContextLayout && scene.released == 0);
    CHECK(editor::AddInputMapping(scene.target, BaseInputMappings, {}));
}

// self-test는 등록한 편집기가 만든 내용만 받고, 창이 여럿이어도 제 창의 재료를 찾는다.
TEST(InputContextWindow_SelfCheckFindsItsWindow) {
    AssetEnv env;
    WindowScene scene(env);
    REQUIRE(scene.ready);
    const TypeId action = ObjectTypeIdOf<input::InputAction>();
    const TypeId context = ObjectTypeIdOf<input::InputContext>();
    auto first = scene.Open(action);
    auto second = scene.Open(context);
    REQUIRE(first && second);
    CHECK(scene.extensions.RunAssetEditorSelfCheck(action, *first.Value().element, {}));
    CHECK(scene.extensions.RunAssetEditorSelfCheck(context, *second.Value().element, {}));

    // 닫은 창 뒤에 연 창도 찾는다.
    first.Value().release.ExecuteIfBound();
    first.Value() = {};
    auto third = scene.Open(action);
    REQUIRE(third);
    CHECK(scene.extensions.RunAssetEditorSelfCheck(context, *second.Value().element, {}));
    CHECK(scene.extensions.RunAssetEditorSelfCheck(action, *third.Value().element, {}));

    auto foreign = SharedPtr<ui::Frame>::TryMake(env.allocator, env.allocator);
    REQUIRE(foreign);
    CHECK(!scene.extensions.RunAssetEditorSelfCheck(action, *foreign.Value(), {}));
    second.Value().release.ExecuteIfBound();
    third.Value().release.ExecuteIfBound();
}

} // namespace input_context_window_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
