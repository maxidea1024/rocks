// Script Brush 도구의 시험이다(Docs/Design/Terrain 18.10.1절, 18.10.4절 — 에디터 데이터 빌드): 눌러
// 놓기, 놓을 수 없는 까닭, 고르기와 이동 gizmo, 알림.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Delegate.h>
#include <Core/Function.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorViewport/Modes/EditorModeBlock.h>
#include <Terrain/EditLayers/TerrainSplineLayer.generated.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainBrushFailure.h>
#include <TerrainEditor/TerrainBrushStageStatus.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiFramework/Controls/NoticeKind.h>

#include "../Private/EditLayers/TerrainEditLayerEditing.h"
#include "TerrainMemoryBrushRenderer.h"
#include "TerrainScriptBrushTestSupport.h"

namespace rocks::test::terrain_editor::script_brush_mode_tests_file {

using namespace script_brush_support;

namespace {

constexpr IntVec2 BrushPressKey(1, 1);

uint64& BrushClockNow() noexcept {
    static uint64 now = 0;
    return now;
}

// actor의 이름이 text인지다.
bool IsLabelled(World& world, ObjectHandle actor, StringView text) noexcept {
    bool isSame = false;
    CHECK(world.With<Actor>(actor, [&](Actor& value) noexcept { isSame = value.Label() == text; }));
    return isSame;
}

} // namespace

// 누른 자리에 지형과 같은 레벨의 brush를 하나 만들어 붙이고 그것만 고른다. 클래스 칸은 비고, 모두
// undo 하나다.
TEST(TerrainScriptBrushMode_PlacesByPress) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    ScriptBrushScene scene(env);
    REQUIRE(scene.StartBrushes(env, types));
    World& world = scene.GetWorld();
    CHECK(world.With<Actor>(scene.Owner(),
                            [](Actor& actor) noexcept { CHECK(actor.SetLabel("Hills")); }));
    // 클래스를 고르지 않았으면 보통의 선택이다.
    CHECK(scene.Mode()->Block() == TerrainEditBlock::None);
    CHECK((!scene.ClickCell(BrushPressKey) && scene.Lists({})));

    const usize undo = scene.Undos();
    REQUIRE(scene.PickClass(ObjectTypeIdOf<TestTerrainBrush>()));
    REQUIRE(scene.ClickCell(BrushPressKey));
    CHECK((scene.Undos() == undo + 1 && scene.PickedClass() == TypeId{}));
    REQUIRE(scene.Selected().Size() == 1);
    const ObjectHandle brush = scene.Selected()[0];
    CHECK((scene.Lists({&brush, 1}) && scene.LayerOf(brush) == scene.Mode()->EditLayer()));
    CHECK(IsLabelled(world, brush, "Hills_TestTerrainBrush"));
    const auto level = world.GetActorLevel(brush);
    const auto ownerLevel = world.GetActorLevel(scene.Owner());
    CHECK(level && ownerLevel && level.Value() == ownerLevel.Value());
    const Vec3d point = ToolScene::CellPoint(BrushPressKey);
    scene.Read(brush, [&](TestTerrainBrush& value) noexcept {
        CHECK(value.placed == 1 && value.IsPlaced());
        CHECK(math::Abs(value.ActorLocation().x - point.x) < 1.0);
        CHECK(math::Abs(value.ActorLocation().y - point.y) < 1.0);
    });

    // 놓은 뒤의 누름은 다시 보통의 선택이다.
    CHECK(!scene.ClickCell(BrushPressKey) && scene.Undos() == undo + 1);

    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK((scene.Lists({}) && !scene.IsAlive(brush)));
    REQUIRE(scene.Level().Redo() && scene.Settle());
    REQUIRE(scene.Mode()->ScriptBrushList().Refresh());
    REQUIRE(scene.Mode()->ScriptBrushList().Entries().Size() == 1);
    const TerrainScriptBrushEntry& back = scene.Mode()->ScriptBrushList().Entries()[0];
    CHECK(back.label.View() == StringView("Hills_TestTerrainBrush") && back.affectsHeight);

    // 같은 클래스를 또 놓으면 이름이 겹치지 않고, 앞의 brush 뒤에 붙는다.
    REQUIRE(scene.PickClass(ObjectTypeIdOf<TestTerrainBrush>()));
    REQUIRE(scene.ClickCell(IntVec2(0, 0)));
    REQUIRE(scene.Mode()->ScriptBrushList().Refresh());
    REQUIRE(scene.Mode()->ScriptBrushList().Entries().Size() == 2);
    CHECK(scene.SelectsOnly(scene.Mode()->ScriptBrushList().Entries()[1].brush));
    CHECK(!IsLabelled(world, scene.Selected()[0], "Hills_TestTerrainBrush"));
    CHECK(scene.HasNoLogs());
}

// 지형 밖을 누르면 놓지 않고 클래스도 남는다.
TEST(TerrainScriptBrushMode_IgnoresPressOutside) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    ScriptBrushScene scene(env);
    REQUIRE(scene.StartBrushes(env, types));
    REQUIRE(scene.PickClass(ObjectTypeIdOf<TestTerrainBrush>()));
    CHECK(!scene.ClickCell(IntVec2(-20, -20)));
    CHECK((scene.Lists({}) && scene.PickedClass() == ObjectTypeIdOf<TestTerrainBrush>()));
}

// 잠겼거나, 숨겼거나, brush를 받지 않는 layer에는 놓지 않는다. 누름은 도구가 갖는다: 누른 곳의
// 지형을 고르지 않는다.
TEST(TerrainScriptBrushMode_BlocksByLayer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    ScriptBrushScene scene(env);
    REQUIRE(scene.StartBrushes(env, types));
    TerrainEditMode& mode = *scene.Mode();
    const Guid layer = mode.EditLayer();
    REQUIRE(scene.PickClass(ObjectTypeIdOf<TestTerrainBrush>()));

    const auto refuses = [&](TerrainEditBlock block) noexcept {
        const usize undo = scene.Undos();
        CHECK(scene.Settle() && mode.Block() == block);
        CHECK(scene.ClickCell(BrushPressKey));
        CHECK((scene.Lists({}) && scene.Undos() == undo && scene.Selected().IsEmpty()));
        CHECK(scene.PickedClass() == ObjectTypeIdOf<TestTerrainBrush>());
    };
    REQUIRE(mode.EditLayers().SetLocked(layer, true));
    refuses(TerrainEditBlock::LayerLocked);
    REQUIRE(mode.EditLayers().SetLocked(layer, false));
    REQUIRE(mode.EditLayers().SetVisible(layer, false));
    refuses(TerrainEditBlock::LayerHidden);
    REQUIRE(mode.EditLayers().SetVisible(layer, true));
    REQUIRE((mode.EditLayers().Create(ObjectTypeIdOf<TerrainSplineLayer>()) != Guid{}));
    refuses(TerrainEditBlock::LayerRefusesBrushes);

    mode.SetEditLayer(layer);
    REQUIRE(scene.Settle() && mode.Block() == TerrainEditBlock::None);
    CHECK(scene.ClickCell(BrushPressKey) && scene.Selected().Size() == 1);
}

// 아무것도 바꾸지 않는 brush는 놓지 않고 까닭을 남긴다.
TEST(TerrainScriptBrushMode_RefusesIdleBrush) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    ScriptBrushScene scene(env);
    REQUIRE(scene.StartBrushes(env, types));
    REQUIRE(scene.PickClass(ObjectTypeIdOf<TestIdleTerrainBrush>()));
    const usize undo = scene.Undos();
    CHECK(scene.ClickCell(BrushPressKey));
    CHECK((scene.Lists({}) && scene.Undos() == undo && scene.Selected().IsEmpty()));
    CHECK(scene.PickedClass() == ObjectTypeIdOf<TestIdleTerrainBrush>());
    CHECK(scene.Refuses(
        "TestIdleTerrainBrush changes neither the height, the paint layers nor the visibility, so "
        "it was not placed. Choose what it changes in its ReceivePlaced function."));
    // 다음 명령이 지운다.
    (void)scene.Place();
    CHECK(!scene.Brushes().Notice() && scene.HasNoLogs());
}

// brush만 골랐을 때 이동 gizmo를 쓴다. 다른 도구로 가면 brush의 선택만 푼다.
TEST(TerrainScriptBrushMode_SelectionAndGizmo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    ScriptBrushScene scene(env);
    REQUIRE(scene.StartBrushes(env, types));
    TerrainEditMode& mode = *scene.Mode();
    CHECK(!mode.UsesTransformGizmo());
    const ObjectHandle brush = scene.Place();
    CHECK(mode.UsesTransformGizmo() && mode.AllowsSelection(brush));
    CHECK(mode.IsScriptBrushSelected(brush));

    const ObjectHandle both[] = {brush, scene.Owner()};
    REQUIRE(scene.Select(both));
    CHECK(!mode.UsesTransformGizmo());
    REQUIRE(mode.SetTool(TerrainToolKind::Select) && scene.Settle());
    CHECK(scene.SelectsOnly(scene.Owner()) && !mode.UsesTransformGizmo());
    CHECK(mode.AllowsSelection(brush));
    REQUIRE(mode.SetTool(TerrainToolKind::Splines) && scene.Settle());
    CHECK(!mode.AllowsSelection(brush));

    mode.SelectScriptBrush(brush);
    REQUIRE(scene.Settle());
    CHECK(mode.Tool() == TerrainToolKind::ScriptBrush && scene.SelectsOnly(brush));
    // 이미 골랐으면 undo를 남기지 않는다.
    const usize undo = scene.Undos();
    mode.SelectScriptBrush(brush);
    CHECK(scene.Undos() == undo);
}

// 알림은 붙지 않은 brush, 오래 걸리는 갱신, 실패의 차례로 급하다. 패널은 급한 것 하나를 보인다.
TEST(TerrainScriptBrushMode_Notices) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    ScriptBrushScene scene(env);
    REQUIRE(scene.StartBrushes(env, types));
    TerrainEditMode& mode = *scene.Mode();
    BrushClockNow() = 1;
    mode.SetClock([]() noexcept { return BrushClockNow(); });
    const auto notices = [&](ui::NoticeKind kind, StringView text) noexcept {
        CHECK(scene.Update());
        const ui::NoticeBox& box = *scene.panel->ScriptBrushNotice();
        const bool isShown = box.GetVisibility() == ui::Visibility::Visible;
        return isShown ? box.Kind() == kind && box.Message() == text : text.IsEmpty();
    };
    CHECK(notices(ui::NoticeKind::Info, ""));

    const ObjectHandle loose = scene.AddLoose("Crater");
    scene.modes.RequestUpdate();
    CHECK(notices(ui::NoticeKind::Warning, "1 script brush is not assigned to an edit layer. It "
                                           "does not change the terrain."));
    (void)scene.AddLoose("Ridge");
    scene.modes.RequestUpdate();
    CHECK(notices(ui::NoticeKind::Warning, "2 script brushes are not assigned to an edit layer. "
                                           "They do not change the terrain."));

    // 메모리에 그리는 쪽을 달아 단 하나를 돌린다.
    MemoryBrushRenderer renderer;
    TerrainEditorBrushes& brushes = scene.Merge().Brushes();
    brushes.SetRenderer(&renderer);
    REQUIRE(scene.Brushes().Assign(loose, mode.EditLayer()) && scene.Settle());
    for (int32 frame = 0; frame < 8 && brushes.RunStartedAt() == 0; ++frame) {
        scene.Merge().Tick();
    }

    REQUIRE(brushes.RunStartedAt() != 0);
    BrushClockNow() = brushes.RunStartedAt() + 500'000'000;
    CHECK(notices(ui::NoticeKind::Warning, "1 script brush is not assigned to an edit layer. It "
                                           "does not change the terrain."));
    BrushClockNow() = brushes.RunStartedAt() + 1'500'000'000;
    CHECK(notices(ui::NoticeKind::Info, "Updating script brushes..."));

    const auto finish = [&]() noexcept {
        for (int32 frame = 0; frame < 64; ++frame) {
            renderer.Complete();
            scene.Merge().Tick();
            if (!brushes.IsBusy() && !scene.Merge().HasNewRequests()) {
                return;
            }
        }

        CHECK(false);
    };
    finish();
    CHECK(brushes.Failures().IsEmpty());
    CHECK(notices(ui::NoticeKind::Warning, "1 script brush is not assigned to an edit layer. It "
                                           "does not change the terrain."));

    // 실패하면 이름과 까닭을 보인다.
    scene.Read(loose, [](TestTerrainBrush& value) noexcept {
        auto made = Function<Result<void>(TestTerrainBrush&, const TerrainBrushLayer&)>::TryCreate(
            TerrainAllocator(), [](TestTerrainBrush&, const TerrainBrushLayer&) noexcept {
                return Result<void>::Failure(ErrorCode::DependencyFailed);
            });
        CHECK(made);
        value.onRender = Move(made.Value());
    });
    scene.Brushes().Update(loose);
    finish();
    CHECK(brushes.Failures().Size() == 1);
    CHECK(notices(ui::NoticeKind::Error,
                  "The script brush \"Crater\" could not be applied: its script failed. Its last "
                  "good result stays in the terrain."));
    CHECK(scene.Entry(loose).state == TerrainScriptBrushState::Failed);
    CHECK(scene.Entry(loose).reason == TerrainBrushFailureReason::Script);
    const ObjectHandle other = scene.Place();
    finish();
    CHECK(scene.Entry(other).state == TerrainScriptBrushState::Blocked);

    // 레벨을 고칠 수 없는 까닭이 먼저다.
    scene.block = editor::EditorModeBlock::Tryout;
    scene.modes.RequestUpdate();
    CHECK(notices(ui::NoticeKind::Error, ""));
    scene.block = {};
    brushes.SetRenderer(nullptr);
    mode.SetClock(nullptr);
}

// 레벨이 그대로인 채 상태만 바뀌어도 서비스가 알린다. viewport에 입력이 없어도 패널이 따른다.
TEST(TerrainScriptBrushMode_StatusReachesThePanel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    ScriptBrushScene scene(env);
    REQUIRE(scene.StartBrushes(env, types));
    MemoryBrushRenderer renderer;
    TerrainEditorBrushes& brushes = scene.Merge().Brushes();
    brushes.SetRenderer(&renderer);
    const ObjectHandle brush = scene.Place();
    int32 notices = 0;
    auto& setup = scene.tools.setup;
    setup.service.SetOnBrushStatusChanged(
        Delegate<void()>::CreateLambda([&notices]() noexcept { ++notices; }));
    const auto finish = [&]() noexcept {
        for (int32 frame = 0; frame < 64; ++frame) {
            renderer.Complete();
            setup.services.Tick();
            if (!brushes.IsBusy() && !scene.Merge().HasNewRequests()) {
                return true;
            }
        }

        return false;
    };
    REQUIRE(finish());
    CHECK(notices > 0);
    setup.services.Tick();
    const int32 settled = notices;
    setup.services.Tick();
    CHECK(notices == settled);

    // 같은 결과를 다시 그린다. 시작과 끝을 모두 알리고 레벨은 그대로다.
    const usize undo = scene.Undos();
    scene.Brushes().Update(brush);
    CHECK(scene.GetWorld().GetSubsystem<TerrainWorldSubsystem>()->WantsEditorFrame());
    setup.services.Tick();
    CHECK(notices > settled);
    CHECK(brushes.StatusOf(scene.Mode()->TerrainGuid(), scene.Mode()->EditLayer()) ==
          TerrainBrushStageStatus::Updating);
    const int32 started = notices;
    REQUIRE(finish());
    CHECK(notices > started && scene.Undos() == undo);
    setup.service.SetOnBrushStatusChanged({});
    brushes.SetRenderer(nullptr);
}

} // namespace rocks::test::terrain_editor::script_brush_mode_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
