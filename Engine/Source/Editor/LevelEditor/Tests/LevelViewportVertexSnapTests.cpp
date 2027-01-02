#include "../Private/Viewport/LevelViewportVertexSnap.h"
#include "LevelViewportSnapTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <World/Primitives/BoxComponent.generated.h>

// 정점 스냅의 규칙 시험이다(Docs/Design/RocksStrata 42.11절 6). 정점이 없는 상자 컴포넌트는 Actor의
// 자리가 점 하나라, 그것으로 고르는 규칙과 기다림, 점의 사라짐, 실제 패널의 끌기를 본다. 메시의
// 정점은 LevelViewportVertexSnapMeshTests.cpp가 본다.
#if ROCKS_WITH_EDITOR_DATA

namespace level_viewport_vertex_snap_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor_session_test;
using namespace rocks::level_viewport_test;

namespace {

constexpr double Tolerance = 1.0e-6;

bool IsNear(const Vec3d& left, const Vec3d& right, double tolerance = Tolerance) noexcept {
    return (left - right).Length() <= tolerance;
}

struct VertexScene : SnapScene {
    explicit VertexScene(AssetEnv& env) noexcept : SnapScene(env), vertex(env.allocator) {
        ready = ready && snap.Ignore(*drag.world, {}).IsOk();
    }

    // 정점이 없는 컴포넌트 하나를 단 Actor다.
    ObjectHandle AddPoint(const Vec3d& location) noexcept {
        const ObjectHandle actor = drag.Place(location);
        AddBox(actor);
        return actor;
    }

    void AddBox(ObjectHandle actor) noexcept {
        World& world = *drag.world;
        const ObjectHandle root = ViewportPanelRoot(world, actor);
        auto box = world.AddComponent<BoxComponent>(actor);
        REQUIRE(box);
        CHECK(world.With<SceneComponent>(box.Value(), [&](SceneComponent& value) noexcept {
            return value.AttachTo(root, AttachmentRules::KeepRelativeTransform(), {});
        }));
        world.FlushDeferredEditEffects();
    }

    Vec3d Step(EditorViewportGizmoPart part, const Vec3d& desired) noexcept {
        LevelVertexDrag step;
        step.part = part;
        step.pixel = pixel;
        step.desired = desired;
        return vertex.Snap(*drag.world, *projection, step, snap);
    }

    usize PointCount() noexcept {
        SceneViewElements out(drag.allocator);
        CHECK(vertex.Append(*drag.world, *projection, out));
        const auto points = out.Points(render::RenderDepthGroup::World);
        pointSize = points.IsEmpty() ? 0.0f : points[points.Size() - 1].size;
        return points.Size();
    }

    LevelViewportVertexSnap vertex;
    Vec2d pixel{};
    float pointSize = 0.0f;
};

} // namespace

// 축을 끌면 정점의 높이까지만 가고, 정점이 더 멀면 움직이지 않는다.
TEST(LevelViewportVertexSnap_AxisStopsAtTheVertex) {
    AssetEnv env;
    REQUIRE(env.Ready());
    VertexScene scene(env);
    REQUIRE(scene.ready);
    constexpr auto Part = EditorViewportGizmoPart::TranslateX;
    // 맞출 것이 없으면 커서를 따라간다.
    CHECK(scene.Step(Part, Vec3d(60.0, 0.0, 0.0)) == Vec3d(60.0, 0.0, 0.0));

    const ObjectHandle first = scene.AddPoint(Vec3d(100.0, 40.0, 30.0));
    CHECK(IsNear(scene.Step(Part, Vec3d(60.0, 0.0, 0.0)), Vec3d(100.0, 0.0, 0.0)));
    CHECK(scene.vertex.Shown() == first);
    CHECK(scene.Step(Part, Vec3d(40.0, 0.0, 0.0)) == Vec3d());
    // 지나온 정점은 보지 않는다.
    CHECK(scene.Step(Part, Vec3d(120.0, 0.0, 0.0)) == Vec3d());
    CHECK(scene.Step(Part, Vec3d(-60.0, 0.0, 0.0)) == Vec3d());
    // 움직이지 않은 걸음이다.
    CHECK(scene.Step(Part, Vec3d()) == Vec3d());

    const ObjectHandle second = scene.AddPoint(Vec3d(80.0, -20.0, 0.0));
    CHECK(IsNear(scene.Step(Part, Vec3d(60.0, 0.0, 0.0)), Vec3d(80.0, 0.0, 0.0)));
    CHECK(scene.vertex.Shown() == second);
    CHECK(IsNear(scene.Step(Part, Vec3d(90.0, 0.0, 0.0)), Vec3d(100.0, 0.0, 0.0)));
    CHECK(scene.vertex.Shown() == first);
}

// 평면을 끌면 끄는 방향으로 정점의 높이까지 간다.
TEST(LevelViewportVertexSnap_PlaneFollowsTheDirection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    VertexScene scene(env);
    REQUIRE(scene.ready);
    (void)scene.AddPoint(Vec3d(100.0, 60.0, 50.0));
    const Vec3d snapped = scene.Step(EditorViewportGizmoPart::TranslateXY, Vec3d(60.0, 60.0, 0.0));
    CHECK(IsNear(snapped, Vec3d(80.0, 80.0, 0.0)));
}

// 3 m 밖, 움직이는 것과 그 자식, 지운 Actor는 맞출 대상이 아니다.
TEST(LevelViewportVertexSnap_SkipsWhatCannotBeTaken) {
    AssetEnv env;
    REQUIRE(env.Ready());
    VertexScene scene(env);
    REQUIRE(scene.ready);
    constexpr auto Part = EditorViewportGizmoPart::TranslateX;
    const Vec3d wanted(60.0, 0.0, 0.0);
    (void)scene.AddPoint(Vec3d(60.0, 400.0, 0.0));
    CHECK(scene.Step(Part, wanted) == wanted);

    World& world = *scene.drag.world;
    const ObjectHandle near = scene.AddPoint(Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle moved[] = {ViewportPanelRoot(world, near)};
    REQUIRE(scene.snap.Ignore(world, moved));
    CHECK(scene.Step(Part, wanted) == wanted);
    CHECK(scene.vertex.Shown().IsNull());

    REQUIRE(scene.snap.Ignore(world, {}));
    CHECK(IsNear(scene.Step(Part, wanted), Vec3d(100.0, 0.0, 0.0)));
    REQUIRE(world.DestroyActor(near));
    CHECK(scene.Step(Part, wanted) == wanted);
}

// 화면 이동은 커서에서 가장 가까운 정점으로 바로 간다. 커서 아래의 Actor가 먼저다.
TEST(LevelViewportVertexSnap_ScreenTakesTheVertexAtTheCursor) {
    AssetEnv env;
    REQUIRE(env.Ready());
    VertexScene scene(env);
    REQUIRE(scene.ready);
    constexpr auto Part = EditorViewportGizmoPart::TranslateScreen;
    const Vec3d left(-100.0, 20.0, 0.0);
    const Vec3d right(100.0, -30.0, 40.0);
    (void)scene.AddPoint(left);
    (void)scene.AddPoint(right);
    scene.pixel = *scene.projection->WorldToPixel(Vec3d(-90.0, 0.0, 0.0));
    CHECK(IsNear(scene.Step(Part, Vec3d(-90.0, 0.0, 0.0)), left));
    scene.pixel = *scene.projection->WorldToPixel(Vec3d(90.0, 0.0, 0.0));
    CHECK(IsNear(scene.Step(Part, Vec3d(90.0, 0.0, 0.0)), right));

    const EditorViewportAxes axes = scene.projection->Axes();
    const Vec3d behind = axes.forward * 600.0;
    scene.AddBox(scene.AddPlane(behind, axes.forward * -1.0));
    CHECK(IsNear(scene.Step(Part, Vec3d(90.0, 0.0, 0.0)), behind, 1.0e-3));
}

// 화면 이동에서 카메라와 50 m 넘게 떨어진 정점은 보지 않는다.
TEST(LevelViewportVertexSnap_ScreenSkipsFarFromTheCamera) {
    AssetEnv env;
    REQUIRE(env.Ready());
    VertexScene scene(env);
    REQUIRE(scene.ready);
    const Vec3d target(50.0, 0.0, 0.0);
    (void)scene.AddPoint(target);
    for (const double distance : {4900.0, 5100.0}) {
        EditorViewportCamera camera = scene.camera;
        camera.perspective.location = scene.projection->Axes().forward * -distance;
        scene.projection = EditorViewportProjection::Make(camera, scene.size);
        REQUIRE(scene.projection);
        scene.pixel = *scene.projection->WorldToPixel(target);
        const Vec3d wanted(40.0, 0.0, 0.0);
        const Vec3d snapped = scene.Step(EditorViewportGizmoPart::TranslateScreen, wanted);
        CHECK(distance < 5000.0 ? IsNear(snapped, target) : snapped == Vec3d());
    }
}

// 직교 화면은 커서가 정점에 더 가까워졌을 때 맞춘다. 점이 조금 크다.
TEST(LevelViewportVertexSnap_OrthoWaitsForTheCursor) {
    AssetEnv env;
    REQUIRE(env.Ready());
    VertexScene scene(env);
    REQUIRE(scene.ready);
    EditorViewportCamera camera = scene.camera;
    camera.type = EditorViewportType::Top;
    camera.ortho.location = Vec3d();
    scene.projection = EditorViewportProjection::Make(camera, scene.size);
    REQUIRE(scene.projection);
    (void)scene.AddPoint(Vec3d(100.0, 0.0, 70.0));
    for (const double wanted : {40.0, 60.0}) {
        const Vec3d desired(wanted, 0.0, 0.0);
        scene.pixel = *scene.projection->WorldToPixel(desired);
        const Vec3d snapped = scene.Step(EditorViewportGizmoPart::TranslateX, desired);
        CHECK(IsNear(snapped, wanted < 50.0 ? Vec3d() : Vec3d(100.0, 0.0, 0.0)));
    }

    CHECK(scene.PointCount() == 1 && scene.pointSize == 5.0f);
}

// 맞춘 Actor의 점은 놓으면 0.15초 동안 줄며 사라진다. 다시 맞추면 줄기를 멈춘다.
TEST(LevelViewportVertexSnap_PointsFade) {
    AssetEnv env;
    REQUIRE(env.Ready());
    VertexScene scene(env);
    REQUIRE(scene.ready);
    constexpr auto Part = EditorViewportGizmoPart::TranslateX;
    const ObjectHandle target = scene.AddPoint(Vec3d(100.0, 0.0, 0.0));
    CHECK(scene.PointCount() == 0 && !scene.vertex.IsFading());
    (void)scene.Step(Part, Vec3d(60.0, 0.0, 0.0));
    CHECK(scene.PointCount() == 1 && scene.pointSize == 4.0f);

    scene.vertex.End();
    CHECK(scene.vertex.IsFading() && scene.vertex.Shown().IsNull());
    scene.vertex.Advance(0.075);
    CHECK(scene.PointCount() == 1 && math::Abs(scene.pointSize - 2.0f) < 1.0e-3f);
    (void)scene.Step(Part, Vec3d(60.0, 0.0, 0.0));
    CHECK(!scene.vertex.IsFading() && scene.vertex.Shown() == target);
    CHECK(scene.PointCount() == 1 && scene.pointSize == 4.0f);

    scene.vertex.End();
    scene.vertex.Advance(0.2);
    CHECK(!scene.vertex.IsFading() && scene.PointCount() == 0);

    (void)scene.Step(Part, Vec3d(60.0, 0.0, 0.0));
    scene.vertex.Clear();
    CHECK(!scene.vertex.IsFading() && scene.PointCount() == 0);
}

// 기즈모 끌기: 이동 격자가 켜져 있어도 정점의 값 그대로 가고, 한 번에 되돌린다. 놓으면 프레임마다
// 점이 줄어 타이머가 멎는다.
TEST(LevelViewportGizmo_DragSnapsToVertices) {
    AssetEnv env;
    REQUIRE(env.Ready());
    VertexScene scene(env);
    REQUIRE(scene.ready);
    constexpr double TargetX = 103.5;
    (void)scene.AddPoint(Vec3d(TargetX, 0.0, 0.0));
    REQUIRE(scene.drag.SelectOnly(scene.drag.source) && scene.drag.Grab(Vec3d()));
    REQUIRE(scene.snapping.Set(EditorViewportSnapKind::Vertex, true));
    const usize undos = scene.drag.History().UndoCount();
    const double pixelsPerCm = (scene.projection->WorldToPixel(Vec3d(50.0, 0.0, 0.0))->x -
                                scene.projection->WorldToPixel(Vec3d())->x) /
                               50.0;
    REQUIRE(scene.drag.Press(false));
    scene.drag.Drag(20.0 * pixelsPerCm);
    CHECK(IsNear(scene.Location(), Vec3d()));
    scene.drag.Drag(60.0 * pixelsPerCm);
    CHECK(IsNear(scene.Location(), Vec3d(TargetX, 0.0, 0.0), 1.0e-3));
    // 끄는 중에 끄면 격자로 돌아간다.
    REQUIRE(scene.snapping.Set(EditorViewportSnapKind::Vertex, false));
    scene.drag.Drag(1.0);
    CHECK(!IsNear(scene.Location(), Vec3d(TargetX, 0.0, 0.0), 1.0e-3));
    REQUIRE(scene.snapping.Set(EditorViewportSnapKind::Vertex, true));
    CHECK(!scene.drag.panel->IsTickingMode());
    scene.drag.Release();
    CHECK(scene.drag.gizmo->HasFadingSnapPoints() && scene.drag.panel->IsTickingMode());
    for (uint32 frame = 0; frame < 30; ++frame) {
        scene.drag.clock.Advance(ViewportPanelFrameSeconds);
        scene.drag.app.BeginFrame();
    }

    CHECK(!scene.drag.gizmo->HasFadingSnapPoints() && !scene.drag.panel->IsTickingMode());
    CHECK(scene.drag.History().UndoCount() == undos + 1);
    REQUIRE(scene.drag.Undo());
    CHECK(IsNear(scene.Location(), Vec3d()));
}

} // namespace level_viewport_vertex_snap_tests_file

#endif
