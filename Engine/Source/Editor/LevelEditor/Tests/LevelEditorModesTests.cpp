#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../Private/Modes/LevelEditCommands.h"
#include "../Private/Modes/LevelEditorModes.h"
#include "../Private/Outliner/OutlinerActions.h"
#include "../Private/Outliner/OutlinerLevelTarget.h"
#include "../Private/Viewport/LevelViewportPanel.h"
#include "LevelEditorModeTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Error.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorViewport/Modes/EditorModeIds.h>
#include <EditorViewport/Modes/EditorModeListener.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Layout/Overlay.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 편집 모드 관리자를 셸과 레벨 세션에 잇는 몫과 편집 명령 시험이다(Docs/Design/RocksStrata/
// 51-EditorModes.ko.md STD330·STD333·STD336·STD337, 51.9절).
#if ROCKS_WITH_EDITOR_DATA

namespace level_editor_modes_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor_session_test;
using namespace rocks::level_viewport_test;

namespace {

struct UpdateCounter final : EditorModeListener {
    void OnUpdateRequested(EditorModeManager&) noexcept override {
        ++updates;
    }

    int32 updates = 0;
};

// 모드 하나와 편집 명령이다.
struct EditScene {
    explicit EditScene(Allocator& allocator) noexcept
        : owner(allocator), modes(allocator), script(allocator), set(allocator) {
    }

    ~EditScene() {
        token.Reset();
        modes.RemoveListener(updates);
    }

    bool Start() noexcept {
        ProvideModeServices(modes);
        auto registered = RegisterScriptedMode(modes, script, "A", 1);
        if (!registered || !modes.AddListener(updates)) {
            return false;
        }

        token = Move(registered.Value());
        edits.Initialize(
            {.owner = &owner,
             .modes = &modes,
             .tryout = &tryout,
             .isDraggingGizmo =
                 Delegate<bool()>::CreateLambda([this]() noexcept { return isDragging; }),
             .canDelete = Delegate<bool()>::CreateLambda([this]() noexcept { return canDelete; }),
             .deleteSelection = Delegate<void()>::CreateLambda([this]() noexcept { ++deletes; }),
             .canDuplicate =
                 Delegate<bool()>::CreateLambda([this]() noexcept { return canDuplicate; }),
             .duplicateSelection =
                 Delegate<void()>::CreateLambda([this]() noexcept { ++duplicates; })});
        return modes.Activate("A").IsOk() && script.Take("E");
    }

    ui::Overlay owner;
    EditorModeManager modes;
    ModeScript script;
    ui::CommandSet set;
    ViewportPanelTryout tryout;
    UpdateCounter updates;
    LevelEditCommands edits;
    EditorModeToken token;
    bool isDragging = false;
    bool canDelete = true;
    bool canDuplicate = true;
    int32 deletes = 0;
    int32 duplicates = 0;
};

constexpr EditorModeEdit AllEdits[] = {EditorModeEdit::Delete, EditorModeEdit::Cut,
                                       EditorModeEdit::Copy, EditorModeEdit::Paste,
                                       EditorModeEdit::Duplicate};

} // namespace

TEST(LevelEditorModes_EditCommandAnswers) {
    SystemAllocator allocator;
    EditScene scene(allocator);
    REQUIRE(scene.Start());

    // Skip: Delete와 Duplicate만 원래 동작이 있고 서로 섞이지 않는다.
    for (const EditorModeEdit edit : AllEdits) {
        CHECK(scene.edits.CanRun(edit) ==
              (edit == EditorModeEdit::Delete || edit == EditorModeEdit::Duplicate));
        scene.edits.Run(edit);
    }

    CHECK(scene.deletes == 1 && scene.duplicates == 1);
    scene.canDelete = false;
    CHECK(!scene.edits.CanRun(EditorModeEdit::Delete));
    CHECK(scene.edits.CanRun(EditorModeEdit::Duplicate));
    scene.edits.Run(EditorModeEdit::Delete);
    scene.edits.Run(EditorModeEdit::Duplicate);
    CHECK(scene.deletes == 1 && scene.duplicates == 2);
    scene.canDuplicate = false;
    CHECK(!scene.edits.CanRun(EditorModeEdit::Duplicate));
    scene.edits.Run(EditorModeEdit::Duplicate);
    CHECK(scene.duplicates == 2);
    scene.canDuplicate = true;
    CHECK(scene.script.Take(""));

    // Process: 다섯 모두 모드가 하고, 모드의 표시를 다시 본다.
    scene.script.editState = EditorModeEditState::Process;
    const int32 updates = scene.updates.updates;
    for (const EditorModeEdit edit : AllEdits) {
        CHECK(scene.edits.CanRun(edit));
        scene.edits.Run(edit);
    }

    CHECK(scene.script.Take("ZZZZZ"));
    CHECK(scene.script.editFrom == &scene.owner);
    CHECK(scene.deletes == 1);
    CHECK(scene.updates.updates == updates + 5);

    // Tryout 중과 gizmo를 끄는 중에는 모드도 편집하지 않는다.
    scene.tryout.inProgress = true;
    CHECK(!scene.edits.CanRun(EditorModeEdit::Delete));
    CHECK(!scene.edits.CanRun(EditorModeEdit::Duplicate));
    scene.edits.Run(EditorModeEdit::Delete);
    scene.edits.Run(EditorModeEdit::Duplicate);
    scene.tryout.inProgress = false;
    scene.isDragging = true;
    CHECK(!scene.edits.CanRun(EditorModeEdit::Copy));
    CHECK(!scene.edits.CanRun(EditorModeEdit::Duplicate));
    scene.edits.Run(EditorModeEdit::Copy);
    scene.edits.Run(EditorModeEdit::Duplicate);
    scene.isDragging = false;
    CHECK(scene.script.Take(""));

    // Halt: 고른 것이 있어도 지우거나 복제하지 않는다.
    scene.script.editState = EditorModeEditState::Halt;
    scene.canDelete = true;
    CHECK(!scene.edits.CanRun(EditorModeEdit::Delete));
    CHECK(!scene.edits.CanRun(EditorModeEdit::Duplicate));
    scene.edits.Run(EditorModeEdit::Delete);
    scene.edits.Run(EditorModeEdit::Duplicate);
    CHECK(scene.deletes == 1 && scene.duplicates == 2);

    // Selection에서는 원래 동작이다. gizmo를 끄는 동안은 역시 꺼진다.
    REQUIRE(scene.modes.Activate(SelectionModeId));
    CHECK(scene.edits.CanRun(EditorModeEdit::Delete));
    scene.isDragging = true;
    CHECK(!scene.edits.CanRun(EditorModeEdit::Delete));
    scene.isDragging = false;

    // Tryout 중에는 고른 것이 있어도 지우지 않는다.
    scene.tryout.inProgress = true;
    CHECK(!scene.edits.CanRun(EditorModeEdit::Delete));
    scene.edits.Run(EditorModeEdit::Delete);
    CHECK(scene.deletes == 1);
}

// 셋에 있는 명령만 잇고, 목록의 켜짐과 실행이 같은 답을 쓴다.
TEST(LevelEditorModes_EditCommandMap) {
    SystemAllocator allocator;
    EditScene scene(allocator);
    REQUIRE(scene.Start());
    EditorCommands commands(allocator);
    REQUIRE(scene.set.Add(GenericDeleteCommand, Invariant("Delete"), Invariant("Deletes"),
                          {.primary = {.key = input::Key::Delete}, .secondary = {}},
                          Invariant("Test")));
    REQUIRE(scene.set.Add(GenericCopyCommand, Invariant("Copy"), Invariant("Copies"),
                          {.primary = {.key = input::Key::C, .control = true}, .secondary = {}},
                          Invariant("Test")));
    ui::CommandList list(allocator, scene.set, commands.Bindings());
    REQUIRE(scene.edits.Map(list, scene.set));
    CHECK(list.IsEnabled(GenericDeleteCommand));
    CHECK(!list.IsEnabled(GenericCopyCommand));
    scene.script.editState = EditorModeEditState::Process;
    CHECK(list.IsEnabled(GenericCopyCommand));
    CHECK(list.Execute(GenericCopyCommand));
    CHECK(scene.script.Take("Z"));
}

// viewport 패널의 Delete 키도 같은 답을 쓴다.
TEST(LevelEditorModes_ViewportDeleteKey) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    ModeScript script(env.allocator);
    EditorModeManager modes(env.allocator);
    ProvideModeServices(modes);
    auto token = RegisterScriptedMode(modes, script, "A", 1);
    REQUIRE(token);
    REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
    const LevelViewportPanelArgs args{.views = &scene.views,
                                      .commands = &scene.commands,
                                      .tracker = &scene.tracker,
                                      .modes = &modes};
    auto panel = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator, *scene.levels,
                                                        shaper.Value(), args);
    REQUIRE(panel);
    REQUIRE(panel.Value()->Initialize());
    const auto pressDelete = [&panel]() noexcept {
        return panel.Value()
            ->OnKeyEvent(ui::KeyEvent{.input = input::InputEvent::KeyDown(input::Key::Delete),
                                      .chord = {.key = input::Key::Delete}})
            .IsHandled();
    };
    const OutlinerEditTarget target = MakeOutlinerLevelTarget(env.allocator, *scene.levels);
    const CommandResult placed =
        OutlinerActions::PlaceActor(target, scene.levels->Document()->Revision(),
                                    ObjectTypeIdOf<Actor>(), "Actor", Vec3d(), false);
    REQUIRE(placed.IsSuccess());
    REQUIRE(modes.Activate("A"));
    CHECK(script.Take("E"));

    World* world = scene.levels->GetWorld();
    script.editState = EditorModeEditState::Halt;
    CHECK(!pressDelete());
    script.editState = EditorModeEditState::Process;
    CHECK(pressDelete());
    CHECK(script.Take("Z"));
    CHECK(!world->IsPendingDestroy(placed.created));
    script.editState = EditorModeEditState::Skip;
    CHECK(pressDelete());
    CHECK(world->GetOwningActor(placed.created).IsNull() ||
          world->IsPendingDestroy(placed.created));

    panel.Value().Reset();
    token.Value().Reset();
    REQUIRE(scene.levels->Close(true));
}

// viewport 패널의 Ctrl+D는 고른 Actor를 복제하고, 모드가 막으면 아무것도 하지 않는다. 원래 것은
// 남는다.
TEST(LevelEditorModes_ViewportDuplicateKey) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    ModeScript script(env.allocator);
    EditorModeManager modes(env.allocator);
    ProvideModeServices(modes);
    auto token = RegisterScriptedMode(modes, script, "A", 1);
    REQUIRE(token);
    REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
    const LevelViewportPanelArgs args{.views = &scene.views,
                                      .commands = &scene.commands,
                                      .tracker = &scene.tracker,
                                      .modes = &modes};
    auto panel = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator, *scene.levels,
                                                        shaper.Value(), args);
    REQUIRE(panel);
    REQUIRE(panel.Value()->Initialize());
    const auto pressDuplicate = [&panel]() noexcept {
        return panel.Value()
            ->OnKeyEvent(ui::KeyEvent{.input = input::InputEvent::KeyDown(input::Key::D),
                                      .chord = {.key = input::Key::D, .control = true}})
            .IsHandled();
    };
    // 고른 것이 없으면 받지 않는다.
    CHECK(!pressDuplicate());
    const OutlinerEditTarget target = MakeOutlinerLevelTarget(env.allocator, *scene.levels);
    const CommandResult placed =
        OutlinerActions::PlaceActor(target, scene.levels->Document()->Revision(),
                                    ObjectTypeIdOf<Actor>(), "Actor", Vec3d(), false);
    REQUIRE(placed.IsSuccess());
    REQUIRE(modes.Activate("A"));
    CHECK(script.Take("E"));

    TransactionHistory& history = scene.levels->Document()->History();
    const usize before = history.UndoCount();
    script.editState = EditorModeEditState::Halt;
    CHECK(!pressDuplicate());
    script.editState = EditorModeEditState::Process;
    CHECK(pressDuplicate());
    CHECK(script.Take("Z"));
    CHECK(history.UndoCount() == before);
    script.editState = EditorModeEditState::Skip;
    CHECK(pressDuplicate());
    CHECK(history.UndoCount() == before + 1);
    World* world = scene.levels->GetWorld();
    CHECK(!world->IsPendingDestroy(placed.created) &&
          !world->GetOwningActor(placed.created).IsNull());
    const Span<const ObjectHandle> selected = scene.levels->Document()->Selection().Elements();
    REQUIRE(selected.Size() == 1);
    CHECK(selected[0] != placed.created && world->HasActor(selected[0]));

    panel.Value().Reset();
    token.Value().Reset();
    REQUIRE(scene.levels->Close(true));
}

// 셸이 붙기 전, 레벨이 없을 때, Tryout 중의 답과 레벨이 닫히거나 셸이 끝날 때다.
TEST(LevelEditorModes_FollowsShellAndLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
    auto area = SharedPtr<ui::DockManager>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    REQUIRE(area);
    MulticastDelegate<void()> tryoutChanged(env.allocator);
    ViewportPanelTryout tryout;
    tryout.changed = &tryoutChanged;
    PanelRegistry panels(
        env.allocator, *area.Value(), {},
        {.shaper = shaper.Value(), .levels = scene.levels.Get(), .tryout = &tryout});
    ShellExtensions extensions(env.allocator);
    EditorNotifications notifications;
    ModeScript script(env.allocator);
    UpdateCounter updates;
    LevelEditorModes modes(env.allocator);
    EditorModeManager& manager = modes.Manager();
    REQUIRE(manager.AddListener(updates));
    auto token = RegisterScriptedMode(manager, script, "A", 1);
    REQUIRE(token);
    REQUIRE(modes.Start(extensions, notifications));
    CHECK(modes.Start(extensions, notifications).Error() == ErrorCode::AlreadyExists);

    // 셸 재료가 없거나 레벨이 없으면 켜지 못한다.
    CHECK(manager.Block() == EditorModeBlock::NoLevel);
    CHECK(manager.Activate("A").Error() == ErrorCode::NotReady);
    extensions.Attach(panels);
    CHECK(manager.Activate("A").Error() == ErrorCode::NotReady);

    // 레벨을 열면 켤 수 있다. 그것을 알린다.
    int32 before = updates.updates;
    REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
    CHECK(updates.updates > before);
    CHECK(manager.CanEdit());
    REQUIRE(manager.Activate("A"));
    CHECK(script.Take("E"));

    // Tryout이 시작되고 끝날 때 알린다.
    before = updates.updates;
    tryout.inProgress = true;
    tryoutChanged.Broadcast();
    CHECK(updates.updates == before + 1);
    CHECK(manager.Block() == EditorModeBlock::Tryout);
    tryout.inProgress = false;
    CHECK(manager.CanEdit());

    // 레벨을 닫으면 앞 World가 살아 있을 때 모드가 끝난다.
    REQUIRE(scene.levels->Close(true));
    CHECK(script.Take("X"));
    CHECK(manager.ActiveId() == SelectionModeId);
    CHECK(manager.Block() == EditorModeBlock::NoLevel);

    // 셸 실행이 끝나도 모드가 끝나고 세션을 더 듣지 않는다.
    REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
    REQUIRE(manager.Activate("A"));
    extensions.Detach();
    CHECK(script.Take("EX"));
    CHECK(manager.Activate("A").Error() == ErrorCode::NotReady);
    before = updates.updates;
    REQUIRE(scene.levels->Close(true));
    tryoutChanged.Broadcast();
    CHECK(updates.updates == before);

    // 등록을 놓은 뒤 멈춘다. 두 번 멈춰도 된다.
    token.Value().Reset();
    modes.Stop();
    modes.Stop();
    manager.RemoveListener(updates);
}

// 새로 고르려는 것만 활성 모드에 묻는다(STD337). 컴포넌트는 주인 Actor로 묻는다.
TEST(LevelEditorModes_SelectionAsksMode) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
    auto area = SharedPtr<ui::DockManager>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    REQUIRE(area);
    PanelRegistry panels(env.allocator, *area.Value(), {},
                         {.shaper = shaper.Value(), .levels = scene.levels.Get()});
    ShellExtensions extensions(env.allocator);
    EditorNotifications notifications;
    ModeScript script(env.allocator);
    LevelEditorModes modes(env.allocator);
    auto token = RegisterScriptedMode(modes.Manager(), script, "A", 1);
    REQUIRE(token);
    REQUIRE(modes.Start(extensions, notifications));
    extensions.Attach(panels);
    REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
    WorldDocument& document = *scene.levels->Document();
    const OutlinerEditTarget target = MakeOutlinerLevelTarget(env.allocator, *scene.levels);
    const CommandResult actor = OutlinerActions::PlaceActor(
        target, document.Revision(), ObjectTypeIdOf<Actor>(), "Actor", Vec3d(), false);
    REQUIRE(actor.IsSuccess());
    CommandHeader header;
    header.document = document.Id();
    const CommandResult part = scene.levels->StructureCommands().AddComponent(
        header, actor.created, ObjectTypeIdOf<SceneComponent>());
    REQUIRE(part.IsSuccess());
    REQUIRE(OutlinerActions::Select(target, {}).IsSuccess());

    REQUIRE(modes.Manager().Activate("A"));
    script.allowsSelection = false;
    const ObjectHandle actorOnly[] = {actor.created};
    (void)OutlinerActions::Select(target, actorOnly);
    CHECK(script.asked == actor.created);
    CHECK(document.Selection().Elements().Size() == 0);
    script.asked = {};
    const ObjectHandle partOnly[] = {part.created};
    (void)OutlinerActions::Select(target, partOnly);
    CHECK(script.asked == actor.created);
    CHECK(document.Selection().Elements().Size() == 0);

    script.allowsSelection = true;
    REQUIRE(OutlinerActions::Select(target, actorOnly).IsSuccess());
    CHECK(document.Selection().Elements().Size() == 1);

    // Selection이면 묻지 않는다.
    REQUIRE(modes.Manager().Activate(SelectionModeId));
    script.asked = {};
    REQUIRE(OutlinerActions::Select(target, {}).IsSuccess());
    REQUIRE(OutlinerActions::Select(target, actorOnly).IsSuccess());
    CHECK(script.asked.IsNull());

    token.Value().Reset();
    modes.Stop();
    extensions.Detach();
    REQUIRE(scene.levels->Close(true));
}

} // namespace level_editor_modes_tests_file

#endif
