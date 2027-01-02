#include "../../../Runtime/World/Tests/NullPhysicsScene.h"
#include "../Private/Viewport/LevelViewportSceneSnap.h"
#include "LevelViewportDragTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <EditorViewport/EditorViewportSnapping.h>
#include <World/Environment/DecalActor.generated.h>
#include <World/Primitives/BoxComponent.generated.h>

// 장면을 아는 스냅의 시험이다(Docs/Design/RocksStrata 42.11절 7·8·10): 법선에 맞추는 회전, 광선이
// 받는 것, 면에서 띄우기, Actor 맞춤, 끌어 놓은 자리, 실제 패널의 끌기.
#if ROCKS_WITH_EDITOR_DATA

namespace level_viewport_scene_snap_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor_session_test;
using namespace rocks::level_viewport_test;

namespace {

constexpr double Tolerance = 1.0e-6;
constexpr double PlaneHalfSize = 1.0e5;

bool IsNear(const Vec3d& left, const Vec3d& right, double tolerance = Tolerance) noexcept {
    return (left - right).Length() <= tolerance;
}

// 시험이 놓은 평면 조각들만 맞는 물리 장면이다.
class PlanesScene final : public world_physics_test::NullPhysicsScene {
public:
    struct Plane {
        Vec3d point{};
        Vec3d normal = Vec3d::UnitZ();
        ObjectHandle component{};
        ObjectHandle actor{};
        double halfSize = PlaneHalfSize;
        bool startPenetrating = false;
    };

    explicit PlanesScene(Allocator& allocator) noexcept : planes(allocator) {
    }

    // 충돌 도형 컴포넌트를 더할 수 있게 빈 body의 handle을 준다.
    Result<PhysicsBodyHandle> CreateBody(const BodyCreateDesc&) noexcept override {
        return Result<PhysicsBodyHandle>::Success({.index = bodies_++, .generation = 1});
    }

    Result<bool> TraceLine(const Vec3d& start, const Vec3d& end, const QueryFilter&,
                           const QueryParams& params, TraceMode, HitResult*,
                           Array<HitResult>* all) const noexcept override {
        ++traceCalls;
        lastStart = start;
        lastEnd = end;
        if (traceFailure != ErrorCode::None) {
            return Result<bool>::Failure(traceFailure);
        }

        const Vec3d along = end - start;
        for (const Plane& plane : planes) {
            const double step = Dot(along, plane.normal);
            const double time = step != 0.0 ? Dot(plane.point - start, plane.normal) / step : -1.0;
            const Vec3d at = start + along * time;
            if (time < 0.0 || time > 1.0 || (at - plane.point).Length() > plane.halfSize ||
                Contains(params.ignoreActors, plane.actor) ||
                Contains(params.ignoreComponents, plane.component)) {
                continue;
            }

            HitResult hit;
            hit.time = time;
            hit.distance = along.Length() * time;
            hit.location = at;
            hit.impactPoint = at;
            hit.normal = plane.normal;
            hit.impactNormal = plane.normal;
            hit.component = plane.component;
            hit.actor = plane.actor;
            hit.blockingHit = true;
            hit.startPenetrating = plane.startPenetrating;
            usize place = all->Size();
            while (place > 0 && (*all)[place - 1].time > time) {
                --place;
            }

            if (auto added = all->TryInsert(hit, place); !added) {
                return Result<bool>::Failure(added.Error());
            }
        }

        return Result<bool>::Success(!all->IsEmpty());
    }

    Array<Plane> planes;

private:
    uint32 bodies_ = 0;

    static bool Contains(Span<const ObjectHandle> list, ObjectHandle object) noexcept {
        for (const ObjectHandle one : list) {
            if (one == object) {
                return true;
            }
        }

        return false;
    }
};

// 끌 수 있는 패널의 World에 평면 장면을 꽂는다. 소멸 때 뗀다.
struct SnapScene {
    explicit SnapScene(AssetEnv& env) noexcept
        : drag(env), planes(env.allocator), snapping(env.allocator), snap(env.allocator) {
        ready = drag.ready && drag.world->SetPhysicsScene(&planes).IsOk();
        if (!ready) {
            return;
        }

        drag.gizmo->SetSnapping(&snapping);
        camera = drag.panel->Viewport().Navigation().Camera();
        size = drag.panel->Viewport().PixelSize();
        projection = EditorViewportProjection::Make(camera, size);
        ready = projection.HasValue();
    }

    ~SnapScene() {
        if (drag.world != nullptr) {
            drag.gizmo->SetSnapping(nullptr);
            CHECK(drag.world->SetPhysicsScene(nullptr));
        }
    }

    // normal을 보는 평면을 새 Actor의 것으로 놓는다.
    ObjectHandle AddPlane(const Vec3d& point, const Vec3d& normal,
                          double halfSize = PlaneHalfSize) noexcept {
        const ObjectHandle actor = drag.Place(point);
        CHECK(planes.planes.TryPushBack({.point = point,
                                         .normal = normal,
                                         .component = ViewportPanelRoot(*drag.world, actor),
                                         .actor = actor,
                                         .halfSize = halfSize}));
        return actor;
    }

    Vec2d Center() const noexcept {
        return Vec2d(size.x * 0.5, size.y * 0.5);
    }

    // 원점의 기즈모 가운데(화면 이동)에 포인터를 둔다.
    bool GrabCenter() noexcept {
        const Optional<Vec2d> at = projection->WorldToPixel(Vec3d());
        if (!at) {
            return false;
        }

        drag.pointer.pixel = *at;
        return HitTest() == EditorViewportGizmoPart::TranslateScreen;
    }

    EditorViewportGizmoPart HitTest() noexcept {
        drag.gizmo->OnHover(Optional<EditorViewportPointer>(drag.pointer));
        return drag.gizmo->Hovered();
    }

    Vec3d Location() noexcept {
        return ViewportPanelWorldLocation(*drag.world, ViewportPanelRoot(*drag.world, drag.source));
    }

    Vec3d Up() noexcept {
        drag.world->FlushDeferredEditEffects();
        auto up = drag.world->With<SceneComponent>(
            ViewportPanelRoot(*drag.world, drag.source),
            [](SceneComponent& value) noexcept { return value.WorldQuaternion().GetAxisZ(); });
        return up ? up.Value() : Vec3d();
    }

    DragScene drag;
    PlanesScene planes;
    EditorViewportSnapping snapping;
    LevelViewportSceneSnap snap;
    EditorViewportCamera camera{};
    IntVec2 size{};
    Optional<EditorViewportProjection> projection;
    bool ready = false;
};

} // namespace

// 어느 회전에서 시작해도 고른 축이 법선을 본다. 이미 보고 있으면 그대로다.
TEST(LevelViewportSceneSnap_AlignsAnyAxis) {
    const Quatd starts[] = {
        Quatd::Identity(), Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), 1.0),
        Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 2.5),
        Quatd::FromUnitAxisAngle(Vec3d(1.0, 1.0, 1.0).NormalizedOr(Vec3d::UnitX()), 0.7)};
    const Vec3d normals[] = {Vec3d::UnitZ(), Vec3d::UnitX(), Vec3d::UnitY() * -1.0,
                             Vec3d::UnitZ() * -1.0,
                             Vec3d(0.3, -0.5, 0.8).NormalizedOr(Vec3d::UnitX())};
    const Vec3d axes[] = {Vec3d::UnitZ(), Vec3d::UnitX() * -1.0};
    // 세로로 돌린 뒤 남은 각이 작으면(내적 0.98 이상) UE는 더 돌리지 않는다.
    constexpr double AcceptedDot = 0.98;
    for (const Quatd& start : starts) {
        for (const Vec3d& normal : normals) {
            for (const Vec3d& axis : axes) {
                const Quatd turned = AlignAxisToNormal(start, axis, normal);
                CHECK(turned.IsNormalized(Tolerance));
                CHECK(Dot(turned.RotateVector(axis), normal) >= AcceptedDot);
            }
        }
    }

    for (const Vec3d& normal : normals) {
        const Quatd turned = AlignAxisToNormal(Quatd::Identity(), Vec3d::UnitZ(), normal);
        CHECK(IsNear(turned.GetAxisZ(), normal, 1.0e-4));
    }

    CHECK(AlignAxisToNormal(starts[1], Vec3d::UnitZ(), Vec3d::UnitZ()) == starts[1]);
}

// 가장 가까운 면을 찾는다. 충돌 도형, 숨긴 Actor, 미리 파고든 것, 뺀 것은 지나간다.
TEST(LevelViewportSceneSnap_TracesWhatIsSeen) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SnapScene scene(env);
    REQUIRE(scene.ready);
    World& world = *scene.drag.world;
    const Vec3d forward = scene.projection->Axes().forward;
    const Vec3d eye = scene.projection->ViewLocation();
    const Vec3d facing = forward * -1.0;
    REQUIRE(scene.snap.Ignore(world, {}));
    CHECK(!scene.snap.TraceView(world, *scene.projection, scene.Center()).HasValue());

    const ObjectHandle far = scene.AddPlane(eye + forward * 900.0, facing);
    const ObjectHandle near = scene.AddPlane(eye + forward * 400.0, facing);
    auto hit = scene.snap.TraceView(world, *scene.projection, scene.Center());
    REQUIRE(hit);
    CHECK(hit->actor == near && IsNear(hit->point, eye + forward * 400.0, 1.0e-3));
    CHECK(IsNear(hit->normal, facing));
    // 긴 광선의 오차를 없애려고 맞은 자리를 짧게 다시 쏜다.
    CHECK((scene.planes.lastEnd - scene.planes.lastStart).Length() < 1000.0);

    const ObjectHandle nearRoot[] = {ViewportPanelRoot(world, near)};
    REQUIRE(scene.snap.Ignore(world, nearRoot));
    hit = scene.snap.TraceView(world, *scene.projection, scene.Center());
    CHECK(hit && hit->actor == far);
    REQUIRE(scene.snap.Ignore(world, {}));

    scene.planes.planes[1].startPenetrating = true;
    hit = scene.snap.TraceView(world, *scene.projection, scene.Center());
    CHECK(hit && hit->actor == far);
    scene.planes.planes[1].startPenetrating = false;

    auto box = world.AddComponent<BoxComponent>(near);
    REQUIRE(box);
    scene.planes.planes[1].component = box.Value();
    hit = scene.snap.TraceView(world, *scene.projection, scene.Center());
    CHECK(hit && hit->actor == far);

    scene.planes.traceFailure = ErrorCode::OutOfMemory;
    CHECK(!scene.snap.TraceView(world, *scene.projection, scene.Center()).HasValue());
}

// 직선은 화면 안에서만 찾고 보는 쪽에서 들어간다.
TEST(LevelViewportSceneSnap_TracesAlongAnAxisInView) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SnapScene scene(env);
    REQUIRE(scene.ready);
    World& world = *scene.drag.world;
    const Vec3d forward = scene.projection->Axes().forward;
    const Vec3d eye = scene.projection->ViewLocation();
    // 눈 뒤의 면은 직선이 지나가도 맞지 않는다.
    (void)scene.AddPlane(eye - forward * 300.0, forward);
    const ObjectHandle seen = scene.AddPlane(eye + forward * 300.0, forward);
    (void)scene.AddPlane(eye + forward * 600.0, forward);
    REQUIRE(scene.snap.Ignore(world, {}));
    for (const Vec3d& axis : {forward, forward * -1.0}) {
        const auto hit =
            scene.snap.TraceAlong(world, *scene.projection, eye + forward * 500.0, axis);
        REQUIRE(hit);
        CHECK(hit->actor == seen && IsNear(hit->point, eye + forward * 300.0, 1.0e-3));
    }

    // 화면을 지나지 않는 직선이다.
    const Vec3d aside = eye - forward * 500.0;
    CHECK(!scene.snap.TraceAlong(world, *scene.projection, aside, scene.projection->Axes().right));
}

// 충돌 도형이 루트인 Actor는 도형이 박히지 않을 만큼 뜬다. 띄움 거리가 더 크면 그것을 쓴다.
TEST(LevelViewportSceneSnap_KeepsShapesOutOfTheSurface) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SnapScene scene(env);
    REQUIRE(scene.ready);
    World& world = *scene.drag.world;
    const LevelSurfaceHit floor{.point = Vec3d(10.0, 20.0, 30.0)};
    const LevelSurfaceOptions touching{};
    const ObjectHandle plain = ViewportPanelRoot(world, scene.drag.source);
    LevelSurfacePlace place = PlaceOnSurface(world, plain, floor, Quatd::Identity(), touching);
    CHECK(IsNear(place.location, floor.point) && place.rotation == Quatd::Identity());

    auto spawned = world.SpawnActor<Actor>(SpawnParams{});
    REQUIRE(spawned);
    auto box = world.AddComponent<BoxComponent>(spawned.Value());
    REQUIRE(box && ViewportPanelRoot(world, spawned.Value()) == box.Value());
    REQUIRE(world.With<BoxComponent>(box.Value(), [](BoxComponent& value) noexcept {
        return value.SetBoxExtent(Vec3d(30.0, 40.0, 25.0));
    }));
    place = PlaceOnSurface(world, box.Value(), floor, Quatd::Identity(), touching);
    CHECK(IsNear(place.location, floor.point + Vec3d(0.0, 0.0, 25.0)));
    const LevelSurfaceOptions lifted{.offset = 60.0, .alignRotation = false};
    const LevelSurfaceHit wall{.point = floor.point, .normal = Vec3d::UnitX()};
    place = PlaceOnSurface(world, box.Value(), wall, Quatd::Identity(), lifted);
    CHECK(IsNear(place.location, wall.point + Vec3d(60.0, 0.0, 0.0)));
    CHECK(place.rotation == Quatd::Identity());
    // 옆면은 XY의 바깥 원(반지름 50)이다.
    place = PlaceOnSurface(world, box.Value(), wall, Quatd::Identity(), touching);
    CHECK(IsNear(place.location, wall.point + Vec3d(50.0, 0.0, 0.0)));
    CHECK(IsNear(place.rotation.GetAxisZ(), Vec3d::UnitX(), 1.0e-4));
}

// 화면에서 가까운 Actor의 자리로 옮긴다. 축 끌기는 그 축의 성분만, 거리 밖이면 맞추지 않는다.
TEST(LevelViewportSceneSnap_SnapsToTheNearestActor) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SnapScene scene(env);
    REQUIRE(scene.ready);
    World& world = *scene.drag.world;
    const EditorViewportAxes axes = scene.projection->Axes();
    const Vec3d eye = scene.projection->ViewLocation();
    const Vec3d origin = eye + axes.forward * 500.0;
    (void)scene.AddPlane(origin + axes.forward * 10.0 + axes.right * 40.0, axes.forward * -1.0);
    const ObjectHandle best =
        scene.AddPlane(origin + axes.forward * 50.0 + axes.right * 5.0, axes.forward * -1.0);
    REQUIRE(scene.snap.Ignore(world, {}));
    EditorViewportGizmoDragInfo drag;
    drag.part = EditorViewportGizmoPart::TranslateScreen;
    drag.origin = origin;
    drag.axes[0] = axes.right;
    drag.axes[1] = axes.up;
    drag.axes[2] = axes.forward;
    drag.pixel = scene.Center();
    const Vec3d wanted = ViewportPanelWorldLocation(world, ViewportPanelRoot(world, best)) - origin;
    auto snapped = scene.snap.SnapToActor(world, *scene.projection, drag, Vec3d(), 100.0);
    REQUIRE(snapped);
    CHECK(IsNear(*snapped, wanted));

    drag.part = EditorViewportGizmoPart::TranslateX;
    snapped = scene.snap.SnapToActor(world, *scene.projection, drag, Vec3d(), 100.0);
    CHECK(snapped && IsNear(*snapped, axes.right * 5.0));
    drag.part = EditorViewportGizmoPart::TranslateXZ;
    snapped = scene.snap.SnapToActor(world, *scene.projection, drag, Vec3d(), 100.0);
    CHECK(snapped && IsNear(*snapped, axes.right * 5.0 + axes.forward * 50.0));

    CHECK(!scene.snap.SnapToActor(world, *scene.projection, drag, Vec3d(), 0.5).HasValue());
    CHECK(!scene.snap.SnapToActor(world, *scene.projection, drag, Vec3d(), 0.0).HasValue());
}

// 놓은 자리는 이동 격자에 맞고, 표면 스냅이 켜져 있으면 면을 따른다.
TEST(LevelViewportSceneSnap_PlacesDrops) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SnapScene scene(env);
    REQUIRE(scene.ready);
    World& world = *scene.drag.world;
    const IntVec2 pixel(scene.size.x / 2, scene.size.y / 2);
    const Vec3d picked(12.0, -18.0, 7.0);
    const auto drop = [&](const EditorViewportSnapping* snapping) noexcept {
        return SnapLevelDrop(world, scene.snap, snapping, scene.camera, scene.size, pixel, picked);
    };
    CHECK(drop(nullptr).location == picked);
    CHECK(drop(&scene.snapping).location == Vec3d(10.0, -20.0, 10.0));
    REQUIRE(scene.snapping.Set(EditorViewportSnapKind::Location, false));
    CHECK(drop(&scene.snapping).location == picked);

    REQUIRE(scene.snapping.Set(EditorViewportSnapKind::Surface, true));
    // 맞은 면이 없으면 picking의 자리다.
    LevelDropPlace place = drop(&scene.snapping);
    CHECK(place.location == picked && !place.normal);
    CHECK(LevelDropRotation(place, ObjectTypeIdOf<Actor>()) == Quatd::Identity());
    const Vec3d forward = scene.projection->Axes().forward;
    const Vec3d wall = scene.projection->ViewLocation() + forward * 400.0;
    (void)scene.AddPlane(wall, forward * -1.0);
    REQUIRE(scene.snapping.SetSurfaceOffset(15.0f, EditorViewportSnapSave::Save));
    place = drop(&scene.snapping);
    REQUIRE(place.normal);
    CHECK(math::Abs(Dot(place.location - wall, forward) + 15.0) < 1.0e-3);
    CHECK(IsNear(LevelDropRotation(place, ObjectTypeIdOf<Actor>()).GetAxisZ(), *place.normal,
                 1.0e-4));
    // 데칼은 면을 향해 비춘다.
    CHECK(Dot(LevelDropRotation(place, GeneratedType<DecalActor>::Id()).GetAxisX(), forward) >
          0.98);
}

// 화면 이동은 면을 따라가며 눕고, 되돌리기 하나로 모두 돌아온다. 누르기만 하면 그대로다.
TEST(LevelViewportGizmo_DragFollowsTheSurface) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SnapScene scene(env);
    REQUIRE(scene.ready && scene.GrabCenter());
    const Vec3d forward = scene.projection->Axes().forward;
    const Vec3d wall = forward * 200.0;
    (void)scene.AddPlane(wall, forward * -1.0);
    REQUIRE(scene.drag.SelectOnly(scene.drag.source) && scene.GrabCenter());
    REQUIRE(scene.snapping.Set(EditorViewportSnapKind::Location, false));
    REQUIRE(scene.snapping.Set(EditorViewportSnapKind::Surface, true));
    const usize undos = scene.drag.History().UndoCount();

    REQUIRE(scene.drag.Press(false));
    scene.drag.Release();
    CHECK(scene.Location() == Vec3d() && scene.drag.History().UndoCount() == undos);

    REQUIRE(scene.GrabCenter() && scene.drag.Press(false));
    scene.drag.Drag(20.0);
    CHECK(math::Abs(Dot(scene.Location() - wall, forward)) < 1.0e-3);
    CHECK(IsNear(scene.Up(), forward * -1.0, 1.0e-4));
    // 끄는 중에 끄면 커서를 바로 따라간다. 돌린 것은 남는다(UE).
    REQUIRE(scene.snapping.Set(EditorViewportSnapKind::Surface, false));
    scene.drag.Drag(1.0);
    CHECK(math::Abs(Dot(scene.Location() - wall, forward)) > 100.0);
    CHECK(IsNear(scene.Up(), forward * -1.0, 1.0e-4));
    scene.drag.Release();
    CHECK(scene.drag.History().UndoCount() == undos + 1);
    REQUIRE(scene.drag.Undo());
    CHECK(IsNear(scene.Location(), Vec3d()) && IsNear(scene.Up(), Vec3d::UnitZ()));
}

// 축 하나를 끌면 면에 붙지 않는다.
TEST(LevelViewportGizmo_AxisDragIgnoresTheSurface) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SnapScene scene(env);
    REQUIRE(scene.ready);
    const Vec3d forward = scene.projection->Axes().forward;
    (void)scene.AddPlane(forward * 200.0, forward * -1.0);
    REQUIRE(scene.drag.SelectOnly(scene.drag.source) && scene.drag.Grab(Vec3d()));
    REQUIRE(scene.snapping.Set(EditorViewportSnapKind::Surface, true));
    REQUIRE(scene.drag.Press(false));
    scene.drag.Drag(40.0);
    scene.drag.Release();
    const Vec3d location = scene.Location();
    CHECK(location.x != 0.0 && math::Abs(location.y) < Tolerance &&
          math::Abs(location.z) < Tolerance);
    CHECK(IsNear(scene.Up(), Vec3d::UnitZ()));
}

// Actor 스냅은 이동 격자가 꺼져 있을 때만 일한다.
TEST(LevelViewportGizmo_DragSnapsToActors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SnapScene scene(env);
    REQUIRE(scene.ready);
    const EditorViewportAxes axes = scene.projection->Axes();
    const ObjectHandle target = scene.AddPlane(axes.forward * 50.0, axes.forward * -1.0);
    const Vec3d at =
        ViewportPanelWorldLocation(*scene.drag.world, ViewportPanelRoot(*scene.drag.world, target));
    REQUIRE(scene.drag.SelectOnly(scene.drag.source) && scene.GrabCenter());
    REQUIRE(scene.snapping.Set(EditorViewportSnapKind::Actor, true));
    REQUIRE(scene.drag.Press(false));
    scene.drag.Drag(10.0);
    CHECK(!IsNear(scene.Location(), at, 1.0e-3));
    REQUIRE(scene.snapping.Set(EditorViewportSnapKind::Location, false));
    scene.drag.Drag(1.0);
    CHECK(IsNear(scene.Location(), at, 1.0e-3));
    scene.drag.Release();
}

} // namespace level_viewport_scene_snap_tests_file

#endif
