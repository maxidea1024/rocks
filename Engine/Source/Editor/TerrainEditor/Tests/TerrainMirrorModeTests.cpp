// Mirror 도구의 시험이다(Docs/Design/Terrain 8.9.7절 TN7f1 — 에디터 데이터 빌드): 선의 처음 자리와
// 다시 놓는 때, 이동 gizmo의 축과 방향, 적용과 undo, 옮길 수 없는 까닭, 누름과 붓 크기 키, 그림.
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
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/Modes/EditorModeCall.h>
#include <Input/InputEvent.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Sculpt/TerrainMirrorOperation.generated.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TerrainTools/World/TerrainMirrorValues.h>
#include <TestSupport/Test.h>

#include "../Private/Tools/TerrainMirrorPreview.h"
#include "../Private/Tools/TerrainMirrorTool.h"
#include "TerrainSculptModeTestSupport.h"

namespace rocks::test::terrain_editor::mirror_mode_tests_file {

using namespace sculpt_mode_support;
using editor::EditorViewportGizmoDelta;
using editor::EditorViewportGizmoMode;
using editor::EditorViewportGizmoPart;
using editor::EditorViewportGizmoSpace;

namespace {

constexpr double MirrorTestTolerance = 1.0e-6;
// 시험 지형(정점 0–21 × 0–14)의 가운데다.
constexpr Vec2d MirrorTestCenter(10.5, 7.0);
// 가운데에서 비켜난 점이다.
constexpr Vec2d MirrorTestPoint(9.0, 5.0);
constexpr editor::EditorViewportKey MirrorTestEnter{.key = input::Key::Enter, .down = true};
constexpr editor::EditorViewportKey MirrorTestEscape{.key = input::Key::Escape, .down = true};
// TerrainToolSettings::mirror(TerrainEditor.rocksids.json)와 TerrainMirrorValues::operation
// (TerrainTools.rocksids.json)의 id다.
constexpr Guid MirrorTestValuesField{0x4700fe30ab8d4c6aull, 0xbdc2c405bd5f14fcull};
constexpr Guid MirrorTestOperationField{0xea768dd98b224a44ull, 0x8b2d826a809e98f3ull};

bool IsMirrorNear(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() <= MirrorTestTolerance;
}

struct MirrorScene : SculptModeScene {
    using SculptModeScene::SculptModeScene;

    bool StartMirror(AssetEnv& env) noexcept {
        return StartSculpt(env) && Mode()->SetTool(TerrainToolKind::Mirror) && Settle();
    }

    // Mirror 도구가 아니면 null이다. 모드는 도구를 gizmo의 대상으로 준다.
    TerrainMirrorTool* Mirror() noexcept {
        return Mode()->Tool() == TerrainToolKind::Mirror
                   ? static_cast<TerrainMirrorTool*>(Mode()->GizmoTarget())
                   : nullptr;
    }

    Vec2d Point() noexcept {
        auto borrow = Mode()->Settings().Read();
        CHECK(borrow);
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        CHECK(settings);
        return settings ? settings.Value()->mirrorPoint : Vec2d();
    }

    bool SetPoint(const Vec2d& point) noexcept {
        return Mode()->Settings().SetMirrorPoint(point, "Test").IsOk();
    }

    // 패널의 칸과 같은 명령으로 방식을 바꾼다.
    bool SetOperation(TerrainMirrorOperation operation) noexcept {
        FieldValue value(TerrainAllocator());
        value.kind = ValueKind::Enum;
        value.type = GeneratedType<TerrainMirrorOperation>::Id();
        value.signedInteger = static_cast<int64>(operation);
        const PathStep steps[] = {PathStep{MirrorTestValuesField},
                                  PathStep{MirrorTestOperationField}};
        return SetField(Span<const PathStep>(steps), value);
    }

    bool Key(const editor::EditorViewportKey& key) noexcept {
        EditorModeCall call(modes);
        return call.Mode()->OnKey(*view, key);
    }

    // 정점 좌표의 월드 자리다. 높이는 그 자리의 땅이다.
    Vec3d Ground(const Vec2d& place) noexcept {
        const IntVec2 vertex(math::RoundToInt32(place.x), math::RoundToInt32(place.y));
        const Optional<float> height = tools.setup.Subsystem().SampleHeight(tools.guid, vertex);
        const Optional<Transform> frame = tools.target->Frame();
        CHECK(height && frame);
        return height && frame ? frame->TransformPoint(Vec3d(place.x, place.y, *height)) : Vec3d();
    }
};

} // namespace

// 도구를 켜면 선이 지형 가운데로 가고, 사용자가 옮긴 자리는 도구를 바꿔도 남는다. 이 옮김은 undo에
// 남지 않는다.
TEST(TerrainMirrorMode_CentersPoint) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MirrorScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    TerrainEditMode& mode = *scene.Mode();
    const usize undo = scene.Settings().UndoCount();
    CHECK(scene.Point() == Vec2d());
    REQUIRE(mode.SetTool(TerrainToolKind::Mirror) && scene.Settle());
    CHECK(scene.Point() == MirrorTestCenter);
    CHECK(mode.CanApplyMirror());
    CHECK(scene.Settings().UndoCount() == undo);

    REQUIRE(scene.SetPoint(MirrorTestPoint));
    REQUIRE(mode.SetTool(TerrainToolKind::Smooth) && mode.SetTool(TerrainToolKind::Mirror));
    CHECK(scene.Point() == MirrorTestPoint);

    // Recenter는 사용자가 하는 일이라 undo 하나다. 이미 가운데면 기록이 없다.
    const usize moved = scene.Settings().UndoCount();
    mode.RecenterMirror();
    CHECK(scene.Point() == MirrorTestCenter);
    CHECK(scene.Settings().UndoCount() == moved + 1);
    CHECK(scene.Settings().NextUndoTitle() == StringView("Center Mirror Point"));
    mode.RecenterMirror();
    CHECK(scene.Settings().UndoCount() == moved + 1);
    REQUIRE(scene.Settings().Undo());
    CHECK(scene.Point() == MirrorTestPoint);

    // 모드를 다시 켜면 앞 도구를 잇고, 저장하지 않는 자리는 가운데다.
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    REQUIRE(scene.modes.Activate(TerrainEditMode::Id));
    CHECK(scene.Mode()->Tool() == TerrainToolKind::Mirror);
    CHECK(scene.Point() == MirrorTestCenter);
    CHECK(scene.HasNoLogs());
}

// 대상 지형이 바뀌면 앞 지형의 자리를 쓰지 않는다.
TEST(TerrainMirrorMode_NewTargetCenters) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MirrorScene scene(env);
    REQUIRE(scene.StartMirror(env));
    TerrainEditMode& mode = *scene.Mode();
    const Guid first = scene.tools.guid;
    const Guid second = scene.tools.AddTerrain();
    REQUIRE(!(second == Guid{}) && scene.Settle());
    REQUIRE(scene.SetPoint(MirrorTestPoint));
    const usize undo = scene.Settings().UndoCount();
    REQUIRE(mode.SetTerrain(second));
    CHECK(scene.Point() == MirrorTestCenter);

    REQUIRE(scene.SetPoint(MirrorTestPoint));
    REQUIRE(mode.SetTool(TerrainToolKind::Sculpt));
    REQUIRE(mode.SetTerrain(first));
    CHECK(scene.Point() == Vec2d());
    REQUIRE(mode.SetTool(TerrainToolKind::Mirror));
    CHECK(scene.Point() == MirrorTestCenter);
    CHECK(scene.Settings().UndoCount() == undo + 1);
    CHECK(scene.HasNoLogs());
}

TEST(TerrainMirrorMode_GizmoAxis) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MirrorScene scene(env);
    REQUIRE(scene.StartMirror(env));
    TerrainMirrorTool& mirror = *scene.Mirror();
    REQUIRE(scene.SetPoint(MirrorTestPoint));
    // 고른 좌표계와 상관없이 지형의 축이다. +에서 -로 옮기면 반대로 향한다. 자리는 선의 가운데다.
    const Vec3d lift(0.0, 0.0, TerrainMirrorTool::GizmoLift);
    const struct {
        TerrainMirrorOperation operation;
        bool splitsX;
        double side;
    } cases[] = {{TerrainMirrorOperation::MinusXToPlusX, true, 1.0},
                 {TerrainMirrorOperation::PlusXToMinusX, true, -1.0},
                 {TerrainMirrorOperation::MinusYToPlusY, false, 1.0},
                 {TerrainMirrorOperation::PlusYToMinusY, false, -1.0},
                 {TerrainMirrorOperation::RotateMinusXToPlusX, true, 1.0},
                 {TerrainMirrorOperation::RotatePlusXToMinusX, true, -1.0},
                 {TerrainMirrorOperation::RotateMinusYToPlusY, false, 1.0},
                 {TerrainMirrorOperation::RotatePlusYToMinusY, false, -1.0}};
    for (const auto& next : cases) {
        REQUIRE(scene.SetOperation(next.operation));
        const Vec2d place = next.splitsX ? Vec2d(MirrorTestPoint.x, MirrorTestCenter.y)
                                         : Vec2d(MirrorTestCenter.x, MirrorTestPoint.y);
        for (const EditorViewportGizmoSpace space :
             {EditorViewportGizmoSpace::World, EditorViewportGizmoSpace::Local}) {
            const auto frame = mirror.Frame(space);
            REQUIRE(frame);
            CHECK(IsMirrorNear(frame->origin, scene.Ground(place) + lift));
            CHECK(IsMirrorNear(frame->axisX, Vec3d(next.side, 0.0, 0.0)));
            CHECK(IsMirrorNear(frame->axisY, Vec3d(0.0, next.side, 0.0)));
            CHECK(IsMirrorNear(frame->axisZ, Vec3d(0.0, 0.0, 1.0)));
        }

        CHECK(mirror.AllowsPart(EditorViewportGizmoPart::TranslateX) == next.splitsX);
        CHECK(mirror.AllowsPart(EditorViewportGizmoPart::TranslateY) != next.splitsX);
        for (const EditorViewportGizmoPart part :
             {EditorViewportGizmoPart::TranslateZ, EditorViewportGizmoPart::TranslateXY,
              EditorViewportGizmoPart::TranslateScreen, EditorViewportGizmoPart::RotateZ,
              EditorViewportGizmoPart::ScaleX}) {
            CHECK(!mirror.AllowsPart(part));
        }
    }

    CHECK(mirror.ModeFor(EditorViewportGizmoMode::Rotate) == EditorViewportGizmoMode::Translate);
    CHECK(mirror.ModeFor(EditorViewportGizmoMode::Scale) == EditorViewportGizmoMode::Translate);
    CHECK(mirror.ModeFor(EditorViewportGizmoMode::Select) == EditorViewportGizmoMode::Select);

    // 지형 밖의 자리도 gizmo로 되돌려 올 수 있다. 땅이 없어 높이는 0이다.
    REQUIRE(scene.SetOperation(TerrainMirrorOperation::MinusXToPlusX));
    for (const double far : {-1000.0, 1.0e15}) {
        REQUIRE(scene.SetPoint(Vec2d(far, 0.0)));
        CHECK(mirror.Frame(EditorViewportGizmoSpace::World).HasValue());
        CHECK(!mirror.HasLine());
    }
}

// 끌기 하나가 도구 문서의 undo 하나다. 나누는 축만 움직이고, Esc는 되돌린다.
TEST(TerrainMirrorMode_GizmoDrag) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MirrorScene scene(env);
    REQUIRE(scene.StartMirror(env));
    TerrainMirrorTool& mirror = *scene.Mirror();
    const usize undo = scene.Settings().UndoCount();
    const usize level = scene.Level().UndoCount();
    // 정점 사이가 100 cm다.
    const EditorViewportGizmoDelta delta{.translation = Vec3d(250.0, 900.0, 300.0)};
    const Vec2d moved(MirrorTestCenter.x + 2.5, MirrorTestCenter.y);
    CHECK(!mirror.Apply(delta));
    mirror.Cancel();
    REQUIRE(mirror.Begin(EditorViewportGizmoPart::TranslateX, {}));
    CHECK(!mirror.Begin(EditorViewportGizmoPart::TranslateX, {}));
    // 옮긴 거리는 시작한 자리에서 잰다.
    CHECK(mirror.Apply(delta) && mirror.Apply(delta));
    CHECK(scene.Point() == moved);
    // 끄는 동안에는 적용하지도 가운데로 옮기지도 않는다.
    CHECK(scene.Key(MirrorTestEnter));
    scene.Mode()->RecenterMirror();
    CHECK(scene.Point() == moved && scene.Level().UndoCount() == level);
    mirror.End();
    CHECK(!mirror.IsDragging());
    CHECK(scene.Settings().UndoCount() == undo + 1);
    CHECK(scene.Settings().NextUndoTitle() == StringView("Move Mirror Point"));

    REQUIRE(mirror.Begin(EditorViewportGizmoPart::TranslateX, {}));
    CHECK(mirror.Apply(delta));
    CHECK(scene.Point() == Vec2d(moved.x + 2.5, moved.y));
    CHECK(scene.Key(MirrorTestEscape));
    CHECK(!mirror.IsDragging() && scene.Point() == moved);
    CHECK(scene.Settings().UndoCount() == undo + 1);
    CHECK(!scene.Key(MirrorTestEscape));

    // 끄는 동안 도구를 바꾸면 거기까지 확정한다.
    REQUIRE(scene.SetOperation(TerrainMirrorOperation::PlusYToMinusY));
    REQUIRE(mirror.Begin(EditorViewportGizmoPart::TranslateY, {}));
    CHECK(mirror.Apply({.translation = Vec3d(250.0, -300.0, 0.0)}));
    CHECK(scene.Point() == Vec2d(moved.x, moved.y - 3.0));
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Sculpt));
    CHECK(!scene.Settings().IsOpen());
    CHECK(scene.Point() == Vec2d(moved.x, moved.y - 3.0));
    REQUIRE(scene.Settings().Undo());
    CHECK(scene.Point() == moved);
}

// Enter 한 번이 레벨의 undo 하나다.
TEST(TerrainMirrorMode_ApplyIsOneUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MirrorScene scene(env);
    REQUIRE(scene.StartMirror(env));
    // 점 10.5의 선은 정점 11이다. 18은 4의 값을 받는다.
    const IntVec2 source(4, 3);
    const IntVec2 target(18, 3);
    const int32 from = scene.Height(source);
    const int32 before = scene.Height(target);
    REQUIRE(from != before);
    const usize undo = scene.Level().UndoCount();
    const usize settings = scene.Settings().UndoCount();

    editor::EditorViewportKey control = MirrorTestEnter;
    control.modifiers.control = true;
    CHECK(!scene.Key(control));
    CHECK(!scene.Key({.key = input::Key::End, .down = true}));
    CHECK(scene.Level().UndoCount() == undo);

    CHECK(scene.Key(MirrorTestEnter));
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Terrain Editing: Mirror Terrain"));
    REQUIRE(scene.Settle());
    CHECK(scene.Height(target) == from && scene.Height(source) == from);
    CHECK(scene.Settings().UndoCount() == settings);

    // 누르고 있는 키는 되풀이하지 않는다.
    editor::EditorViewportKey repeated = MirrorTestEnter;
    repeated.repeat = true;
    CHECK(scene.Key(repeated));
    CHECK(scene.Level().UndoCount() == undo + 1);
    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(scene.Height(target) == before);

    // 고른 방식과 자리를 쓴다. 선 6의 +Y 쪽을 -Y로 옮기면 (4, 2)가 (4, 10)을 받는다.
    REQUIRE(scene.SetOperation(TerrainMirrorOperation::PlusYToMinusY));
    REQUIRE(scene.SetPoint(Vec2d(0.0, 6.0)));
    const IntVec2 far(18, 9);
    const int32 other = scene.Height(IntVec2(4, 10));
    const int32 kept = scene.Height(far);
    REQUIRE(scene.Height(IntVec2(4, 2)) != other);
    CHECK(scene.Key(MirrorTestEnter));
    REQUIRE(scene.Settle());
    CHECK(scene.Height(IntVec2(4, 2)) == other && scene.Height(target) == kept);
    CHECK(scene.Height(far) == kept);
    CHECK(scene.blocks.IsEmpty());
    CHECK(scene.HasNoLogs());
}

TEST(TerrainMirrorMode_ApplyRefusals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MirrorScene scene(env);
    REQUIRE(scene.StartMirror(env));
    TerrainEditMode& mode = *scene.Mode();
    World& world = scene.tools.setup.GetWorld();
    const Guid layer = scene.tools.target->EditLayer();
    const usize undo = scene.Level().UndoCount();
    // 끝 줄과 지형 밖에는 선이 없다.
    for (const double line : {0.0, 21.0, -5.0, 40.0}) {
        REQUIRE(scene.SetPoint(Vec2d(line, MirrorTestCenter.y)));
        CHECK(!mode.CanApplyMirror());
        scene.blocks.Clear();
        CHECK(scene.Key(MirrorTestEnter));
        REQUIRE(scene.blocks.Size() == 1);
        CHECK(scene.blocks[0] == TerrainEditBlock::NoMirrorLine);
    }

    // layer가 먼저다. 단추는 켜져 있고 까닭을 알린다.
    REQUIRE(scene.SetPoint(MirrorTestPoint));
    scene.blocks.Clear();
    REQUIRE(SetTerrainEditLayerLocked(world, scene.Owner(), layer, true));
    CHECK(mode.CanApplyMirror());
    CHECK(scene.Key(MirrorTestEnter));
    // 잠긴 layer는 숨길 수 없으므로 풀고 숨긴다.
    REQUIRE(SetTerrainEditLayerLocked(world, scene.Owner(), layer, false));
    REQUIRE(SetTerrainEditLayerVisible(world, scene.Owner(), layer, false));
    CHECK(scene.Key(MirrorTestEnter));
    REQUIRE(scene.blocks.Size() == 2);
    CHECK(scene.blocks[0] == TerrainEditBlock::LayerLocked);
    CHECK(scene.blocks[1] == TerrainEditBlock::LayerHidden);
    REQUIRE(SetTerrainEditLayerVisible(world, scene.Owner(), layer, true));

    scene.block = EditorModeBlock::Tryout;
    CHECK(!mode.CanApplyMirror() && !scene.Key(MirrorTestEnter));
    CHECK(mode.GizmoTarget() == nullptr);
    mode.RecenterMirror();
    CHECK(scene.Point() == MirrorTestPoint);
    CHECK(scene.Level().UndoCount() == undo && scene.blocks.Size() == 2);
}

// 다른 편집이 열려 있으면 경고 한 줄만 남기고 바꾸지 않는다. 되돌린 것이 없으므로 오류는 없다.
TEST(TerrainMirrorMode_ApplyWhileBusy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MirrorScene scene(env);
    REQUIRE(scene.StartMirror(env));
    const usize undo = scene.Level().UndoCount();
    {
        editor::TransactionScope other(scene.Level(), "Other");
        REQUIRE(other.IsOpen());
        CHECK(scene.Key(MirrorTestEnter));
        CHECK(scene.tools.setup.EditorWarnings() == 1);
        CHECK(scene.tools.setup.EditorErrors() == 0);
    }

    CHECK(scene.Level().UndoCount() == undo);
    CHECK(scene.Key(MirrorTestEnter));
    CHECK(scene.Level().UndoCount() == undo + 1);
}

// 누름은 먹기만 하고 아무것도 고르지 않는다. 붓이 없어 크기 키와 끌기도 하는 일이 없다.
TEST(TerrainMirrorMode_PressDoesNothing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MirrorScene scene(env);
    REQUIRE(scene.StartMirror(env));
    TerrainEditMode& mode = *scene.Mode();
    const usize undo = scene.Level().UndoCount();
    const usize settings = scene.Settings().UndoCount();
    for (const IntVec2 key : {IntVec2(1, 1), IntVec2(0, 5)}) {
        CHECK(scene.Press(scene.At(key)));
        scene.Drag(scene.At(IntVec2(2, 1)));
        scene.Release(scene.At(IntVec2(2, 1)));
    }

    CHECK(!mode.AllowsSelection(scene.Owner()));
    CHECK(scene.Level().UndoCount() == undo && scene.blocks.IsEmpty());
    REQUIRE(mode.SetTool(TerrainToolKind::Mask));
    CHECK(mode.AllowsSelection(scene.Owner()));
    REQUIRE(mode.SetTool(TerrainToolKind::Mirror));

    const float radius = scene.Values().brushRadius;
    const int32 size = scene.ComponentBrush();
    mode.StepBrushSize(1);
    mode.StepBrushFalloff(1);
    mode.StepBrushStrength(1);
    CHECK(!scene.Press(scene.SizingAt()));
    CHECK(scene.Values().brushRadius == radius && scene.ComponentBrush() == size);
    CHECK(scene.Settings().UndoCount() == settings);
    CHECK(scene.HasNoLogs());
}

TEST(TerrainMirrorMode_DrawsPlane) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MirrorScene scene(env);
    REQUIRE(scene.StartMirror(env));
    editor::SceneViewElements elements(env.allocator);
    const auto draw = [&]() noexcept {
        elements.Clear();
        EditorModeCall call(scene.modes);
        CHECK(call.Mode()->AppendElements(*scene.view, elements));
        return elements.Lines(render::RenderDepthGroup::World);
    };
    const double ground = scene.Ground(MirrorTestCenter).z;
    const double reach = TerrainMirrorPreview::HalfHeight * scene.tools.target->Frame()->scale.z;
    // 가운데 X의 월드 자리는 0이고, Y는 지형의 끝에서 끝이다.
    double low = 0.0;
    double high = 0.0;
    REQUIRE(!draw().IsEmpty());
    for (const render::RenderSimpleLine& line : draw()) {
        CHECK(math::Abs(line.start.x) < MirrorTestTolerance);
        CHECK(math::Abs(line.end.x) < MirrorTestTolerance);
        CHECK(math::Abs(line.start.z - ground) <= reach + MirrorTestTolerance);
        low = math::Min(low, line.start.y);
        high = math::Max(high, line.end.y);
    }

    CHECK(math::Abs(low + 700.0) < MirrorTestTolerance);
    CHECK(math::Abs(high - 700.0) < MirrorTestTolerance);

    REQUIRE(scene.SetOperation(TerrainMirrorOperation::MinusYToPlusY));
    for (const render::RenderSimpleLine& line : draw()) {
        CHECK(math::Abs(line.start.y) < MirrorTestTolerance);
    }

    scene.block = EditorModeBlock::Tryout;
    CHECK(draw().IsEmpty());
}

TEST(TerrainMirrorPreview_Lines) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TerrainMirrorPreview::Desc desc;
    desc.frame.scale = Vec3d(100.0, 100.0, 100.0);
    desc.line = 9.0;
    desc.to = 126.0;
    desc.ground = 5.0;
    CHECK(TerrainMirrorPreview::Columns(desc) == 6 && TerrainMirrorPreview::Rows(desc) == 10);
    editor::SceneViewElements elements(env.allocator);
    REQUIRE(TerrainMirrorPreview::Append(desc, elements));
    const auto lines = elements.Lines(render::RenderDepthGroup::World);
    // 양 끝을 넣은 세로 7과 가로 11이다. 테두리 넷만 밝다.
    REQUIRE(lines.Size() == 18);
    CHECK(elements.Lines(render::RenderDepthGroup::Foreground).IsEmpty());
    const uint32 border = lines[0].color;
    usize borders = 0;
    for (const render::RenderSimpleLine& line : lines) {
        borders += line.color == border ? 1 : 0;
        CHECK(line.start.x == 900.0 && line.end.x == 900.0);
        CHECK(line.start.y >= 0.0 && line.end.y <= 12600.0 + MirrorTestTolerance);
        CHECK(line.start.z >= -9500.0 - MirrorTestTolerance);
        CHECK(line.end.z <= 10500.0 + MirrorTestTolerance);
    }

    CHECK(borders == 4);

    // 칸이 정사각형에 가깝게 높이의 칸 수가 scale을 따른다. 수는 상한을 넘지 않는다.
    desc.frame.scale.z = -200.0;
    CHECK(TerrainMirrorPreview::Rows(desc) == 20);
    desc.frame.scale.z = 1.0e12;
    desc.to = 1.0e9;
    CHECK(TerrainMirrorPreview::Rows(desc) == TerrainMirrorPreview::MaxCells);
    CHECK(TerrainMirrorPreview::Columns(desc) == TerrainMirrorPreview::MaxCells);
    desc.frame.scale.x = 0.0;
    desc.to = desc.from;
    CHECK(TerrainMirrorPreview::Rows(desc) == 2 && TerrainMirrorPreview::Columns(desc) == 1);
}

} // namespace rocks::test::terrain_editor::mirror_mode_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
