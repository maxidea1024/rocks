// 지형 편집 모드 시험이다(Docs/Design/Terrain 7.9.8절 — 에디터 데이터 빌드): 켜기와 끄기, 누름을
// 받는 규칙, 대상 지형 따라가기, 막힌 까닭, 붓, Esc와 누름 상실, 명령, 선택과 편집 명령의 답.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../EditorBackend/Tests/PlacedPrefabTestSupport.h"

#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/ActorDuplicate.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSessionListener.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/CommandSetToken.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/Modes/EditorModeCall.h>
#include <EditorViewport/Modes/EditorModeDesc.h>
#include <EditorViewport/Modes/EditorModeListener.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Thread.h>
#include <Terrain/TerrainSettings.generated.h>
#include <Terrain/TerrainSettings.h>
#include <TerrainEditor/Tools/TerrainEditorUserSettings.generated.h>
#include <TerrainEditor/Tools/TerrainEditorUserSettings.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Files/TerrainImportSizing.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Overlay.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>

#include "../Private/Mode/TerrainEditCommands.h"
#include "../Private/Mode/TerrainEditMode.h"
#include "TerrainEditModeTestSupport.h"
#include "TerrainImportTestFolder.h"

namespace rocks::test::terrain_editor::edit_mode_tests_file {

using namespace edit_mode_support;

TEST(TerrainEditMode_StrokeThroughInput) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env));
    TerrainEditMode& mode = *scene.Mode();
    CHECK(mode.Tool() == TerrainToolKind::Select);
    CHECK(mode.TerrainGuid() == scene.tools.guid);
    CHECK(mode.Block() == TerrainEditBlock::None);
    REQUIRE(scene.Settle());

    // 끄는 자리는 모였다가 Tick이 적용한다. 놓으면 남은 자리까지 적용한다.
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    CHECK(scene.tools.IsSelected(IntVec2(0, 0)));
    scene.Drag(scene.At(IntVec2(1, 0)));
    CHECK(mode.NeedsTick());
    CHECK(!scene.tools.IsSelected(IntVec2(1, 0)));
    REQUIRE(scene.Settle());
    CHECK(scene.tools.IsSelected(IntVec2(1, 0)));
    scene.Release(scene.At(IntVec2(2, 0)));
    CHECK(scene.tools.Selection().ComponentCount() == 3);
    CHECK(scene.tools.setup.History().UndoCount() == 1);
    CHECK(scene.tools.setup.History().NextUndoTitle() == StringView("Terrain Editing: Select"));

    // 지형 밖의 누름은 먹고 아무 일도 하지 않는다.
    REQUIRE(scene.Press(scene.At(IntVec2(0, 5))));
    scene.Drag(scene.At(IntVec2(0, 0)));
    scene.Release(scene.At(IntVec2(0, 0)));
    CHECK(scene.tools.Selection().ComponentCount() == 3);
    // 할 일이 끝나면 프레임을 요구하지 않는다.
    REQUIRE(scene.Settle());
    CHECK(scene.tools.setup.EditorErrors() == 0 && scene.tools.setup.EditorWarnings() == 0);
}

// 고른 component를 Inspector에 보여 달라고 한다. 누름 하나에 한 번이고, undo도 따른다.
TEST(TerrainEditMode_InspectsSelectedComponents) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Settle());
    editor::EditorLevelSession& levels = *scene.tools.setup.level.levels;
    InspectRequests requests(env.allocator);
    REQUIRE(levels.AddListener(requests));

    // 끄는 동안은 보내지 않는다.
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.Drag(scene.At(IntVec2(1, 0)));
    REQUIRE(scene.Settle());
    CHECK(requests.count == 0);
    scene.Release(scene.At(IntVec2(1, 0)));
    CHECK(requests.count == 1);
    const ObjectHandle left = scene.tools.Component(IntVec2(0, 0));
    const ObjectHandle right = scene.tools.Component(IntVec2(1, 0));
    const ObjectHandle both[] = {left, right};
    CHECK(requests.Has(both));
    // 같은 것을 다시 보내지 않는다. 레벨 선택은 그대로다.
    REQUIRE(scene.Settle());
    CHECK(requests.count == 1);
    CHECK(levels.Document()->Selection().Elements().IsEmpty());

    editor::TransactionHistory& history = scene.tools.setup.History();
    REQUIRE(history.Undo());
    REQUIRE(scene.Settle());
    CHECK(requests.count == 2);
    CHECK(requests.Has({}));
    REQUIRE(history.Redo());
    REQUIRE(scene.Settle());
    CHECK(requests.count == 3);
    CHECK(requests.Has(both));

    // Delete는 고른 것을 모두 지운다. 보일 것이 없다.
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Delete));
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.Release(scene.At(IntVec2(0, 0)));
    REQUIRE(scene.Settle());
    CHECK(requests.count == 4);
    CHECK(requests.Has({}));

    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Select));
    REQUIRE(scene.Press(scene.At(IntVec2(1, 1))));
    scene.Release(scene.At(IntVec2(1, 1)));
    CHECK(requests.count == 5);
    scene.Mode()->ClearComponentSelection();
    CHECK(requests.count == 6);
    CHECK(requests.Has({}));
    REQUIRE(scene.Settle());
    CHECK(requests.count == 6);

    // 모드를 끝내면 거둔다. 고른 채로 다시 켜도 보내지 않는다.
    REQUIRE(scene.Press(scene.At(IntVec2(1, 1))));
    scene.Release(scene.At(IntVec2(1, 1)));
    CHECK(requests.count == 7);
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(requests.count == 8);
    CHECK(requests.Has({}));
    REQUIRE(scene.modes.Activate(TerrainEditMode::Id));
    REQUIRE(scene.Settle());
    CHECK(requests.count == 8);

    // 지형 밖을 누른 것은 고른 것이 아니다.
    REQUIRE(scene.Press(scene.At(IntVec2(0, 5))));
    scene.Release(scene.At(IntVec2(0, 5)));
    CHECK(requests.count == 8);
    levels.RemoveListener(requests);
}

// 대상 지형을 바꾸면 앞 지형의 component를 거둔다. 옮긴 지형에 이미 고른 것은 보내지 않는다.
TEST(TerrainEditMode_InspectFollowsTerrain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Settle());
    TerrainEditMode& mode = *scene.Mode();
    const Guid first = mode.TerrainGuid();
    const Guid second = scene.tools.AddTerrain();
    REQUIRE(!(second == Guid{}));
    REQUIRE(scene.Settle());
    editor::EditorLevelSession& levels = *scene.tools.setup.level.levels;
    InspectRequests requests(env.allocator);
    REQUIRE(levels.AddListener(requests));

    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.Release(scene.At(IntVec2(0, 0)));
    CHECK(requests.count == 1);
    REQUIRE(mode.SetTerrain(second));
    CHECK(requests.count == 2);
    CHECK(requests.Has({}));
    REQUIRE(mode.SetTerrain(first));
    REQUIRE(scene.Settle());
    CHECK(mode.SelectedComponentCount() == 1);
    CHECK(requests.count == 2);
    // 보이지 않는 것을 풀 때는 거둘 것이 없다.
    mode.ClearComponentSelection();
    CHECK(requests.count == 2);

    // 옮기고 나서 끝내면 이미 거두었다.
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.Release(scene.At(IntVec2(0, 0)));
    CHECK(requests.count == 3);
    REQUIRE(mode.SetTerrain(second));
    CHECK(requests.count == 4);
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(requests.count == 4);
    CHECK(requests.Has({}));
    levels.RemoveListener(requests);
}

TEST(TerrainEditMode_PressesItPassesOn) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env));

    EditorViewportPointer right = scene.At(IntVec2(0, 0));
    right.button = EditorViewportButton::Right;
    CHECK(!scene.Press(right));
    EditorViewportPointer orbit = scene.At(IntVec2(0, 0));
    orbit.modifiers.alt = true;
    CHECK(!scene.Press(orbit));
    // 기본 규칙은 Ctrl을 보지 않는다.
    EditorViewportPointer control = scene.At(IntVec2(0, 0));
    control.modifiers.control = true;
    REQUIRE(scene.Press(control));
    scene.Release(control);

    // Tryout 동안은 넘긴다.
    scene.block = EditorModeBlock::Tryout;
    CHECK(scene.Mode()->Block() == TerrainEditBlock::Tryout);
    CHECK(!scene.Press(scene.At(IntVec2(1, 0))));
    CHECK(scene.Mode()->GizmoTarget() == nullptr);
    CHECK(scene.blocks.IsEmpty());
}

TEST(TerrainEditMode_BlockDuringDragEndsStroke) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.block = EditorModeBlock::Tryout;
    scene.Drag(scene.At(IntVec2(2, 0)));
    CHECK(!scene.tools.setup.History().IsOpen());
    scene.block = EditorModeBlock::None;
    // 뗄 때까지의 입력은 버린다.
    scene.Drag(scene.At(IntVec2(1, 0)));
    scene.Release(scene.At(IntVec2(1, 0)));
    CHECK(scene.tools.Selection().ComponentCount() == 1);
}

TEST(TerrainEditMode_TryoutCancelsStroke) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Settle());
    TransactionHistory& history = scene.tools.setup.History();
    const TerrainToolKind kinds[] = {TerrainToolKind::Select, TerrainToolKind::Add};
    const IntVec2 starts[] = {IntVec2(0, 0), IntVec2(3, 0)};
    for (usize index = 0; index < 2; ++index) {
        REQUIRE(scene.Mode()->SetTool(kinds[index]));
        REQUIRE(scene.Press(scene.At(starts[index])));
        scene.Drag(scene.At(starts[index] + IntVec2(0, 1)));
        REQUIRE(history.IsOpen());

        // 셸은 Tryout을 시작하면서 열린 Transaction을 취소한다. 포인터가 멈춰 있어도 끝난다.
        scene.block = EditorModeBlock::Tryout;
        REQUIRE(history.Cancel(history.OpenId()));
        CHECK(scene.Mode()->NeedsTick());
        REQUIRE(scene.Settle());
        CHECK(scene.tools.Selection().ComponentCount() == 0);
        CHECK(scene.tools.ComponentCount() == ToolSceneCount);
        CHECK(!history.IsOpen() && history.UndoCount() == 0);
        scene.Drag(scene.At(IntVec2(1, 0)));
        scene.Release(scene.At(IntVec2(1, 0)));
        scene.block = EditorModeBlock::None;
        CHECK(scene.tools.Selection().ComponentCount() == 0);
        REQUIRE(scene.Settle());
    }

    CHECK(scene.tools.setup.EditorErrors() == 0 && scene.tools.setup.EditorWarnings() == 0);
}

TEST(TerrainEditMode_SettingsHistoryIsSeparate) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Settle());
    TransactionHistory& level = scene.tools.setup.History();
    TransactionHistory& settings = scene.Mode()->Settings().History();
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    REQUIRE(level.IsOpen());

    // 두 기록부는 id를 따로 센다. 설정의 빈 편집이 같은 id로 끝나도 레벨의 누름은 그대로다.
    uint64 id = 0;
    while (id < level.OpenId()) {
        editor::TransactionScope empty(settings, "Empty");
        REQUIRE(empty.IsOpen());
        id = settings.OpenId();
    }

    REQUIRE(id == level.OpenId());
    REQUIRE(scene.Settle());
    REQUIRE(level.IsOpen());
    scene.Release(scene.At(IntVec2(1, 0)));
    CHECK(scene.tools.Selection().ComponentCount() == 2);
    CHECK(!level.IsOpen() && level.UndoCount() == 1);

    // 끝에 닿은 붓 크기는 편집을 만들지 않는다.
    scene.Mode()->StepBrushSize(-1);
    editor::TransactionScope next(settings, "Next");
    CHECK(settings.OpenId() == id + 1);
}

TEST(TerrainEditMode_KeepsOnlyTerrainSelected) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env));
    World& world = scene.tools.setup.GetWorld();
    const Guid second = scene.tools.AddTerrain();
    REQUIRE(!(second == Guid{}));
    ObjectHandle other{};
    {
        auto scope = scene.tools.setup.History().BeginUnrecorded();
        REQUIRE(scope);
        auto spawned = world.SpawnActor<Actor>();
        REQUIRE(spawned);
        other = spawned.Value();
    }

    // 지형을 놓아 수정된 레벨을 저장해, 아래의 선택이 레벨을 바꾸지 않는지 본다.
    REQUIRE(scene.tools.setup.level.SaveSettled() && !scene.tools.setup.LevelDirty());
    const ObjectHandle terrain = PartsInfo(world, second)->Owner();
    const auto selection = [&]() noexcept {
        return scene.tools.setup.level.levels->Document()->Selection().Elements();
    };
    const auto select = [&](Span<const ObjectHandle> actors) noexcept {
        return scene.tools.setup.level.levels->Document()
            ->Selection()
            .Apply({.mode = editor::SelectionMode::Replace, .handles = actors})
            .IsOk();
    };

    // 고른 지형이 대상이 되고 다른 Actor는 풀린다(Delete가 그 Actor를 지우지 않게).
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    const ObjectHandle both[] = {terrain, other};
    REQUIRE(select(both));
    REQUIRE(scene.modes.Activate(TerrainEditMode::Id));
    REQUIRE(selection().Size() == 1);
    CHECK(selection()[0] == terrain);
    CHECK(scene.Mode()->TerrainGuid() == second);

    // 끝내면 비운다.
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(selection().IsEmpty());
    const ObjectHandle only[] = {other};
    REQUIRE(select(only));
    REQUIRE(scene.modes.Activate(TerrainEditMode::Id));
    CHECK(selection().IsEmpty());
    CHECK(scene.tools.setup.History().UndoCount() == 0 && !scene.tools.setup.LevelDirty());
}

TEST(TerrainEditMode_ControlRule) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    ObjectRegistry objects(env.allocator, env.types, ContextId{ModeTestCommandDomain, 2}, {});
    {
        config::ConfigContext settings(env.allocator, objects,
                                       {.mode = config::ConfigMode::Standard});
        scene.services.settings = &settings;
        REQUIRE(scene.tools.Start(env));
        REQUIRE(settings.Initialize());
        REQUIRE(settings.RegisterSettings<TerrainSettings>());
        REQUIRE(settings.RegisterSettings<TerrainEditorUserSettings>());
        REQUIRE(settings.Sync());
        REQUIRE(scene.MakeView(env.allocator) && scene.MakeCommands() && scene.RegisterMode());
        REQUIRE(scene.modes.Activate(TerrainEditMode::Id));

        const auto presses = [&](bool control) noexcept {
            EditorViewportPointer pointer = scene.At(IntVec2(0, 0));
            pointer.modifiers.control = control;
            const bool isTaken = scene.Press(pointer);
            if (isTaken) {
                scene.Release(pointer);
            }

            return isTaken;
        };
        const auto rule = [&](StringView name) noexcept {
            return settings
                       .AddAssignment(config::ConfigLayer::User, config::UserChangeTag,
                                      "Editor.TerrainEditor.terrainEditorControlType", name)
                       .IsOk() &&
                   settings.Sync().IsOk();
        };
        CHECK(presses(false) && presses(true));
        REQUIRE(rule("RequireCtrl"));
        CHECK(!presses(false) && presses(true));
        REQUIRE(rule("RequireNoCtrl"));
        CHECK(presses(false) && !presses(true));
        REQUIRE(scene.modes.Activate(editor::SelectionModeId));
        scene.services.settings = nullptr;
    }

    CHECK(objects.Shutdown(objects.OwnerAccess()));
}

TEST(TerrainEditMode_BrushAndHoles) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env));
    TerrainEditMode& mode = *scene.Mode();

    // 세 칸 붓은 덮은 칸을 한꺼번에 고르고, 고른 칸에서 다시 누르면 한꺼번에 뺀다.
    REQUIRE(mode.Settings().SetBrushComponentSize(3));
    REQUIRE(scene.Press(scene.At(IntVec2(1, 0))));
    scene.Release(scene.At(IntVec2(1, 0)));
    CHECK(scene.tools.Selection().ComponentCount() == ToolSceneCount);
    REQUIRE(scene.Press(scene.At(IntVec2(1, 0))));
    scene.Release(scene.At(IntVec2(1, 0)));
    CHECK(scene.tools.Selection().ComponentCount() == 0);
    REQUIRE(mode.Settings().SetBrushComponentSize(1));

    // 구멍 난 칸 위를 지나도 이어진 칸만 고른다.
    REQUIRE(mode.SetTool(TerrainToolKind::Delete));
    REQUIRE(scene.Press(scene.At(IntVec2(1, 0))));
    scene.Release(scene.At(IntVec2(1, 0)));
    REQUIRE(scene.tools.ComponentCount() == ToolSceneCount - 1);
    REQUIRE(mode.SetTool(TerrainToolKind::Select));
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.Drag(scene.At(IntVec2(1, 0)));
    scene.Drag(scene.At(IntVec2(2, 0)));
    scene.Release(scene.At(IntVec2(2, 0)));
    CHECK(scene.tools.Selection().ComponentCount() == 2);

    // 고른 것이 있으면 그것만 지우고, 이어서 끌어도 더 지우지 않는다.
    REQUIRE(mode.SetTool(TerrainToolKind::Delete));
    REQUIRE(scene.Press(scene.At(IntVec2(0, 1))));
    scene.Drag(scene.At(IntVec2(2, 1)));
    scene.Release(scene.At(IntVec2(2, 1)));
    CHECK(scene.tools.ComponentCount() == ToolSceneCount - 3);
    REQUIRE(scene.Settle());
}

TEST(TerrainEditMode_ImportFileFitsSizing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env));
    // 새 지형의 크기는 New 도구에서만 파일에 맞춘다.
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::New) && scene.Settle());
    import_support::ImportTestFolder folder;
    constexpr int32 Side = 190;
    REQUIRE(folder.created && folder.Write("Peak.r16", Side * Side * sizeof(uint16)));
    TerrainEditMode& mode = *scene.Mode();
    TransactionHistory& history = mode.Settings().History();
    struct State {
        bool isPeak = false;
        bool isEmpty = false;
        bool flipY = false;
        TerrainSizing sizing;
    };
    const auto state = [&]() noexcept {
        State found;
        auto borrow = mode.Settings().Read();
        CHECK(borrow);
        if (borrow) {
            if (auto settings = borrow.Value().Get()) {
                const StringView file = settings.Value()->heightmapFile.View();
                found = {.isPeak = file == folder.Path("Peak.r16"),
                         .isEmpty = file.IsEmpty(),
                         .flipY = settings.Value()->flipYAxis,
                         .sizing = settings.Value()->Sizing()};
            }
        }

        return found;
    };
    const auto isSame = [](const TerrainSizing& left, const TerrainSizing& right) noexcept {
        return left.subsectionSizeQuads == right.subsectionSizeQuads &&
               left.numSubsections == right.numSubsections &&
               left.componentCountX == right.componentCountX &&
               left.componentCountY == right.componentCountY;
    };
    const TerrainSizing before = state().sizing;
    const TerrainSizing fitted =
        TerrainImportSizing::Choose({.width = Side, .height = Side}, before);
    REQUIRE(!isSame(before, fitted));

    // 읽는 동안은 설정이 그대로이고, 끝나면 파일과 크기가 undo 하나로 바뀐다.
    mode.ChooseImportFile(folder.Path("Peak.r16"), true);
    CHECK(mode.IsReadingImport() && mode.NeedsTick() && mode.ImportReading() == nullptr);
    CHECK(state().isEmpty && history.UndoCount() == 0);
    scene.FinishImport();
    CHECK(state().isPeak && state().flipY && isSame(state().sizing, fitted));
    CHECK(history.UndoCount() == 1);
    REQUIRE(mode.ImportReading() != nullptr);
    CHECK((mode.ImportReading()->image.size == TerrainFileSize{.width = Side, .height = Side}));

    // undo는 읽은 것을 버리고 redo는 다시 읽는다. 둘 다 기록을 늘리지 않는다.
    REQUIRE(history.Undo());
    scene.FinishImport();
    CHECK(state().isEmpty && isSame(state().sizing, before) && mode.ImportReading() == nullptr);
    REQUIRE(history.Redo());
    scene.FinishImport();
    CHECK(state().isPeak && isSame(state().sizing, fitted));
    REQUIRE(mode.ImportReading() != nullptr);
    CHECK(mode.ImportReading()->image.values.Size() == static_cast<usize>(Side) * Side);
    CHECK(history.UndoCount() == 1);

    // 읽지 못한 파일은 경로만 바뀌고 까닭이 남는다.
    mode.ChooseImportFile(folder.Path("Missing.r16"), false);
    scene.FinishImport();
    CHECK(!state().isPeak && !state().isEmpty && isSame(state().sizing, fitted));
    REQUIRE(mode.ImportReading() != nullptr);
    CHECK(mode.ImportReading()->report.IsError());
    CHECK(history.UndoCount() == 2);

    // 비우면 바로 지워진다.
    mode.ChooseImportFile("", false);
    CHECK(!mode.IsReadingImport() && state().isEmpty && history.UndoCount() == 3);
    scene.FinishImport();
    CHECK(mode.ImportReading() == nullptr);

    // 읽는 도중에 모드를 끝내면 버린다.
    mode.ChooseImportFile(folder.Path("Peak.r16"), false);
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    REQUIRE(scene.modes.Activate(TerrainEditMode::Id));
    CHECK(!scene.Mode()->IsReadingImport() && scene.Mode()->ImportReading() == nullptr);
    REQUIRE(scene.Settle());
}

TEST(TerrainEditMode_ImportWaitsForDrag) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env, false));
    REQUIRE(scene.Settle());
    import_support::ImportTestFolder folder;
    constexpr int32 Side = 190;
    REQUIRE(folder.created && folder.Write("Peak.r16", Side * Side * sizeof(uint16)));
    TerrainEditMode& mode = *scene.Mode();
    TransactionHistory& history = mode.Settings().History();
    const auto sizing = [&]() noexcept {
        auto borrow = mode.Settings().Read();
        CHECK(borrow);
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        return settings ? settings.Value()->Sizing() : TerrainSizing{};
    };
    const TerrainSizing before = sizing();
    const TerrainSizing fitted =
        TerrainImportSizing::Choose({.width = Side, .height = Side}, before);
    REQUIRE(before.componentCountX != fitted.componentCountX);

    // 이동 gizmo를 끄는 동안에는 읽기가 끝나도 받지 않는다.
    editor::EditorViewportGizmoTarget* gizmo = mode.GizmoTarget();
    REQUIRE(gizmo != nullptr);
    REQUIRE(gizmo->Begin(editor::EditorViewportGizmoPart::TranslateX, {}));
    mode.ChooseImportFile(folder.Path("Peak.r16"), false);
    constexpr int32 DragFrames = 4;
    for (int32 frame = 1; frame <= DragFrames; ++frame) {
        {
            EditorModeCall call(scene.modes);
            call.Mode()->Tick(*scene.view, 0.0);
        }

        CHECK(mode.IsReadingImport() && mode.NeedsTick());
        editor::EditorViewportGizmoDelta delta;
        delta.translation = Vec3d(100.0 * frame, 0.0, 0.0);
        REQUIRE(gizmo->Apply(delta));
        CHECK(sizing().componentCountX == before.componentCountX);
    }

    // 놓은 뒤에 받아 undo가 따로 남는다.
    gizmo->End();
    CHECK(history.UndoCount() == 1);
    scene.FinishImport();
    CHECK(sizing().componentCountX == fitted.componentCountX);
    CHECK(sizing().subsectionSizeQuads == fitted.subsectionSizeQuads);
    CHECK(history.UndoCount() == 2);
    CHECK(scene.tools.setup.EditorErrors() == 0 && scene.tools.setup.EditorWarnings() == 0);
}

TEST(TerrainEditMode_HoverBelongsToOneView) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Add));
    REQUIRE(scene.Settle());
    auto second = SharedPtr<EditorViewportView>::TryMake(env.allocator, env.allocator, nullptr,
                                                         editor::EditorViewportType::Front);
    REQUIRE(second);
    REQUIRE(scene.host->TryAddChild(second.Value()));
    scene.app.BeginFrame();
    REQUIRE(scene.app.UpdatePaintCache(ui::Geometry::Root(ModeTestViewport, {}), 1));

    // 다른 viewport가 같은 픽셀로 그려도 붓을 다시 찾지 않는다. 그래서 편집기가 쉴 수 있다.
    scene.Hover(scene.At(IntVec2(3, 0)));
    for (EditorViewportView* view : {second.Value().Get(), scene.view.Get()}) {
        editor::SceneViewElements elements(env.allocator);
        REQUIRE(scene.Mode()->AppendElements(*view, elements));
        CHECK(!elements.IsEmpty());
        CHECK(!scene.Mode()->NeedsTick());
    }

    // 지금 viewport가 다른 쪽이어도 붓은 포인터가 있는 자리에 남는다.
    REQUIRE(scene.Mode()->Settings().SetBrushComponentSize(2));
    REQUIRE(scene.Mode()->NeedsTick());
    {
        EditorModeCall call(scene.modes);
        call.Mode()->Tick(*second.Value(), 0.0);
    }

    editor::SceneViewElements kept(env.allocator);
    REQUIRE(scene.Mode()->AppendElements(*scene.view, kept));
    CHECK(!kept.IsEmpty() && !scene.Mode()->NeedsTick());

    // viewport 밖에서 놓으면 붓이 사라진다.
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Select));
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    EditorViewportPointer outside = scene.At(IntVec2(0, 0));
    outside.pixel = Vec2d(-1.0, outside.pixel.y);
    scene.Release(outside);
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Add));
    REQUIRE(scene.Settle());
    editor::SceneViewElements gone(env.allocator);
    REQUIRE(scene.Mode()->AppendElements(*scene.view, gone));
    CHECK(gone.IsEmpty());
}

TEST(TerrainEditMode_EscapeAndLostPress) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Add));
    const editor::EditorViewportKey escape{.key = input::Key::Escape, .down = true};
    CHECK(!scene.Mode()->OnKey(*scene.view, escape));

    REQUIRE(scene.Press(scene.At(IntVec2(3, 0))));
    CHECK(scene.tools.ComponentCount() == ToolSceneCount + 1);
    CHECK(scene.Mode()->OnKey(*scene.view, escape));
    CHECK(scene.tools.ComponentCount() == ToolSceneCount);
    scene.Drag(scene.At(IntVec2(3, 1)));
    scene.Release(scene.At(IntVec2(3, 1)));
    CHECK(scene.tools.ComponentCount() == ToolSceneCount);
    CHECK(scene.tools.setup.History().UndoCount() == 0);

    // 누름을 잃으면 모인 자리까지 확정한다.
    REQUIRE(scene.Press(scene.At(IntVec2(3, 0))));
    scene.Drag(scene.At(IntVec2(3, 1)));
    {
        EditorModeCall call(scene.modes);
        call.Mode()->OnPressLost(*scene.view);
    }

    CHECK(scene.tools.ComponentCount() == ToolSceneCount + 2);
    CHECK(scene.tools.setup.History().UndoCount() == 1);
}

TEST(TerrainEditMode_BrushFollowsPointer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Add));
    REQUIRE(scene.Settle());

    const auto outlines = [&]() noexcept {
        editor::SceneViewElements elements(env.allocator);
        CHECK(scene.Mode()->AppendElements(*scene.view, elements));
        return !elements.IsEmpty();
    };
    CHECK(!outlines());
    scene.Hover(scene.At(IntVec2(3, 0)));
    CHECK(outlines());
    scene.Hover({});
    CHECK(!outlines());

    // 카메라를 끄는 동안은 붓이 없다.
    scene.Hover(scene.At(IntVec2(3, 0)));
    EditorViewportPointer right = scene.At(IntVec2(3, 0));
    right.button = EditorViewportButton::Right;
    CHECK(!scene.Press(right));
    CHECK(!outlines());

    // 누르지 않고 카메라가 움직이면 다시 찾으라고 알린다.
    scene.Hover(scene.At(IntVec2(3, 0)));
    CHECK(outlines() && !scene.Mode()->NeedsTick());
    REQUIRE(scene.SetZoom(1000.0 * ModeTestUnitsPerPixel));
    const int32 updates = scene.updates.updates;
    (void)outlines();
    CHECK(scene.updates.updates > updates);
    REQUIRE(scene.Settle());
    CHECK(!outlines());
}

TEST(TerrainEditMode_TargetFollowsWorld) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env, false));
    TerrainEditMode& mode = *scene.Mode();

    // 지형이 없으면 New뿐이다.
    CHECK(mode.Tool() == TerrainToolKind::New);
    CHECK(mode.TerrainGuid() == Guid{});
    CHECK(!mode.SetTool(TerrainToolKind::Select));
    CHECK(mode.GizmoTarget() != nullptr);
    CHECK(!mode.SetTerrain(Guid{1, 2}));

    // 지형을 만들면 그 지형의 Select가 되고, 되돌리면 New로 돌아온다.
    TransactionHistory& history = scene.tools.setup.History();
    World& world = scene.tools.setup.GetWorld();
    ObjectHandle owner{};
    {
        editor::TransactionScope scope(history, "Create Terrain");
        REQUIRE(scope.IsOpen());
        TerrainEditorChangeSink sink(history, world);
        REQUIRE(sink.BeginOperation());
        auto created = CreateTerrain(world, PartsParams(2, 2), {}, sink);
        sink.EndOperation();
        REQUIRE(created);
        owner = created.Value();
    }

    REQUIRE(scene.Settle());
    CHECK(mode.Tool() == TerrainToolKind::Select);
    const Guid first = mode.TerrainGuid();
    CHECK(!(first == Guid{}));
    CHECK(mode.AllowsSelection(owner));
    REQUIRE(history.Undo());
    REQUIRE(scene.Settle());
    CHECK(mode.Tool() == TerrainToolKind::New && mode.TerrainGuid() == Guid{});
    REQUIRE(history.Redo());
    REQUIRE(scene.Settle());
    CHECK(mode.Tool() == TerrainToolKind::Select && mode.TerrainGuid() == first);

    // 다른 지형 Actor를 고르면 대상이 바뀐다. 선택을 비워도 그대로다.
    const Guid second = scene.tools.AddTerrain();
    REQUIRE(!(second == Guid{}));
    REQUIRE(scene.Settle());
    CHECK(mode.TerrainGuid() == first);
    const ObjectHandle other[] = {PartsInfo(world, second)->Owner()};
    REQUIRE(scene.Select(other));
    CHECK(mode.TerrainGuid() == second);
    REQUIRE(scene.Select({}));
    CHECK(mode.TerrainGuid() == second);
    REQUIRE(mode.SetTerrain(first));
    CHECK(mode.TerrainGuid() == first);
}

// 복제한 지형을 고르면 대상이 된다. New 도구가 켜져 있으면 새로 만든 지형처럼 바로 대상이 된다.
TEST(TerrainEditMode_TargetFollowsDuplicate) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env) && scene.Settle());
    TerrainEditMode& mode = *scene.Mode();
    World& world = scene.tools.setup.GetWorld();
    TransactionHistory& history = scene.tools.setup.History();
    const Guid first = mode.TerrainGuid();
    REQUIRE(PartsInfo(world, first) != nullptr);
    const ObjectHandle sources[] = {PartsInfo(world, first)->Owner()};
    ObjectHandle copies[1];
    const auto duplicate = [&]() noexcept {
        editor::TransactionScope scope(history, "Duplicate Terrain");
        return editor::DuplicateActorsRecorded(history, world, sources,
                                               {.offset = Vec3d(0.0, 100000.0, 0.0)}, copies)
                   .IsOk() &&
               scope.IsOpen();
    };
    const auto isCopy = [&]() noexcept {
        const TerrainInfo* info = PartsInfo(world, mode.TerrainGuid());
        return info != nullptr && info->Owner() == copies[0];
    };

    REQUIRE(mode.SetTool(TerrainToolKind::Select));
    REQUIRE(duplicate());
    REQUIRE(scene.Settle());
    CHECK(mode.TerrainGuid() == first);
    REQUIRE(scene.Select(copies));
    CHECK(isCopy() && mode.Tool() == TerrainToolKind::Select);
    REQUIRE(history.Undo());
    REQUIRE(scene.Settle());
    CHECK(mode.TerrainGuid() == first);

    REQUIRE(mode.SetTool(TerrainToolKind::New) && scene.Settle());
    REQUIRE(duplicate());
    REQUIRE(scene.Settle());
    CHECK(isCopy() && mode.Tool() == TerrainToolKind::Select);
}

TEST(TerrainEditMode_NoOwnerPrompts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env, false));
    ServiceTerrainScene& setup = scene.tools.setup;
    ObjectHandle region{};
    ObjectHandle component{};
    {
        auto scope = setup.History().BeginUnrecorded();
        REQUIRE(scope);
        REQUIRE(setup.SpawnTerrain(false));
        REQUIRE(setup.SpawnRegion(region, component));
        REQUIRE(setup.GetWorld().DestroyActor(setup.spawned.owner));
    }

    // 지운 Actor는 World가 정리한 뒤에 사라진다.
    REQUIRE(setup.GetWorld().Settle());
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.Settle());
    REQUIRE(mode.SetTerrain(OpsTerrainGuid()));
    REQUIRE(mode.SetTool(TerrainToolKind::Select));
    CHECK(mode.Block() == TerrainEditBlock::None);
    REQUIRE(mode.SetTool(TerrainToolKind::Delete));
    CHECK(mode.Block() == TerrainEditBlock::NoOwner);
    // 선택 영역은 지형 자료가 아니라 주인이 없어도 칠한다.
    REQUIRE(mode.SetTool(TerrainToolKind::Mask));
    CHECK(mode.Block() == TerrainEditBlock::None);
    REQUIRE(mode.SetTool(TerrainToolKind::Visibility));
    CHECK(mode.Block() == TerrainEditBlock::NoOwner);
    REQUIRE(mode.SetTool(TerrainToolKind::Delete));

    // 누름을 먹고, 놓을 때 한 번 알린다. 취소한 누름은 알리지 않는다.
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    CHECK(scene.blocks.IsEmpty());
    scene.Release(scene.At(IntVec2(0, 0)));
    REQUIRE(scene.blocks.Size() == 1);
    CHECK(scene.blocks[0] == TerrainEditBlock::NoOwner);
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    CHECK(mode.OnKey(*scene.view, {.key = input::Key::Escape, .down = true}));
    scene.Release(scene.At(IntVec2(0, 0)));
    CHECK(scene.blocks.Size() == 1);
}

// 레벨에 놓은 prefab 인스턴스의 지형은 도구가 고치지 않고 까닭을 알린다. 저장하면 사라지기
// 때문이다.
TEST(TerrainEditMode_PlacedPrefabPrompts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(mode.SetTool(TerrainToolKind::Delete));
    REQUIRE(mode.Block() == TerrainEditBlock::None);
    World& world = scene.tools.setup.GetWorld();
    const TerrainInfo* const info = PartsInfo(world, scene.tools.guid);
    REQUIRE(info != nullptr);
    const ObjectHandle owner = info->Owner();
    placed_prefab_test::PlacedPrefabMark mark(world);
    REQUIRE(mark.Place(owner));
    CHECK(mode.Block() == TerrainEditBlock::PlacedPrefab);
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.Release(scene.At(IntVec2(0, 0)));
    REQUIRE(scene.blocks.Size() == 1);
    CHECK(scene.blocks[0] == TerrainEditBlock::PlacedPrefab);
    REQUIRE(mode.SetTool(TerrainToolKind::Splines));
    CHECK(mode.Block() == TerrainEditBlock::PlacedPrefab);
    REQUIRE(mode.SetTool(TerrainToolKind::Select));
    CHECK(mode.Block() == TerrainEditBlock::None);

    REQUIRE(mode.SetTool(TerrainToolKind::Delete));
    REQUIRE(mark.Release(owner));
    CHECK(mode.Block() == TerrainEditBlock::None);
}

TEST(TerrainEditMode_Commands) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env));
    TerrainEditMode& mode = *scene.Mode();
    const SharedPtr<const ui::CommandList> list = mode.Commands();
    REQUIRE(list);
    const auto press = [&](input::Key key, bool repeat = false) noexcept {
        return list->Process({.key = key}, repeat);
    };

    CHECK(press(input::Key::Period) && mode.Tool() == TerrainToolKind::Add);
    CHECK(press(input::Key::Period) && mode.Tool() == TerrainToolKind::Delete);
    CHECK(press(input::Key::Period) && mode.Tool() == TerrainToolKind::Resize);
    CHECK(press(input::Key::Period) && mode.Tool() == TerrainToolKind::Splines);
    CHECK(press(input::Key::Period) && mode.Tool() == TerrainToolKind::ScriptBrush);
    // 끝에서 멈춘다.
    CHECK(press(input::Key::Period) && mode.Tool() == TerrainToolKind::ScriptBrush);
    CHECK(press(input::Key::Comma) && mode.Tool() == TerrainToolKind::Splines);
    CHECK(press(input::Key::Comma) && mode.Tool() == TerrainToolKind::Resize);
    CHECK(press(input::Key::Comma) && mode.Tool() == TerrainToolKind::Delete);
    CHECK(press(input::Key::Comma) && mode.Tool() == TerrainToolKind::Add);

    // 붓 크기는 누르고 있으면 되풀이된다.
    CHECK(press(input::Key::RightBracket) && press(input::Key::RightBracket, true));
    const auto brush = [&]() noexcept {
        auto borrow = mode.Settings().Read();
        CHECK(borrow);
        auto settings = borrow.Value().Get();
        return settings ? settings.Value()->brushComponentSize : 0;
    };
    CHECK(brush() == 3);
    CHECK(press(input::Key::LeftBracket) && brush() == 2);

    scene.block = EditorModeBlock::Tryout;
    CHECK(!press(input::Key::Comma) && mode.Tool() == TerrainToolKind::Add);
}

TEST(TerrainEditMode_AnswersAndRestart) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env));
    TerrainEditMode& mode = *scene.Mode();
    using editor::EditorModeEdit;
    using editor::EditorModeEditState;
    CHECK(mode.EditCommandState(EditorModeEdit::Cut) == EditorModeEditState::Halt);
    CHECK(mode.EditCommandState(EditorModeEdit::Delete) == EditorModeEditState::Skip);
    CHECK(mode.EditCommandState(EditorModeEdit::Copy) == EditorModeEditState::Process);
    CHECK(!mode.UsesTransformGizmo() && mode.GizmoTarget() == nullptr);
    const ObjectHandle owner = PartsInfo(scene.tools.setup.GetWorld(), scene.tools.guid)->Owner();
    CHECK(mode.AllowsSelection(owner));
    CHECK(!mode.AllowsSelection(ObjectHandle{}));

    // 다시 켜면 앞 도구를 잇고, 고른 component는 남는다.
    REQUIRE(scene.Press(scene.At(IntVec2(1, 1))));
    scene.Release(scene.At(IntVec2(1, 1)));
    REQUIRE(mode.SetTool(TerrainToolKind::Delete));
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(scene.modes.Active() == nullptr);
    CHECK(scene.tools.IsSelected(IntVec2(1, 1)));
    REQUIRE(scene.modes.Activate(TerrainEditMode::Id));
    CHECK(scene.Mode()->Tool() == TerrainToolKind::Delete);

    // New를 쓰다 끄면 지형이 있을 때 Select로 시작한다.
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::New));
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    REQUIRE(scene.modes.Activate(TerrainEditMode::Id));
    CHECK(scene.Mode()->Tool() == TerrainToolKind::Select);

    // 레벨을 닫기 전에 끝난다. 레벨이 없으면 켜지 않는다.
    scene.modes.LeaveForWorldEnd();
    CHECK(scene.modes.Active() == nullptr);
    scene.tools.target.Reset();
    REQUIRE(scene.tools.setup.level.levels->Close(true));
    CHECK(scene.modes.Activate(TerrainEditMode::Id).Error() == ErrorCode::NotReady);
    scene.services.levels = nullptr;
    CHECK(scene.modes.Activate(TerrainEditMode::Id).Error() == ErrorCode::NotReady);
    CHECK(scene.modes.Active() == nullptr);
}

TEST(TerrainEditMode_NewToolInput) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModeScene scene(env);
    REQUIRE(scene.Start(env, false));
    // 8 × 8 새 지형(한 변 504 m)이 다 보인다. 한 픽셀이 2 m다.
    REQUIRE(scene.SetZoom(200.0));
    TerrainEditMode& mode = *scene.Mode();
    const double edge = 4.0 * 6300.0;
    const auto at = [&](double x) noexcept {
        const auto projection = editor::EditorViewportProjection::Make(
            scene.view->Navigation().Camera(), scene.view->PixelSize());
        EditorViewportPointer pointer;
        pointer.pixel = *projection->WorldToPixel(Vec3d(x, 0.0, 0.0));
        return pointer;
    };

    CHECK(mode.Cursor(*scene.view, at(edge)) ==
          Optional<input::MouseCursor>(input::MouseCursor::Hand));
    CHECK(!mode.Cursor(*scene.view, at(0.0)));
    // 테두리가 아닌 누름은 넘긴다.
    CHECK(!scene.Press(at(0.0)));
    REQUIRE(scene.Press(at(edge)));
    scene.Drag(at(edge + 2.0 * 6300.0));
    scene.Release(at(edge + 2.0 * 6300.0));
    CHECK(mode.Settings().History().UndoCount() == 1);
    CHECK(scene.tools.setup.History().UndoCount() == 0 && !scene.tools.setup.LevelDirty());
    editor::SceneViewElements elements(env.allocator);
    REQUIRE(mode.AppendElements(*scene.view, elements));
    CHECK(!elements.IsEmpty());
    REQUIRE(scene.Settle());
}

} // namespace rocks::test::terrain_editor::edit_mode_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
