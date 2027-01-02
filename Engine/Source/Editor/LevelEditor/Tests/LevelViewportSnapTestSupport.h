#pragma once

#include "../../../Runtime/World/Tests/NullPhysicsScene.h"
#include "../Private/Viewport/LevelViewportSceneSnap.h"
#include "LevelViewportDragTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportSnapping.h>
#include <World/SceneComponent.generated.h>

// 장면을 아는 스냅(표면, Actor, 정점)의 시험이 함께 쓰는 장면이다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::level_viewport_test {

inline constexpr double PlaneHalfSize = 1.0e5;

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

} // namespace rocks::level_viewport_test

#endif
