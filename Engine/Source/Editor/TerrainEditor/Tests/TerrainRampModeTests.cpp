// 경사로 도구의 시험이다(Docs/Design/Terrain 8.9.5절 TN7d3 — 에디터 데이터 빌드): 점 놓기와
// 고르기와 끌기, Esc, 이동 gizmo, 지형 높이로 내리기, 적용과 undo, 만들 수 없는 까닭, 점을 지우는
// 때, 폭 키, 커서, 그림.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/Modes/EditorModeCall.h>
#include <Input/InputEvent.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TestSupport/Test.h>

#include "../Private/Tools/TerrainRampPreview.h"
#include "../Private/Tools/TerrainRampTool.h"
#include "TerrainSculptModeTestSupport.h"

namespace rocks::test::terrain_editor::ramp_mode_tests_file {

using namespace sculpt_mode_support;
using editor::EditorViewportGizmoDelta;
using editor::EditorViewportGizmoMode;
using editor::EditorViewportGizmoPart;
using editor::EditorViewportGizmoSpace;

namespace {

// 정점 좌표의 허용 오차다.
constexpr double RampTestTolerance = 1.0e-3;
// 시험 경사로의 폭(cm)이다. 정점 사이가 100 cm라 반폭이 2 정점이고, 점의 공은 8픽셀로 잡힌다.
constexpr float RampTestWidth = 400.0f;
constexpr IntVec2 RampTestFrom{0, 0};
constexpr IntVec2 RampTestTo{2, 0};
constexpr IntVec2 RampTestOutside{0, 5};
constexpr editor::EditorViewportKey RampTestEscape{.key = input::Key::Escape, .down = true};
constexpr editor::EditorViewportKey RampTestEnter{.key = input::Key::Enter, .down = true};
constexpr editor::EditorViewportKey RampTestEnd{.key = input::Key::End, .down = true};

bool IsRampNear(double left, double right) noexcept {
    return math::Abs(left - right) <= RampTestTolerance;
}

bool IsRampSame(const Vec3d& left, const Vec3d& right) noexcept {
    return IsRampNear(left.x, right.x) && IsRampNear(left.y, right.y) &&
           IsRampNear(left.z, right.z);
}

struct RampScene : SculptModeScene {
    using SculptModeScene::SculptModeScene;

    bool StartRamp(AssetEnv& env) noexcept {
        return StartSculpt(env) && Mode()->SetTool(TerrainToolKind::Ramp) &&
               Set([](TerrainSculptValues& values) noexcept {
                   values.rampWidth = RampTestWidth;
                   values.rampSideFalloff = 0.0f;
               }) &&
               Settle();
    }

    // 경사로 도구가 아니면 null이다. 모드는 도구를 gizmo의 대상으로 준다.
    TerrainRampTool* Ramp() noexcept {
        return Mode()->Tool() == TerrainToolKind::Ramp
                   ? static_cast<TerrainRampTool*>(Mode()->GizmoTarget())
                   : nullptr;
    }

    // 누르고 바로 뗀다.
    void Click(const EditorViewportPointer& pointer) noexcept {
        CHECK(Press(pointer));
        Release(pointer);
    }

    // key 칸 가운데에서 pixels만큼 오른쪽이다.
    EditorViewportPointer Beside(IntVec2 key, double pixels) noexcept {
        EditorViewportPointer pointer = At(key);
        pointer.pixel.x += pixels;
        return pointer;
    }

    bool Key(const editor::EditorViewportKey& key) noexcept {
        EditorModeCall call(modes);
        return call.Mode()->OnKey(*view, key);
    }

    // key 칸 가운데의 지형 표면이다(정점 좌표와 로컬 높이).
    Vec3d Surface(IntVec2 key) noexcept {
        const double x = (key.x + 0.5) * PartsQuads;
        const double y = (key.y + 0.5) * PartsQuads;
        const Optional<double> height = tools.setup.Subsystem().SampleHeightAt(tools.guid, x, y);
        CHECK(height);
        return Vec3d(x, y, height ? *height : 0.0);
    }

    // 두 점을 놓는다.
    void PlaceBoth() noexcept {
        Click(At(RampTestFrom));
        Click(At(RampTestTo));
        CHECK(Ramp()->Points().Size() == 2);
    }

    Optional<input::MouseCursor> CursorAt(const EditorViewportPointer& pointer) noexcept {
        EditorModeCall call(modes);
        return call.Mode()->Cursor(*view, pointer);
    }
};

} // namespace

TEST(TerrainRampMode_PressPlacesPoints) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RampScene scene(env);
    REQUIRE(scene.StartRamp(env));
    TerrainRampTool& ramp = *scene.Ramp();
    const usize undo = scene.Level().UndoCount();
    CHECK(ramp.Points().IsEmpty() && ramp.Selected() < 0);

    // 지형 밖에는 놓지 않는다.
    scene.Click(scene.At(RampTestOutside));
    CHECK(ramp.Points().IsEmpty());
    scene.Click(scene.At(RampTestFrom));
    REQUIRE(ramp.Points().Size() == 1);
    CHECK(ramp.Selected() == 0 && !ramp.HasRamp());
    CHECK(IsRampSame(ramp.Points()[0], scene.Surface(RampTestFrom)));
    scene.Click(scene.At(RampTestTo));
    REQUIRE(ramp.Points().Size() == 2);
    CHECK(ramp.Selected() == 1 && ramp.HasRamp());
    CHECK(IsRampSame(ramp.Points()[0], scene.Surface(RampTestFrom)));
    CHECK(IsRampSame(ramp.Points()[1], scene.Surface(RampTestTo)));

    // 둘이면 고른 점이 온다.
    scene.Click(scene.At(IntVec2(1, 1)));
    REQUIRE(ramp.Points().Size() == 2);
    CHECK(IsRampSame(ramp.Points()[0], scene.Surface(RampTestFrom)));
    CHECK(IsRampSame(ramp.Points()[1], scene.Surface(IntVec2(1, 1))));

    // 점 위의 누름은 고르기만 한다. 8픽셀 안이면 그 점이다.
    scene.Click(scene.Beside(RampTestFrom, 7.0));
    CHECK(ramp.Selected() == 0);
    CHECK(IsRampSame(ramp.Points()[0], scene.Surface(RampTestFrom)));
    scene.Click(scene.At(RampTestTo));
    CHECK(IsRampSame(ramp.Points()[0], scene.Surface(RampTestTo)));
    CHECK(IsRampSame(ramp.Points()[1], scene.Surface(IntVec2(1, 1))));
    // 점은 화면 상태다.
    CHECK(scene.Level().UndoCount() == undo);
    CHECK(scene.HasNoLogs());
}

TEST(TerrainRampMode_DragMovesPoint) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RampScene scene(env);
    REQUIRE(scene.StartRamp(env));
    TerrainRampTool& ramp = *scene.Ramp();

    // 떨리는 누름은 끌기가 아니다.
    REQUIRE(scene.Press(scene.At(RampTestFrom)));
    scene.Drag(scene.Beside(RampTestFrom, 3.0));
    scene.Release(scene.Beside(RampTestFrom, 3.0));
    REQUIRE(ramp.Points().Size() == 1);
    CHECK(IsRampSame(ramp.Points()[0], scene.Surface(RampTestFrom)));

    // 점 하나를 끌면 두 번째 점이 나온다. 첫 점을 놓은 누름이든 다시 누른 것이든 같다.
    REQUIRE(scene.Press(scene.At(RampTestFrom)));
    scene.Drag(scene.At(IntVec2(1, 0)));
    REQUIRE(ramp.Points().Size() == 2);
    CHECK(ramp.Selected() == 1 && ramp.IsDragging());
    CHECK(IsRampSame(ramp.Points()[1], scene.Surface(IntVec2(1, 0))));
    // 지형을 벗어나면 마지막 자리에 남고, 뗄 때의 자리까지 따라온다.
    scene.Drag(scene.At(RampTestOutside));
    CHECK(IsRampSame(ramp.Points()[1], scene.Surface(IntVec2(1, 0))));
    scene.Release(scene.At(RampTestTo));
    CHECK(!ramp.IsDragging());
    CHECK(IsRampSame(ramp.Points()[0], scene.Surface(RampTestFrom)));
    CHECK(IsRampSame(ramp.Points()[1], scene.Surface(RampTestTo)));

    scene.Mode()->ResetRamp();
    CHECK(ramp.Points().IsEmpty());
    REQUIRE(scene.Press(scene.At(RampTestFrom)));
    scene.Drag(scene.At(RampTestTo));
    scene.Release(scene.At(RampTestTo));
    REQUIRE(ramp.Points().Size() == 2);
    CHECK(IsRampSame(ramp.Points()[0], scene.Surface(RampTestFrom)));

    // 둘이면 누른 점만 따라온다.
    REQUIRE(scene.Press(scene.At(RampTestFrom)));
    scene.Drag(scene.At(IntVec2(0, 1)));
    scene.Release(scene.At(IntVec2(0, 1)));
    CHECK(ramp.Selected() == 0);
    CHECK(IsRampSame(ramp.Points()[0], scene.Surface(IntVec2(0, 1))));
    CHECK(IsRampSame(ramp.Points()[1], scene.Surface(RampTestTo)));
}

// Esc는 끌기를 먼저 되돌리고, 끌지 않으면 점을 지운다. 지울 것이 없으면 키를 받지 않는다.
TEST(TerrainRampMode_Escape) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RampScene scene(env);
    REQUIRE(scene.StartRamp(env));
    TerrainRampTool& ramp = *scene.Ramp();
    CHECK(!scene.Key(RampTestEscape));
    REQUIRE(scene.Press(scene.At(RampTestFrom)));
    scene.Drag(scene.At(RampTestTo));
    REQUIRE(ramp.Points().Size() == 2);
    CHECK(scene.Key(RampTestEscape));
    CHECK(ramp.Points().IsEmpty() && !ramp.IsDragging());
    // 남은 끌기와 뗌은 버린다.
    scene.Drag(scene.At(IntVec2(1, 0)));
    scene.Release(scene.At(IntVec2(1, 0)));
    CHECK(ramp.Points().IsEmpty());

    scene.PlaceBoth();
    REQUIRE(scene.Press(scene.At(RampTestTo)));
    scene.Drag(scene.At(IntVec2(1, 1)));
    CHECK(IsRampSame(ramp.Points()[1], scene.Surface(IntVec2(1, 1))));
    CHECK(scene.Key(RampTestEscape));
    REQUIRE(ramp.Points().Size() == 2);
    CHECK(IsRampSame(ramp.Points()[1], scene.Surface(RampTestTo)));
    scene.Release(scene.At(IntVec2(1, 1)));
    CHECK(scene.Key(RampTestEscape));
    CHECK(ramp.Points().IsEmpty() && ramp.Selected() < 0);
    CHECK(!scene.Key(RampTestEscape));
}

TEST(TerrainRampMode_Gizmo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RampScene scene(env);
    REQUIRE(scene.StartRamp(env));
    TerrainRampTool& ramp = *scene.Ramp();
    CHECK(!ramp.Frame(EditorViewportGizmoSpace::World));
    CHECK(!ramp.Begin(EditorViewportGizmoPart::TranslateX, {}));
    scene.PlaceBoth();
    const auto frame = ramp.Frame(EditorViewportGizmoSpace::Local);
    REQUIRE(frame);
    CHECK(math::Abs(frame->origin.x - ToolScene::CellPoint(RampTestTo).x) < 0.1);
    CHECK(math::Abs(frame->origin.y - ToolScene::CellPoint(RampTestTo).y) < 0.1);

    // 회전과 크기를 골라 두었어도 이동이다. Select는 gizmo를 숨긴다.
    CHECK(ramp.ModeFor(EditorViewportGizmoMode::Rotate) == EditorViewportGizmoMode::Translate);
    CHECK(ramp.ModeFor(EditorViewportGizmoMode::Scale) == EditorViewportGizmoMode::Translate);
    CHECK(ramp.ModeFor(EditorViewportGizmoMode::Select) == EditorViewportGizmoMode::Select);
    CHECK(ramp.AllowsPart(EditorViewportGizmoPart::TranslateX));
    CHECK(ramp.AllowsPart(EditorViewportGizmoPart::TranslateScreen));
    CHECK(!ramp.AllowsPart(EditorViewportGizmoPart::RotateX));
    CHECK(!ramp.AllowsPart(EditorViewportGizmoPart::ScaleX));

    // 옮긴 거리는 시작한 자리에서 잰다. World 100 cm가 정점 하나, 로컬 높이 1이다.
    const Vec3d start = ramp.Points()[1];
    const EditorViewportGizmoDelta delta{.translation = Vec3d(100.0, 200.0, 300.0)};
    CHECK(!ramp.Apply(delta));
    // 옮길 때와 되돌릴 때 패널과 다른 viewport에 알린다.
    scene.updates.updates = 0;
    ramp.Cancel();
    CHECK(scene.updates.updates == 0);
    REQUIRE(ramp.Begin(EditorViewportGizmoPart::TranslateX, {}));
    CHECK(!ramp.Begin(EditorViewportGizmoPart::TranslateX, {}));
    CHECK(ramp.Apply(delta) && ramp.Apply(delta));
    CHECK(scene.updates.updates == 2);
    CHECK(IsRampSame(ramp.Points()[1], start + Vec3d(1.0, 2.0, 3.0)));
    CHECK(IsRampSame(ramp.Points()[0], scene.Surface(RampTestFrom)));
    ramp.Cancel();
    CHECK(IsRampSame(ramp.Points()[1], start) && !ramp.IsDragging());
    CHECK(scene.updates.updates == 3);

    REQUIRE(ramp.Begin(EditorViewportGizmoPart::TranslateX, {}));
    CHECK(ramp.Apply(delta));
    // 끄는 동안 Esc는 되돌린다.
    CHECK(scene.Key(RampTestEscape));
    REQUIRE(ramp.Points().Size() == 2);
    CHECK(IsRampSame(ramp.Points()[1], start));
    REQUIRE(ramp.Begin(EditorViewportGizmoPart::TranslateX, {}));
    CHECK(ramp.Apply(delta));
    ramp.End();
    ramp.Cancel();
    CHECK(IsRampSame(ramp.Points()[1], start + Vec3d(1.0, 2.0, 3.0)));
}

TEST(TerrainRampMode_EndSnapsToTerrain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RampScene scene(env);
    REQUIRE(scene.StartRamp(env));
    TerrainRampTool& ramp = *scene.Ramp();
    CHECK(!scene.Key(RampTestEnd));
    scene.Click(scene.At(RampTestFrom));
    const auto lift = [&ramp](const Vec3d& distance) noexcept {
        CHECK(ramp.Begin(EditorViewportGizmoPart::TranslateZ, {}));
        CHECK(ramp.Apply({.translation = distance}));
        ramp.End();
    };
    // (3.5, 3.5)에서 (3.75, 4)로 옮긴다.
    lift(Vec3d(25.0, 50.0, 5000.0));
    CHECK(scene.Key(RampTestEnd));
    const auto height = [&scene](int32 x, int32 y) noexcept {
        return static_cast<double>(
            TerrainHeightCodec::ToLocalHeight(static_cast<uint16>(scene.Height(IntVec2(x, y)))));
    };
    REQUIRE(ramp.Points().Size() == 1);
    CHECK(IsRampSame(ramp.Points()[0],
                     Vec3d(3.75, 4.0, math::Lerp(height(3, 4), height(4, 4), 0.75))));

    // 끄는 동안에는 내리지 않는다.
    REQUIRE(ramp.Begin(EditorViewportGizmoPart::TranslateZ, {}));
    CHECK(ramp.Apply({.translation = Vec3d(0.0, 0.0, 1000.0)}));
    const double lifted = ramp.Points()[0].z;
    CHECK(scene.Key(RampTestEnd));
    CHECK(ramp.Points()[0].z == lifted);
    ramp.End();

    // 둘레의 정점이 없는 자리와 아주 먼 자리에서는 그대로다.
    for (const double far : {-1000.0, 1.0e15}) {
        lift(Vec3d(far, 0.0, 0.0));
        const Vec3d outside = ramp.Points()[0];
        CHECK(scene.Key(RampTestEnd));
        CHECK(IsRampSame(ramp.Points()[0], outside));
    }

    CHECK(scene.HasNoLogs());
}

// Enter 한 번이 undo 하나다. 점은 남아 다시 만들 수 있다.
TEST(TerrainRampMode_ApplyIsOneUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RampScene scene(env);
    REQUIRE(scene.StartRamp(env));
    TerrainRampTool& ramp = *scene.Ramp();
    scene.PlaceBoth();
    CHECK(scene.Mode()->CanApplyRamp());
    const IntVec2 inside(10, 3);
    const IntVec2 beside(10, 7);
    const int32 before = scene.Height(inside);
    const int32 far = scene.Height(beside);
    const usize undo = scene.Level().UndoCount();

    // 다른 조합은 이 도구의 키가 아니다.
    editor::EditorViewportKey control = RampTestEnter;
    control.modifiers.control = true;
    CHECK(!scene.Key(control));
    editor::EditorViewportKey up = RampTestEnter;
    up.down = false;
    CHECK(!scene.Key(up));
    CHECK(scene.Level().UndoCount() == undo);

    CHECK(scene.Key(RampTestEnter));
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Terrain Editing: Add ramp"));
    REQUIRE(scene.Settle());
    // (3.5, 3.5)에서 (17.5, 3.5)로 가는 길의 (10, 3)이다. 소수는 버린다.
    const Vec3d from = ramp.Points()[0];
    const Vec3d to = ramp.Points()[1];
    const double local = math::Lerp(from.z, to.z, (inside.x - from.x) / (to.x - from.x));
    const double expected =
        TerrainHeightCodec::MidValue + local * TerrainHeightCodec::InverseHeightScale;
    const int32 applied = scene.Height(inside);
    CHECK(math::Abs(applied - expected) <= 1.0);
    CHECK(applied != before);
    // 반폭은 2 정점이다.
    CHECK(scene.Height(beside) == far);

    // 누르고 있는 키는 되풀이하지 않는다.
    editor::EditorViewportKey repeated = RampTestEnter;
    repeated.repeat = true;
    CHECK(scene.Key(repeated));
    CHECK(scene.Level().UndoCount() == undo + 1);
    REQUIRE(ramp.Points().Size() == 2);
    REQUIRE(scene.Level().Undo());
    REQUIRE(scene.Settle());
    CHECK(scene.Height(inside) == before);
    CHECK(ramp.Points().Size() == 2);
    CHECK(scene.Key(RampTestEnter));
    REQUIRE(scene.Settle());
    CHECK(scene.Height(inside) == applied);
    CHECK(scene.blocks.IsEmpty());
    CHECK(scene.HasNoLogs());
}

TEST(TerrainRampMode_ApplyRefusals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RampScene scene(env);
    REQUIRE(scene.StartRamp(env));
    TerrainRampTool& ramp = *scene.Ramp();
    World& world = scene.tools.setup.GetWorld();
    const Guid layer = scene.tools.target->EditLayer();
    CHECK(!scene.Mode()->CanApplyRamp());
    CHECK(scene.Key(RampTestEnter));
    scene.Click(scene.At(RampTestFrom));
    CHECK(scene.Key(RampTestEnter));
    REQUIRE(scene.blocks.Size() == 2);
    CHECK(scene.blocks[0] == TerrainEditBlock::NoRampPoints);
    CHECK(scene.blocks[1] == TerrainEditBlock::NoRampPoints);

    // 점은 layer를 고칠 수 없어도 놓고, 까닭은 적용할 때 알린다.
    REQUIRE(SetTerrainEditLayerLocked(world, scene.Owner(), layer, true));
    CHECK(scene.Mode()->Block() == TerrainEditBlock::None);
    scene.Click(scene.At(RampTestTo));
    CHECK(ramp.Points().Size() == 2 && scene.Mode()->CanApplyRamp());
    CHECK(scene.blocks.Size() == 2);
    const usize undo = scene.Level().UndoCount();
    CHECK(scene.Key(RampTestEnter));
    REQUIRE(scene.blocks.Size() == 3);
    CHECK(scene.blocks[2] == TerrainEditBlock::LayerLocked);
    // 잠긴 layer는 숨길 수 없으므로 풀고 숨긴다.
    REQUIRE(SetTerrainEditLayerLocked(world, scene.Owner(), layer, false));
    REQUIRE(SetTerrainEditLayerVisible(world, scene.Owner(), layer, false));
    CHECK(scene.Key(RampTestEnter));
    REQUIRE(scene.blocks.Size() == 4);
    CHECK(scene.blocks[3] == TerrainEditBlock::LayerHidden);
    CHECK(scene.Level().UndoCount() == undo);

    // 끄는 동안에는 적용하지 않는다.
    REQUIRE(SetTerrainEditLayerVisible(world, scene.Owner(), layer, true));
    REQUIRE(ramp.Begin(EditorViewportGizmoPart::TranslateX, {}));
    CHECK(scene.Key(RampTestEnter));
    CHECK(scene.Level().UndoCount() == undo && scene.blocks.Size() == 4);
    ramp.End();

    // 편집할 수 없는 동안에는 키도 gizmo도 없다.
    scene.block = EditorModeBlock::Tryout;
    CHECK(!scene.Mode()->CanApplyRamp());
    CHECK(!scene.Key(RampTestEnter) && !scene.Key(RampTestEnd));
    CHECK(scene.Mode()->GizmoTarget() == nullptr);
    CHECK(scene.Level().UndoCount() == undo);
}

// 다른 편집이 열려 있으면 경고 한 줄만 남기고 바꾸지 않는다. 되돌린 것이 없으므로 오류는 없다.
TEST(TerrainRampMode_ApplyWhileBusy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RampScene scene(env);
    REQUIRE(scene.StartRamp(env));
    scene.PlaceBoth();
    const usize undo = scene.Level().UndoCount();
    {
        editor::TransactionScope other(scene.Level(), "Other");
        REQUIRE(other.IsOpen());
        CHECK(scene.Key(RampTestEnter));
        CHECK(scene.tools.setup.EditorWarnings() == 1);
        CHECK(scene.tools.setup.EditorErrors() == 0);
    }

    CHECK(scene.Level().UndoCount() == undo);
    CHECK(scene.Key(RampTestEnter));
    CHECK(scene.Level().UndoCount() == undo + 1);
}

// 도구에 들어오거나 지형이 바뀌면 점이 없다.
TEST(TerrainRampMode_ClearsPoints) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RampScene scene(env);
    REQUIRE(scene.StartRamp(env));
    TerrainEditMode& mode = *scene.Mode();
    scene.PlaceBoth();
    REQUIRE(mode.SetTool(TerrainToolKind::Sculpt));
    CHECK(mode.GizmoTarget() == nullptr && !mode.CanApplyRamp());
    REQUIRE(mode.SetTool(TerrainToolKind::Ramp));
    CHECK(scene.Ramp()->Points().IsEmpty());

    scene.PlaceBoth();
    const Guid second = scene.tools.AddTerrain();
    REQUIRE(!(second == Guid{}));
    REQUIRE(scene.Settle());
    CHECK(scene.Ramp()->Points().Size() == 2);
    const ObjectHandle other[] = {PartsInfo(scene.tools.setup.GetWorld(), second)->Owner()};
    REQUIRE(scene.Select(other));
    REQUIRE(mode.TerrainGuid() == second);
    CHECK(mode.Tool() == TerrainToolKind::Ramp && scene.Ramp()->Points().IsEmpty());
}

// 붓 크기 키가 폭을 바꾼다. 붓 크기를 끄는 조합은 없다.
TEST(TerrainRampMode_WidthKeys) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RampScene scene(env);
    REQUIRE(scene.StartRamp(env));
    const usize undo = scene.Settings().UndoCount();
    const float radius = scene.Values().brushRadius;
    scene.Mode()->StepBrushSize(1);
    CHECK(scene.Values().rampWidth == 420.0f);
    CHECK(scene.Settings().UndoCount() == undo + 1);
    CHECK(scene.Settings().NextUndoTitle() == StringView("Change Ramp Width"));
    scene.Mode()->StepBrushSize(-1);
    CHECK(scene.Values().rampWidth == 399.0f);
    CHECK(scene.Values().brushRadius == radius);
    CHECK(!scene.Press(scene.SizingAt()));
    CHECK(scene.Settings().UndoCount() == undo + 2);
}

TEST(TerrainRampMode_Cursor) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RampScene scene(env);
    REQUIRE(scene.StartRamp(env));
    CHECK(!scene.CursorAt(scene.At(RampTestFrom)));
    scene.Click(scene.At(RampTestFrom));
    CHECK(scene.CursorAt(scene.At(RampTestFrom)) ==
          Optional<input::MouseCursor>(input::MouseCursor::Crosshair));
    CHECK(!scene.CursorAt(scene.At(RampTestTo)));
}

TEST(TerrainRampPreview_BallRadius) {
    Transform frame;
    frame.scale = Vec3d(100.0, 100.0, 100.0);
    const Vec3d points[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(10.0, 0.0, 0.0)};
    const Span<const Vec3d> both(points);
    CHECK(TerrainRampPreview::BallRadius(frame, both, 400.0) == 50.0);
    CHECK(TerrainRampPreview::BallRadius(frame, both.Left(1), 10000.0) == 250.0);
    CHECK(TerrainRampPreview::BallRadius(frame, both.Left(1), 1.0) == 5.0);
    // 두 점 거리의 절반을 넘지 않는다.
    const Vec3d close[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 0.0, 0.0)};
    CHECK(TerrainRampPreview::BallRadius(frame, close, 400.0) == 25.0);
    CHECK(TerrainRampPreview::HalfWidth(frame, 400.0) == 2.0);
    frame.scale.x = -200.0;
    CHECK(TerrainRampPreview::HalfWidth(frame, 400.0) == 1.0);
    frame.scale.x = 0.0;
    CHECK(TerrainRampPreview::HalfWidth(frame, 400.0) == 0.0);
}

TEST(TerrainRampPreview_Lines) {
    AssetEnv env;
    REQUIRE(env.Ready());
    constexpr usize BallLines = 3 * TerrainRampPreview::CircleSegments;
    Transform frame;
    frame.scale = Vec3d(100.0, 100.0, 100.0);
    const Vec3d points[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(10.0, 0.0, 1.0)};
    TerrainRampPreview::Desc desc;
    desc.frame = frame;
    desc.width = RampTestWidth;
    desc.sideFalloff = 0.5;
    editor::SceneViewElements elements(env.allocator);
    const auto draw = [&](Span<const Vec3d> shown) noexcept {
        elements.Clear();
        desc.points = shown;
        CHECK(TerrainRampPreview::Append(desc, elements));
    };
    const auto front = [&elements]() noexcept {
        return elements.Lines(render::RenderDepthGroup::Foreground);
    };
    const auto hidden = [&elements]() noexcept {
        return elements.Lines(render::RenderDepthGroup::World);
    };
    draw({});
    CHECK(elements.IsEmpty());

    draw(Span<const Vec3d>(points, 1));
    REQUIRE(front().Size() == BallLines);
    CHECK(hidden().IsEmpty());
    const uint32 plain = front()[0].color;
    for (const render::RenderSimpleLine& line : front()) {
        CHECK(math::Abs(line.end.Length() - 50.0) < 1.0e-6);
    }

    // 고른 점만 색이 다르다. 안쪽 네 변은 장면에 가려지는 실선도 있다.
    desc.selected = 1;
    draw(points);
    REQUIRE(front().Size() > 2 * BallLines);
    CHECK(front()[0].color == plain && front()[BallLines].color != plain);
    REQUIRE(hidden().Size() == 4);
    for (const render::RenderSimpleLine& line : hidden()) {
        CHECK(math::Abs(math::Abs(line.start.y) - 100.0) < 1.0e-6);
        CHECK(math::Abs(line.start.z - (line.start.x > 500.0 ? 100.0 : 0.0)) < 1.0e-6);
    }

    double widest = 0.0;
    for (usize index = 2 * BallLines; index < front().Size(); ++index) {
        const render::RenderSimpleLine& line = front()[index];
        widest = math::Max(widest, math::Abs(line.start.y));
        CHECK((line.end - line.start).Length() <= TerrainRampPreview::DashLength + 1.0e-6);
    }

    CHECK(math::Abs(widest - 200.0) < 1.0e-6);

    // 긴 경사로의 점선은 수가 늘지 않는다.
    const Vec3d distant[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(1.0e5, 0.0, 0.0)};
    draw(distant);
    CHECK(front().Size() >= 2 * BallLines + 4 * (TerrainRampPreview::MaxDashes - 1));
    CHECK(front().Size() <= 2 * BallLines + 6 * TerrainRampPreview::MaxDashes);

    // XY가 같으면 방향이 없어 공만 그린다.
    const Vec3d above[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(0.0, 0.0, 5.0)};
    draw(above);
    CHECK(front().Size() == 2 * BallLines && hidden().IsEmpty());
}

} // namespace rocks::test::terrain_editor::ramp_mode_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
