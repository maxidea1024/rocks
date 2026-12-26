// Splines 도구의 끌기 시험이다(Docs/Design/Terrain 8.12.5절, 8.12.8절 TN10a4 — 에디터 데이터 빌드):
// gizmo로 옮기기와 돌리기, 취소, 끄는 동안의 undo, Alt 복제, 접선 손잡이.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportCamera.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <Object/ObjectRegistry.h>
#include <TerrainTools/Spline/TerrainSplineIndices.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

#include "../../../Developer/TerrainTools/Tests/TerrainTestSplineMeshes.h"
#include "../../../Runtime/Terrain/Tests/TerrainSplineSocketTestSupport.h"
#include "../Private/Tools/Spline/TerrainSplineEditing.h"
#include "../Private/Tools/Spline/TerrainSplineHandles.h"
#include "../Private/Tools/Spline/TerrainSplineSelection.h"
#include "TerrainSplineModeTestSupport.h"

namespace rocks::test::terrain_editor::spline_drag_tests_file {

using namespace rocks::test::terrain_spline;
using namespace spline_mode_support;

namespace {

constexpr double SplineDragLength = 200.0;
constexpr double SplineDragDegrees = 0.01;
constexpr EditorViewportModifiers SplineDragAlt{.alt = true};
// 접선 시험의 접선 길이(cm)다. 두 손잡이가 떨어져 보인다.
constexpr float SplineDragTangent = 600.0f;

struct SplineDragScene : SplineModeScene {
    using SplineModeScene::SplineModeScene;

    bool Begin(EditorViewportGizmoPart part, const EditorViewportModifiers& held = {}) noexcept {
        return SplineDrag() != nullptr && SplineDrag()->Begin(part, held);
    }

    bool Move(const Vec3d& moved) noexcept {
        EditorViewportGizmoDelta delta;
        delta.translation = moved;
        return SplineDrag()->Apply(delta);
    }

    bool Turn(double degrees) noexcept {
        EditorViewportGizmoDelta delta;
        delta.rotation = Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), math::DegreesToRadians(degrees));
        return SplineDrag()->Apply(delta);
    }

    bool HasPreview() noexcept {
        return WithSplines([](TerrainSplinesComponent& component) noexcept {
                   return component.HasToolPreview();
               })
            .Value();
    }

    // Alt로 끈다. 방향이 정해지기까지 걸음을 모은다.
    void Copy(const Vec3d& moved) noexcept {
        CHECK(Begin(EditorViewportGizmoPart::TranslateX, SplineDragAlt));
        for (int32 step = 0; step <= TerrainSplineDrag::CopyDelaySteps; ++step) {
            CHECK(Move(moved));
        }
    }

    bool End() noexcept {
        SplineDrag()->End();
        return Settle();
    }

    // 지형 가운데를 비스듬히 내려다보는 원근 화면이고 접선 손잡이가 보인다.
    bool LookDown() noexcept {
        view->SetViewportType(editor::EditorViewportType::Perspective);
        editor::EditorViewportCamera camera = view->Navigation().Camera();
        camera.perspective.location = Vec3d(0.0, -2400.0, 2400.0);
        camera.perspective.rotation = Rotator<double>(-50.0, 90.0, 0.0);
        gizmo.mode = EditorViewportGizmoMode::Scale;
        return view->Navigation().SetCamera(camera).IsOk();
    }

    // 점 0에서 segment 0의 시작 손잡이까지다. 길이가 length일 때의 자리다.
    Vec3d HandleAt(double length) noexcept {
        const Optional<TerrainSplineEdit> edit = Open();
        const TerrainSplinePointValues& point = edit->Network().points[0];
        return edit->ComponentToWorld().TransformPoint(point.location +
                                                       point.rotation.Vector() * (length * 0.5));
    }

    Optional<input::MouseCursor> CursorAt(const EditorViewportPointer& pointer) noexcept {
        EditorModeCall call(modes);
        return call.Mode()->Cursor(*view, pointer);
    }
};

// 점 1에 세 방향 socket의 메시를 놓고 그 점을 고른, 모드의 것과 따로인 끌기다. 메시의 답은 시험이
// 정한다.
constexpr double SplineSocketReach = 100.0;

struct SplineSocketDrag {
    explicit SplineSocketDrag(SplineDragScene& scene) noexcept {
        const auto intern = [&](StringView text) noexcept {
            auto name = scene.tools.setup.GetWorld().Objects().Names()->TryIntern(text);
            CHECK(name);
            return name ? name.Value() : Name();
        };
        east = intern("East");
        north = intern("North");
        west = intern("West");
        TerrainSplineMeshInfo info;
        auto selection = SharedPtr<TerrainSplineSelection>::TryMake(TerrainAllocator());
        if (!selection ||
            !info.sockets.TryPushBack(
                SplineTestSocket(north, Vec3d(0.0, SplineSocketReach, 0.0), 90.0)) ||
            !info.sockets.TryPushBack(SplineTestSocket(east, Vec3d(SplineSocketReach, 0.0, 0.0))) ||
            !info.sockets.TryPushBack(
                SplineTestSocket(west, Vec3d(-SplineSocketReach, 0.0, 0.0), 180.0)) ||
            !meshes.Set(SplineCrossing, Move(info)) ||
            !scene.Edit([](TerrainSplineEdit& edit) noexcept {
                TerrainSplinePointValues values = edit.Network().points[1];
                values.rotation = Rotator<double>();
                return SetSplineTestMesh(values, SplineCrossing) && edit.SetPoint(1, values).IsOk();
            })) {
            return;
        }

        selection.Value()->terrain = scene.tools.guid;
        if (!selection.Value()->points.TryPushBack(scene.Point(1))) {
            return;
        }

        auto madeEditing = UniquePtr<TerrainSplineEditing>::TryMake(
            TerrainAllocator(), *scene.tools.target, meshes, Move(selection.Value()));
        if (!madeEditing) {
            return;
        }

        editing = Move(madeEditing.Value());
        auto madeDrag = UniquePtr<TerrainSplineDrag>::TryMake(TerrainAllocator(),
                                                              *scene.tools.target, *editing);
        ready = madeDrag.IsOk();
        if (ready) {
            drag = Move(madeDrag.Value());
        }
    }

    // 끄는 동안의 segment 0이다. 점 1이 그 끝이다.
    TerrainSplineSegmentValues End() const noexcept {
        CHECK(drag->Edited() != nullptr);
        return drag->Edited() != nullptr ? drag->Edited()->Network().segments[0]
                                         : TerrainSplineSegmentValues{};
    }

    Name east;
    Name north;
    Name west;
    TerrainFakeSplineMeshes meshes;
    UniquePtr<TerrainSplineEditing> editing;
    UniquePtr<TerrainSplineDrag> drag;
    bool ready = false;
};

} // namespace

TEST(TerrainSplineDrag_MovesPoints) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineDragScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceRoad());
    REQUIRE(scene.SplineDrag() != nullptr);
    const Vec3d start = scene.WorldOf(0);
    const Vec3d end = scene.WorldOf(1);
    const auto frame = scene.SplineDrag()->Frame(EditorViewportGizmoSpace::World);
    REQUIRE(frame);
    CHECK(IsSplineAt(frame->origin, end) && frame->axisX == Vec3d::UnitX());
    // 크기 부위는 없다.
    CHECK(!scene.SplineDrag()->AllowsPart(EditorViewportGizmoPart::ScaleX));
    CHECK(scene.SplineDrag()->AllowsPart(EditorViewportGizmoPart::RotateZ));

    // 끄는 동안 레벨은 그대로고 놓을 때 undo 하나다.
    const Vec3d moved(0.0, SplineDragLength, SplineDragLength);
    const usize undo = scene.Level().UndoCount();
    REQUIRE(scene.Begin(EditorViewportGizmoPart::TranslateYZ) && scene.Move(moved * 0.5));
    CHECK(scene.HasPreview() && IsSplineAt(scene.WorldOf(1), end));
    CHECK(scene.Settle() && scene.Level().UndoCount() == undo);
    REQUIRE(scene.Move(moved));
    const auto dragged = scene.SplineDrag()->Frame(EditorViewportGizmoSpace::World);
    REQUIRE(dragged);
    CHECK(IsSplineAt(dragged->origin, end + moved));
    REQUIRE(scene.End());
    CHECK(!scene.HasPreview() && scene.Level().UndoCount() == undo + 1);
    CHECK(IsSplineAt(scene.WorldOf(1), end + moved) && IsSplineAt(scene.WorldOf(0), start));
    REQUIRE(scene.Undo());
    CHECK(IsSplineAt(scene.WorldOf(1), end) && scene.Shows({scene.Point(1)}));

    // Esc는 되돌린다. 뒤의 걸음과 놓음은 아무 일도 없다.
    REQUIRE(scene.Begin(EditorViewportGizmoPart::TranslateX) && scene.Move(moved));
    CHECK(scene.Key(input::Key::Escape) && !scene.HasPreview());
    CHECK(!scene.Move(moved) && scene.End());
    CHECK(IsSplineAt(scene.WorldOf(1), end) && scene.Level().UndoCount() == undo);

    // 움직이지 않고 놓으면 기록이 없다.
    REQUIRE(scene.Begin(EditorViewportGizmoPart::TranslateX) && scene.End());
    CHECK(scene.Level().UndoCount() == undo);

    // 고른 점이 없으면 gizmo도 없다.
    REQUIRE(scene.Click(scene.AtSegment(0)));
    CHECK(!scene.SplineDrag()->Frame(EditorViewportGizmoSpace::World));
    CHECK(!scene.Begin(EditorViewportGizmoPart::TranslateX));
    CHECK(scene.HasNoLogs());
}

TEST(TerrainSplineDrag_TurnsPoints) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineDragScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceRoad());
    // 기운 점은 세운 축의 회전이 yaw와 roll로 나뉜다. 눕혀서 yaw만 본다.
    REQUIRE(scene.Edit([](TerrainSplineEdit& edit) noexcept {
        bool isSet = true;
        for (const uint32 point : {0u, 1u}) {
            TerrainSplinePointValues values = edit.Network().points[point];
            values.rotation.pitch = 0.0;
            values.rotation.roll = 0.0;
            isSet = isSet && edit.SetPoint(point, values).IsOk();
        }

        return isSet;
    }) && scene.Settle());
    REQUIRE(scene.Click(scene.AtPoint(0), SplineTestShift));
    const TerrainSplineNetwork before = scene.Network();
    REQUIRE(scene.Begin(EditorViewportGizmoPart::RotateZ));
    // 걸음은 누른 때부터의 회전이다. 쌓이지 않는다.
    CHECK(scene.Turn(10.0) && scene.Turn(30.0) && scene.End());
    const TerrainSplineNetwork after = scene.Network();
    for (usize point = 0; point < 2; ++point) {
        const double turned = Rotator<double>::NormalizeAxis(after.points[point].rotation.yaw -
                                                             before.points[point].rotation.yaw);
        CHECK(math::Abs(turned - 30.0) <= SplineDragDegrees);
        CHECK(IsSplineAt(after.points[point].location, before.points[point].location));
    }

    REQUIRE(scene.Undo());
    CHECK(math::Abs(scene.Network().points[0].rotation.yaw - before.points[0].rotation.yaw) <=
          SplineDragDegrees);

    // 기울기는 한계에서 멈춘다.
    REQUIRE(scene.Begin(EditorViewportGizmoPart::RotateY));
    EditorViewportGizmoDelta tilt;
    tilt.rotation = Quatd::FromUnitAxisAngle(Vec3d::UnitY(), math::DegreesToRadians(-120.0));
    CHECK(scene.SplineDrag()->Apply(tilt) && scene.End());
    CHECK(math::Abs(scene.Network().points[0].rotation.pitch) <= TerrainSplineDrag::MaxTilt);
    CHECK(math::Abs(scene.Network().points[0].rotation.pitch) >= 80.0);
    CHECK(scene.HasNoLogs());
}

// 끄는 동안 undo가 레벨을 바꾸면 끌던 사본이 낡는다. 다음 프레임에 취소한다.
TEST(TerrainSplineDrag_StopsAfterUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineDragScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceBend());
    REQUIRE(scene.Click(scene.AtPoint(0)));
    REQUIRE(scene.Begin(EditorViewportGizmoPart::TranslateX) &&
            scene.Move(Vec3d(SplineDragLength, 0.0, 0.0)));
    REQUIRE(scene.Undo());
    CHECK(!scene.HasPreview() && !scene.SplineDrag()->IsDragging());
    CHECK(!scene.Move(Vec3d(SplineDragLength, 0.0, 0.0)));

    // 도구를 바꿔도 취소한다.
    REQUIRE(scene.Redo() && scene.Click(scene.AtPoint(0)));
    const Vec3d start = scene.WorldOf(0);
    REQUIRE(scene.Begin(EditorViewportGizmoPart::TranslateX) &&
            scene.Move(Vec3d(SplineDragLength, 0.0, 0.0)));
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Select) && scene.Settle());
    CHECK(!scene.HasPreview() && IsSplineAt(scene.WorldOf(0), start));
    CHECK(scene.HasNoLogs());
}

TEST(TerrainSplineDrag_AltDuplicates) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineDragScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceRoad());
    const Vec3d start = scene.WorldOf(0);
    const Vec3d end = scene.WorldOf(1);
    const ObjectHandle chosen = scene.Point(1);
    usize undo = scene.Level().UndoCount();

    // 이웃의 반대쪽으로 끌면 끝에서 잇는다.
    const Vec3d outward(SplineDragLength, 0.0, 0.0);
    scene.Copy(outward);
    CHECK(scene.HasCounts(2, 1) && scene.HasPreview());
    REQUIRE(scene.End());
    REQUIRE(scene.HasCounts(3, 2));
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(IsSplineAt(scene.WorldOf(1), end) && IsSplineAt(scene.WorldOf(2), end + outward));
    CHECK(scene.Shows({scene.Point(2)}));
    REQUIRE(scene.Undo());
    CHECK(scene.HasCounts(2, 1) && scene.Shows({chosen}));

    // 이웃 쪽으로 끌면 그 segment를 나눈다.
    const Vec3d inward(-3.0 * SplineDragLength, 0.0, 0.0);
    undo = scene.Level().UndoCount();
    scene.Copy(inward);
    REQUIRE(scene.End());
    REQUIRE(scene.HasCounts(3, 2));
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(IsSplineAt(scene.WorldOf(0), start) && IsSplineAt(scene.WorldOf(1), end));
    CHECK(IsSplineAt(scene.WorldOf(2), end + inward));
    const TerrainSplineNetwork split = scene.Network();
    CHECK(split.segments[0].startPoint == 0 && split.segments[0].endPoint == 2);
    CHECK(split.segments[1].startPoint == 2 && split.segments[1].endPoint == 1);

    // 방향이 정해지기 전에 놓으면 복제하지 않는다.
    undo = scene.Level().UndoCount();
    REQUIRE(scene.Begin(EditorViewportGizmoPart::TranslateX, SplineDragAlt));
    CHECK(scene.Move(outward) && scene.End());
    CHECK(scene.HasCounts(3, 2) && scene.Level().UndoCount() == undo);
    CHECK(scene.HasNoLogs());
}

// 이어진 segment가 둘이면 끈 쪽의 것을 나누고, 하나도 없으면 새 점을 잇는다.
TEST(TerrainSplineDrag_AltPicksSegment) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineDragScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceBend());
    REQUIRE(scene.Click(scene.AtPoint(1)));
    for (const uint32 segment : {0u, 1u}) {
        const uint32 neighbor = segment == 0 ? 0 : 2;
        const Vec3d toward = (scene.WorldOf(neighbor) - scene.WorldOf(1)) * 0.5;
        scene.Copy(Vec3d(toward.x, toward.y, 0.0));
        REQUIRE(scene.End() && scene.HasCounts(4, 3));
        const TerrainSplineNetwork split = scene.Network();
        CHECK(split.segments[segment].endPoint == 3);
        CHECK(split.segments[segment + 1].startPoint == 3);
        REQUIRE(scene.Undo() && scene.HasCounts(3, 2));
    }

    REQUIRE(scene.Click(scene.At(SplineTestEmpty)));
    REQUIRE(scene.Click(scene.At(SplineTestEmpty), SplineTestControl) && scene.HasCounts(4, 2));
    const Vec3d lone = scene.WorldOf(3);
    const Vec3d moved(SplineDragLength, 0.0, 0.0);
    scene.Copy(moved);
    REQUIRE(scene.End() && scene.HasCounts(5, 3));
    CHECK(IsSplineAt(scene.WorldOf(4), lone + moved));
    CHECK(scene.Network().segments[2].startPoint == 3);
    CHECK(scene.HasNoLogs());
}

// 돌리고 늘인 지형에서도 누른 자리에 놓이고 World의 거리만큼 움직인다.
TEST(TerrainSplineDrag_TurnedTerrain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineDragScene scene(env);
    REQUIRE(scene.StartSplines(env));
    World& world = scene.tools.setup.GetWorld();
    {
        auto unrecorded = scene.Level().BeginUnrecorded();
        REQUIRE(unrecorded);
        const auto root = world.With<Actor>(
            scene.Owner(), [](Actor& actor) noexcept { return actor.RootComponent(); });
        REQUIRE(root);
        REQUIRE(world.With<SceneComponent>(root.Value(), [](SceneComponent& component) noexcept {
            Transform frame = component.RelativeTransform();
            frame.rotation = Rotator<double>(0.0, 30.0, 0.0).ToQuaternion();
            frame.scale.x *= 1.5;
            return component.SetRelativeTransform(frame);
        }));
    }

    REQUIRE(scene.Settle());
    const Optional<Transform> frame =
        scene.tools.setup.Subsystem().TerrainToWorld(scene.tools.guid);
    REQUIRE(frame);
    const auto isBelow = [](const Vec3d& point, const Vec3d& wanted) noexcept {
        return IsSplineAt(Vec3d(point.x, point.y, 0.0), Vec3d(wanted.x, wanted.y, 0.0));
    };
    const Vec3d first = frame->TransformPoint(Vec3d(5.0, 5.0, 0.0));
    const Vec3d second = frame->TransformPoint(Vec3d(12.0, 8.0, 0.0));
    REQUIRE(scene.Click(scene.AtWorld(first), SplineTestControl) && scene.Narrow());
    REQUIRE(scene.Click(scene.AtWorld(second), SplineTestControl) && scene.HasCounts(2, 1));
    CHECK(isBelow(scene.WorldOf(0), first) && isBelow(scene.WorldOf(1), second));

    const Vec3d start = scene.WorldOf(1);
    const Vec3d moved(SplineDragLength, -SplineDragLength, 0.0);
    REQUIRE(scene.Begin(EditorViewportGizmoPart::TranslateXY) && scene.Move(moved));
    REQUIRE(scene.End());
    CHECK(IsSplineAt(scene.WorldOf(1), start + moved));
    CHECK(scene.HasNoLogs());
}

TEST(TerrainSplineDrag_PullsTangents) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineDragScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceRoad());
    REQUIRE(scene.Edit([](TerrainSplineEdit& edit) noexcept {
        TerrainSplineSegmentValues values = edit.Network().segments[0];
        values.startTangentLength = SplineDragTangent;
        values.endTangentLength = -SplineDragTangent;
        return edit.SetSegment(0, values).IsOk();
    }));
    REQUIRE(scene.Settle() && scene.Click(scene.AtSegment(0)));
    CHECK(scene.gizmo.mode == EditorViewportGizmoMode::Scale);

    // 위에서 본 화면에는 손잡이가 없다.
    const Vec3d handle = scene.HandleAt(SplineDragTangent);
    CHECK(!scene.CursorAt(scene.AtWorld(handle)));
    REQUIRE(scene.LookDown());
    CHECK(scene.CursorAt(scene.AtWorld(handle)) ==
          Optional<input::MouseCursor>(input::MouseCursor::Hand));
    editor::SceneViewElements elements(TerrainAllocator());
    CHECK(scene.Mode()->AppendElements(*scene.view, elements) &&
          !elements.Lines(render::RenderDepthGroup::Foreground).IsEmpty());

    // 손잡이는 길이의 절반이라, 끈 거리의 두 배가 길어진다.
    const usize undo = scene.Level().UndoCount();
    const Vec3d pulled = scene.HandleAt(SplineDragTangent + 2.0 * SplineDragLength);
    REQUIRE(scene.Press(scene.AtWorld(handle)));
    scene.Drag(scene.AtWorld(pulled));
    CHECK(scene.HasPreview() && scene.Level().UndoCount() == undo);
    CHECK(scene.Network().segments[0].startTangentLength == SplineDragTangent);
    scene.Release(scene.AtWorld(pulled));
    REQUIRE(scene.Settle());
    CHECK(!scene.HasPreview() && scene.Level().UndoCount() == undo + 1);
    const TerrainSplineNetwork after = scene.Network();
    CHECK(math::Abs(after.segments[0].startTangentLength -
                    (SplineDragTangent + 2.0 * SplineDragLength)) <= 2.0 * SplineTestTolerance);
    CHECK(after.segments[0].endTangentLength == -SplineDragTangent);
    CHECK(scene.Shows({scene.Segment(0)}));

    // 점을 지나도 부호가 바뀌지 않는다. Esc는 되돌리고, 놓음은 버린다.
    REQUIRE(scene.Undo());
    REQUIRE(scene.Press(scene.AtWorld(handle)));
    scene.Drag(scene.AtWorld(scene.HandleAt(-SplineDragTangent)));
    REQUIRE(scene.SplineDrag()->Edited() != nullptr);
    CHECK(scene.SplineDrag()->Edited()->Network().segments[0].startTangentLength > 0.0f);
    CHECK(scene.Key(input::Key::Escape) && !scene.HasPreview());
    scene.Release(scene.AtWorld(handle));
    CHECK(scene.Settle() && scene.Level().UndoCount() == undo);
    CHECK(scene.Network().segments[0].startTangentLength == SplineDragTangent);

    // 손잡이가 아닌 자리의 누름은 카메라의 것이다. 크기 방식이 아니어도 손잡이가 없다.
    CHECK(!scene.Press(scene.At(SplineTestEmpty)));
    scene.gizmo.mode = EditorViewportGizmoMode::Rotate;
    CHECK(!scene.Press(scene.AtWorld(handle)));
    CHECK(scene.HasNoLogs());
}

// 점을 옮기거나 돌리는 걸음마다 이웃을 가장 잘 보는 socket에 다시 붙는다. Alt로 만든 점은 메시를
// 받지 않는다.
TEST(TerrainSplineDrag_ChoosesSockets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineDragScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceRoad());
    SplineSocketDrag sockets(scene);
    REQUIRE(sockets.ready);
    const Vec3d along = scene.WorldOf(1) - scene.WorldOf(0);
    TerrainSplineDrag& drag = *sockets.drag;

    // 이웃은 서쪽에 있다. 점을 이웃의 남쪽으로 옮기면 북쪽에 있게 된다.
    EditorViewportGizmoDelta delta;
    REQUIRE(drag.Begin(EditorViewportGizmoPart::TranslateXY, {}));
    delta.translation = Vec3d(1.0, 0.0, 0.0);
    REQUIRE(drag.Apply(delta));
    CHECK(sockets.End().endSocket.name == sockets.west && sockets.End().endTangentLength > 0.0f);
    delta.translation = Vec3d(-along.x, -along.x - along.y, 0.0);
    REQUIRE(drag.Apply(delta));
    CHECK(sockets.End().endSocket.name == sockets.north && sockets.End().endTangentLength > 0.0f);
    // 메시가 없는 이웃의 끝은 그대로다.
    CHECK(sockets.End().startSocket.name.IsNone());
    drag.Cancel();
    CHECK(scene.Network().segments[0].endSocket.name.IsNone());

    // 왼쪽으로 90도 돌리면 서쪽은 점의 북쪽이다.
    REQUIRE(drag.Begin(EditorViewportGizmoPart::RotateZ, {}));
    delta.translation = Vec3d();
    delta.rotation = Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), math::HalfPi<double>);
    REQUIRE(drag.Apply(delta));
    CHECK(sockets.End().endSocket.name == sockets.north);
    drag.Cancel();

    REQUIRE(drag.Begin(EditorViewportGizmoPart::TranslateX, SplineDragAlt));
    delta = EditorViewportGizmoDelta();
    delta.translation = Vec3d(SplineDragLength, 0.0, 0.0);
    for (int32 step = 0; step <= TerrainSplineDrag::CopyDelaySteps; ++step) {
        REQUIRE(drag.Apply(delta));
    }

    REQUIRE(drag.Edited() != nullptr && drag.Edited()->Network().segments.Size() == 2);
    const TerrainSplineNetwork& copied = drag.Edited()->Network();
    CHECK(copied.points[1].HasMesh() && !copied.points[2].HasMesh());
    CHECK(copied.segments[1].startPoint == 1 &&
          copied.segments[1].startSocket.name == sockets.east);
    drag.Cancel();
}

// socket에 붙은 끝의 손잡이는 socket에서 그 앞쪽으로 나가고, 길이는 늘 양수다.
TEST(TerrainSplineDrag_PullsSocketTangents) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineDragScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceRoad());
    SplineSocketDrag sockets(scene);
    REQUIRE(sockets.ready);
    REQUIRE(scene.Edit([&](TerrainSplineEdit& edit) noexcept {
        TerrainSplineSegmentValues values = edit.Network().segments[0];
        values.endSocket =
            SplineTestSocket(sockets.west, Vec3d(-SplineSocketReach, 0.0, 0.0), 180.0);
        values.endTangentLength = -SplineDragTangent;
        return edit.SetSegment(0, values).IsOk();
    }));

    const Optional<TerrainSplineEdit> edit = scene.Open();
    TerrainSplineIndices chosen;
    REQUIRE(edit && chosen.segments.TryPushBack(0));
    Array<TerrainSplineHandle> handles(TerrainAllocator());
    REQUIRE(TerrainSplineHandle::Collect(*edit, chosen, handles) && handles.Size() == 2);
    const TerrainSplineHandle handle = handles[1];
    const Vec3d socket = scene.WorldOf(1) - Vec3d(SplineSocketReach, 0.0, 0.0);
    // 서쪽을 보는 socket에서 음수 길이라 동쪽에 있다.
    CHECK(handle.isEnd && IsSplineAt(handle.point, socket));
    CHECK(IsSplineAt(handle.position, socket + Vec3d(SplineDragTangent * 0.5, 0.0, 0.0)));

    const auto projection = editor::EditorViewportProjection::Make(
        scene.view->Navigation().Camera(), scene.view->PixelSize());
    REQUIRE(projection);
    TerrainSplineDrag& drag = *sockets.drag;
    REQUIRE(drag.BeginTangent(*projection, handle, scene.AtWorld(handle.position).pixel));
    drag.DragTangent(scene.AtWorld(handle.position + Vec3d(-SplineDragLength, 0.0, 0.0)).pixel);
    CHECK(sockets.End().endTangentLength == TerrainSplineDrag::MinTangent);
    drag.DragTangent(scene.AtWorld(handle.position + Vec3d(-SplineDragTangent, 0.0, 0.0)).pixel);
    CHECK(math::Abs(sockets.End().endTangentLength - SplineDragTangent) <=
          2.0 * SplineTestTolerance);
    drag.Cancel();
}

} // namespace rocks::test::terrain_editor::spline_drag_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
