#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../../EditorFramework/Tests/ShellNotificationTestSupport.h"
#include "../Private/HapticPreview.h"
#include "../Private/HapticPreviewMenu.h"
#include "FakeGamepadLink.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <InputActions/Haptics/HapticEffectAsset.generated.h>
#include <InputActions/Haptics/HapticEffectAsset.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputAction.h>
#include <InputActions/InputActionsModule.h>
#include <InputActions/InputAssetAccess.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

// 진동 에셋의 미리 재생 시험이다(Docs/Design/InputActions 9.8절 — IA6c6): 저장하지 않은 값, 흐른
// 시간, 앱이 뒤로 감, Tryout, 재생하지 못한 까닭 알림, 메뉴와 툴바.
using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::editor_session_test;
using editor::HapticPreview;
using input_edit_test::FakeGamepadLink;

namespace haptic_preview_tests_file {

namespace {

constexpr uint64 HapticSecond = 1'000'000'000;
// 재생은 시계가 0이 아닌 곳에서 시작한다.
constexpr uint64 HapticStart = 50 * HapticSecond;
constexpr float HapticTolerance = 1e-4f;
constexpr Vec2 HapticUiArea{800, 600};
constexpr StringView HapticMenuName = "AssetBrowser.AssetContextMenu.HapticEffectAsset";
constexpr StringView HapticToolBarName = "AssetEditor.HapticEffectEditor.ToolBar";

// 알림 목록을 단 Application과, 진동 메뉴의 두 줄을 채우는 메뉴 등록부다.
struct HapticUi {
    explicit HapticUi(Allocator& target) noexcept : allocator(target), app(target), menus(target) {
        auto madeShaper =
            SharedPtr<shell_notification_test::NotificationTestShaper>::TryMake(target, target);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(target, target);
        auto menuAnchor = SharedPtr<ui::MenuAnchor>::TryMake(target, target);
        shaper = madeShaper.Value();
        root = overlay.Value();
        anchor = menuAnchor.Value();
        auto made =
            SharedPtr<ui::NotificationList>::TryMake(target, target, shaper, ui::Platform{});
        auto created = menus.CreateOwner("HapticPreviewTests");
        if (!made || !created || !root->TryAddSlot(anchor, 0) ||
            !root->TryAddSlot(made.Value(), 1)) {
            return;
        }

        list = made.Value();
        owner = Move(created.Value());
        app.SetRoot(root);
        app.SetNotificationList(list);
        app.BeginFrame();
        // 셸에서는 에셋 종류와 창이 이 메뉴들을 등록한다.
        ready = app.UpdatePaintCache(ui::Geometry::Root(HapticUiArea, {}), 1).IsOk() &&
                menus.RegisterMenu(owner, HapticMenuName) &&
                menus.RegisterMenu(owner, HapticToolBarName, {.kind = editor::MenuKind::ToolBar});
    }

    bool Fill(Span<const AssetId> selected) noexcept {
        play = nullptr;
        stop = nullptr;
        auto context = ui::MenuContext::ForElement(allocator, *root, shaper, *anchor);
        if (!context) {
            return false;
        }

        ui::MenuBuilder menu(context.Value(), anchor.Get());
        editor::AssetContextMenuContext assets;
        assets.assets = selected;
        editor::MenuFillContext fill;
        if (!fill.Add(assets) || !menus.Fill(HapticMenuName, menu, fill)) {
            return false;
        }

        auto made = menu.MakePanel();
        if (!made) {
            return false;
        }

        panel = made.Value();
        for (usize index = 0; index < panel->ChildCount(); ++index) {
            auto* row = ui::ElementCast<ui::MenuRow>(panel->ChildAt(index));
            if (row != nullptr) {
                (play == nullptr ? play : stop) = row;
            }
        }

        return play != nullptr && stop != nullptr && play->LabelText() == "Play" &&
               stop->LabelText() == "Stop";
    }

    Result<SharedPtr<ui::ToolBar>> ToolBarFor(AssetId asset) noexcept {
        ui::ToolBarBuilder builder(allocator, SharedPtr<ui::TextShaper>(shaper), {},
                                   ui::ToolBarKind::Slim);
        editor::AssetEditorMenuContext window;
        window.asset = asset;
        editor::MenuFillContext fill;
        if (!fill.Add(window) || !menus.FillToolBar(HapticToolBarName, builder, fill)) {
            return Result<SharedPtr<ui::ToolBar>>::Failure(ErrorCode::NotFound);
        }

        return builder.MakeToolBar();
    }

    Allocator& allocator;
    ui::Application app;
    editor::MenuRegistry menus;
    editor::MenuOwnerToken owner;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<ui::Overlay> root;
    SharedPtr<ui::MenuAnchor> anchor;
    SharedPtr<ui::NotificationList> list;
    SharedPtr<ui::MenuPanel> panel;
    ui::MenuRow* play = nullptr;
    ui::MenuRow* stop = nullptr;
    bool ready = false;
};

// 진동 에셋 둘과 액션 하나를 둔 세션이다. 첫 패드가 꽂혀 있다.
struct HapticScene {
    explicit HapticScene(AssetEnv& target) noexcept
        : env(target), scene(target, "haptic-preview", "haptic-preview-engine"),
          ui(target.allocator), extensions(target.allocator),
          link(SharedPtr<FakeGamepadLink>::TryMake(target.allocator, target.allocator).Value()),
          preview(target.allocator, link) {
        if (!ui.ready || !input::RegisterInputActionsTypes(env.modules) ||
            !scene.Prepare(env, nullptr) || !scene.Open(env)) {
            return;
        }

        list = ui.list;
        notifications.Attach(list, {});
        extensions.AttachAssetSession(&scene.session);
        preview.Attach(extensions, notifications);
        link->pads[0].connected = true;
        rumble = Create<input::HapticEffectAsset>("/Game/Rumble");
        other = Create<input::HapticEffectAsset>("/Game/Other");
        action = Create<input::InputAction>("/Game/Jump");
        ready = !action.IsNull() && Fill(rumble, 1.0f) && Fill(other, 0.5f);
    }

    ~HapticScene() noexcept {
        preview.Detach();
        extensions.AttachAssetSession(nullptr);
        notifications.Detach();
    }

    template <class T>
    AssetId Create(StringView path) noexcept {
        editor::AssetOperationReport report(env.allocator);
        return scene.session.CreateAsset(path, TypeIdOf<T>(), {}, report).IsOk() ? report.id
                                                                                 : AssetId{};
    }

    ObjectHandle Object(AssetId id) noexcept {
        EditorPackageSet& packages = scene.session.Packages();
        auto package = packages.Open(id);
        auto object = package ? packages.Registry().FindChild(packages.Access(), package.Value(),
                                                              StringView())
                              : Result<ObjectHandle>::Failure(package.Error());
        return object ? object.Value() : ObjectHandle{};
    }

    // 1초 동안 0에서 peak까지 오르는 채널 하나로 바꾼다. 저장하지 않는다.
    bool Fill(AssetId id, float peak) noexcept {
        auto* asset =
            Pointer<input::HapticEffectAsset>(scene.session.Packages().Registry(), Object(id));
        if (asset == nullptr) {
            return false;
        }

        input::HapticChannel channel(asset->effect.channels.GetAllocator());
        asset->effect.channels.Clear();
        return channel.curve.TryAddKey(0.0f, 0.0f) && channel.curve.TryAddKey(1.0f, peak) &&
               asset->effect.channels.TryPushBack(Move(channel));
    }

    // 마지막으로 쓴 값의 큰 왼쪽 모터다.
    float Motor() const noexcept {
        return link->writes.IsEmpty() ? 0.0f
                                      : link->writes[link->writes.Size() - 1].values.leftLarge;
    }

    bool MotorIs(float expected) const noexcept {
        return math::IsNearlyEqual(Motor(), expected, HapticTolerance);
    }

    // 알림이 count개이고 마지막이 이 글인지다.
    bool LastNoticeIs(usize count, StringView text, StringView subText) noexcept {
        return list->Count() == count &&
               shell_notification_test::NoticeText(*list, count - 1) == text &&
               shell_notification_test::NoticeSubText(*list, count - 1) == subText;
    }

    AssetEnv& env;
    SessionScene scene;
    HapticUi ui;
    editor::ShellExtensions extensions;
    editor::EditorNotifications notifications;
    SharedPtr<ui::NotificationList> list;
    SharedPtr<FakeGamepadLink> link;
    HapticPreview preview;
    AssetId rumble;
    AssetId other;
    AssetId action;
    bool ready = false;
};

} // namespace

// 저장하지 않은 값을 재생하고, 첫 Tick은 시작 시각만 정하며, 그 뒤 흐른 만큼 나아가 끝에서 멈춘다.
TEST(HapticPreview_PlaysUnsavedValuesByTheClock) {
    AssetEnv env;
    HapticScene scene(env);
    REQUIRE(scene.ready);
    scene.preview.Play(scene.rumble);
    CHECK(scene.preview.IsPlaying(scene.rumble) && scene.preview.Playing() == scene.rumble);
    CHECK(!scene.preview.IsPlaying(scene.other) && !scene.preview.IsPlaying(AssetId{}));

    scene.preview.Tick(HapticStart);
    CHECK(scene.MotorIs(0.0f));
    scene.preview.Tick(HapticStart + HapticSecond / 4);
    CHECK(scene.MotorIs(0.25f));
    // 거꾸로 간 시계는 나아가지 않는다.
    scene.preview.Tick(HapticStart);
    CHECK(scene.MotorIs(0.25f));
    scene.preview.Tick(HapticStart + HapticSecond / 4);
    CHECK(scene.MotorIs(0.5f));
    scene.preview.Tick(HapticStart + 3 * HapticSecond);
    CHECK(scene.preview.Playing().IsNull() && scene.MotorIs(0.0f) && !scene.link->open);

    // 고친 값은 다음 재생부터다. 쉬는 동안 흐른 시간은 세지 않는다.
    REQUIRE(scene.Fill(scene.rumble, 0.5f));
    scene.preview.Play(scene.rumble);
    scene.preview.Tick(HapticStart + 100 * HapticSecond);
    scene.preview.Tick(HapticStart + 100 * HapticSecond + HapticSecond / 2);
    CHECK(scene.MotorIs(0.25f));
    CHECK(scene.list->Count() == 0);
}

// 같은 에셋을 다시 누르면 멈추고, 다른 에셋은 바꿔 튼다.
TEST(HapticPreview_TogglesOneEffectAtATime) {
    AssetEnv env;
    HapticScene scene(env);
    REQUIRE(scene.ready);
    scene.preview.Toggle(scene.rumble);
    CHECK(scene.preview.IsPlaying(scene.rumble));
    scene.preview.Toggle(scene.other);
    CHECK(scene.preview.IsPlaying(scene.other) && !scene.preview.IsPlaying(scene.rumble));
    scene.preview.Toggle(scene.other);
    CHECK(scene.preview.Playing().IsNull() && !scene.link->open);
}

// 앱이 뒤로 가면 멈춘다. Tryout이 시작해도 멈추고, 끝날 때까지 까닭을 알리며 재생하지 않는다.
TEST(HapticPreview_StopsInBackgroundAndTryout) {
    AssetEnv env;
    HapticScene scene(env);
    REQUIRE(scene.ready);
    scene.preview.Play(scene.rumble);
    scene.preview.SetForeground(true);
    CHECK(scene.preview.IsPlaying(scene.rumble));
    scene.preview.SetForeground(false);
    CHECK(scene.preview.Playing().IsNull() && !scene.link->open);

    scene.preview.Play(scene.rumble);
    scene.preview.SetTryoutRunning(true);
    CHECK(scene.preview.Playing().IsNull() && !scene.link->open);
    scene.preview.Play(scene.rumble);
    CHECK(scene.preview.Playing().IsNull());
    CHECK(scene.LastNoticeIs(1, "Rumble could not be played",
                             "The Tryout is using the gamepad. Stop it first."));
    scene.preview.SetTryoutRunning(false);
    scene.preview.Play(scene.rumble);
    CHECK(scene.preview.IsPlaying(scene.rumble) && scene.list->Count() == 1);
}

// 재생하지 못한 까닭을 알리고, 앞에서 재생하던 것도 멈춰 있다.
TEST(HapticPreview_ExplainsFailures) {
    AssetEnv env;
    HapticScene scene(env);
    REQUIRE(scene.ready);
    scene.preview.Play(scene.rumble);
    scene.preview.Play(scene.action);
    CHECK(scene.preview.Playing().IsNull());
    CHECK(scene.LastNoticeIs(1, "Jump could not be played", "Reason: TypeMismatch"));

    scene.link->pads[0].connected = false;
    scene.preview.Play(scene.rumble);
    CHECK(scene.LastNoticeIs(2, "Rumble could not be played",
                             "Connect a gamepad to play the haptic effect."));

    scene.link->pads[0].connected = true;
    scene.link->openError = ErrorCode::Unsupported;
    scene.preview.Play(scene.rumble);
    CHECK(scene.LastNoticeIs(3, "Rumble could not be played",
                             "This gamepad or platform has no vibration."));
    CHECK(scene.preview.Playing().IsNull() && !scene.link->open);

    // 세션이 없으면 알릴 이름도 없다. 로그만 남긴다.
    scene.extensions.AttachAssetSession(nullptr);
    scene.preview.Play(scene.rumble);
    CHECK(scene.preview.Playing().IsNull() && scene.list->Count() == 3);
}

// 놓으면 멈추고, 놓은 뒤의 재생은 아무것도 하지 않는다.
TEST(HapticPreview_DetachStops) {
    AssetEnv env;
    HapticScene scene(env);
    REQUIRE(scene.ready);
    scene.preview.Play(scene.rumble);
    scene.preview.Detach();
    CHECK(scene.preview.Playing().IsNull() && !scene.link->open);
    scene.preview.Play(scene.rumble);
    CHECK(scene.preview.Playing().IsNull() && scene.list->Count() == 0);
}

// 에셋 메뉴의 두 줄이다: 하나를 골랐을 때만 Play, 재생 중일 때만 Stop.
TEST(HapticPreview_AssetMenuPlaysAndStops) {
    AssetEnv env;
    HapticScene scene(env);
    REQUIRE(scene.ready);
    HapticUi& menu = scene.ui;
    REQUIRE(editor::AddHapticPreviewMenus(menu.menus, menu.owner, scene.preview));

    const AssetId one[] = {scene.rumble};
    const AssetId both[] = {scene.rumble, scene.other};
    REQUIRE(menu.Fill(both));
    CHECK(!menu.play->IsEnabled() && !menu.stop->IsEnabled());
    REQUIRE(menu.Fill(one));
    CHECK(menu.play->IsEnabled() && !menu.stop->IsEnabled());

    scene.preview.Play(scene.rumble);
    REQUIRE(menu.Fill(both));
    CHECK(!menu.play->IsEnabled() && menu.stop->IsEnabled());
}

// 창의 툴바는 그 창의 에셋을 재생한다. 창이 없는 미리 보기에서는 두 단추가 꺼져 있다.
TEST(HapticPreview_ToolBarPlaysTheWindowAsset) {
    AssetEnv env;
    HapticScene scene(env);
    REQUIRE(scene.ready);
    HapticUi& menu = scene.ui;
    REQUIRE(editor::AddHapticPreviewMenus(menu.menus, menu.owner, scene.preview));

    auto bar = menu.ToolBarFor(scene.other);
    REQUIRE(bar && bar.Value()->BlockCount() == 2);
    const ui::ToolBarBlock* play = bar.Value()->BlockAt(0);
    const ui::ToolBarBlock* stop = bar.Value()->BlockAt(1);
    CHECK(play->label.SourcePattern() == "Play" && stop->label.SourcePattern() == "Stop");
    CHECK(play->canExecute.Execute() && !stop->canExecute.Execute());
    play->execute.Execute();
    CHECK(scene.preview.IsPlaying(scene.other) && stop->canExecute.Execute());
    stop->execute.Execute();
    CHECK(scene.preview.Playing().IsNull());

    auto empty = menu.ToolBarFor(AssetId{});
    REQUIRE(empty && empty.Value()->BlockCount() == 2);
    CHECK(!empty.Value()->BlockAt(0)->canExecute.Execute());
}

} // namespace haptic_preview_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
