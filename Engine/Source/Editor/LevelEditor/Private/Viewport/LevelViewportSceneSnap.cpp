#include "LevelViewportSceneSnap.h"

#include "../LevelEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EditorViewport/EditorViewportSnapping.h>
#include <Object/RuntimeTypeOps.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Environment/DecalActor.generated.h>
#include <World/Environment/DecalComponent.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Volume.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

using Part = EditorViewportGizmoPart;

// 광선의 길이(cm)다. UE는 world 크기의 반이지만 물리의 광선은 float 비율이라 길수록 거칠다. 100km
// 밖은 화면에서 한 픽셀이 안 된다.
constexpr double SurfaceTraceLength = 1.0e7;
// 맞은 점 앞뒤로 다시 쏘는 거리(cm)다. 긴 광선의 오차(1cm 안팎)를 없앤다.
constexpr double SurfaceRefineReach = 100.0;
// 빛의 배치 상자 반지름과 높이(cm — UE ULightComponentBase::GetPlacementExtent의 25cm 상자)와
// 면에서 띄우는 최소 거리다(UE 빛 factory의 SpawnPositionOffset).
constexpr double LightPlacementHalfSize = 25.0;
constexpr double LightSurfaceDistance = 50.0;
// 두 방향이 같다고 보는 내적이다(UE FindActorAlignmentRotation).
constexpr double ParallelDot = 0.98;
constexpr double ParallelTolerance = 1.0e-4;
constexpr double PitchReferenceDot = 0.7;

template <class T>
bool Is(World& world, ObjectHandle object) noexcept {
    return world.With<T>(object, [](const T&) noexcept {}).IsOk();
}

ObjectHandle OwnerOf(World& world, ObjectHandle component) noexcept {
    auto owner = world.With<Component>(
        component, [](const Component& value) noexcept { return value.GetOwner(); });
    return owner ? owner.Value() : ObjectHandle{};
}

bool IsRootOf(World& world, ObjectHandle component, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](const Actor& value) noexcept { return value.RootComponent(); });
    return root && root.Value() == component;
}

Quatd NormalizedOr(const Quatd& value, const Quatd& fallback) noexcept {
    auto normalized = value.TryNormalize();
    return normalized ? normalized.Value() : fallback;
}

// 맞은 것을 면이나 Actor로 볼 수 있는지다(UE FilterHitsGameThread·IsHitIgnoredRenderingThread).
bool IsPlaceable(World& world, const HitResult& hit) noexcept {
    if (hit.startPenetrating || hit.component.IsNull() || hit.actor.IsNull() ||
        world.IsActorTemporarilyHiddenInEditor(hit.actor) ||
        world.IsEditorPreviewActor(hit.actor) || Is<ShapeComponent>(world, hit.component) ||
        Is<Volume>(world, hit.actor)) {
        return false;
    }

    auto visible = world.With<SceneComponent>(
        hit.component, [](const SceneComponent& value) noexcept { return value.IsVisible(); });
    return visible && visible.Value();
}

// 화면 안에 남는 구간으로 start와 end를 줄인다. 남는 것이 없으면 거짓이다(UE TrimLineToFrustum).
bool TrimToView(const EditorViewportProjection& projection, Vec3d& start, Vec3d& end) noexcept {
    const double width = static_cast<double>(projection.PixelSize().x);
    const double height = static_cast<double>(projection.PixelSize().y);
    const Vec2d corners[] = {{0.0, 0.0}, {width, 0.0}, {width, height}, {0.0, height}};
    constexpr usize CornerCount = 4;
    const Ray<double> middle = projection.PixelToRay(Vec2d(width * 0.5, height * 0.5));
    const Vec3d inside = middle.origin + middle.direction;
    const Vec3d along = end - start;
    double first = 0.0;
    double last = 1.0;
    // normal 쪽이 안이다.
    const auto clip = [&](const Vec3d& point, const Vec3d& normal) noexcept {
        const double from = Dot(start - point, normal);
        const double step = Dot(along, normal);
        if (step == 0.0) {
            return from >= 0.0;
        }

        const double at = -from / step;
        if (step > 0.0) {
            first = math::Max(first, at);
        } else {
            last = math::Min(last, at);
        }

        return first < last;
    };
    for (usize index = 0; index < CornerCount; ++index) {
        const Ray<double> ray = projection.PixelToRay(corners[index]);
        const Ray<double> next = projection.PixelToRay(corners[(index + 1) % CornerCount]);
        Vec3d normal = Cross(ray.direction, next.origin + next.direction - ray.origin);
        if (Dot(inside - ray.origin, normal) < 0.0) {
            normal = normal * -1.0;
        }

        if (!clip(ray.origin, normal)) {
            return false;
        }
    }

    if (!clip(middle.origin, projection.Axes().forward)) {
        return false;
    }

    const Vec3d from = start;
    start = from + along * first;
    end = from + along * last;
    return true;
}

// Actor의 루트인 component가 면에서 떨어져야 할 거리(cm)다.
double ClearanceOf(World& world, ObjectHandle component, const Vec3d& normal) noexcept {
    Vec3d extent{};
    double minimum = 0.0;
    if (Is<LightComponentBase>(world, component)) {
        // UE는 상자의 XY를 바깥 원으로 바꿔 쓴다(AActor::GetPlacementExtent).
        const double radius = LightPlacementHalfSize * math::Sqrt(2.0);
        extent = Vec3d(radius, radius, LightPlacementHalfSize);
        minimum = Is<LightComponent>(world, component) ? LightSurfaceDistance : 0.0;
    } else {
        auto bounds = world.With<ShapeComponent>(
            component, [](const ShapeComponent& shape) { return shape.CalcBounds(Transform{}); });
        if (!bounds) {
            return 0.0;
        }

        const Vec3d half = bounds.Value().boxExtent - bounds.Value().origin;
        const double radius = math::Sqrt(half.x * half.x + half.y * half.y);
        extent = Vec3d(radius, radius, half.z);
    }

    const double reach = math::Abs(normal.x * extent.x) + math::Abs(normal.y * extent.y) +
                         math::Abs(normal.z * extent.z);
    return math::Max(reach, minimum);
}

} // namespace

Quatd AlignAxisToNormal(const Quatd& rotation, const Vec3d& modelAxis,
                        const Vec3d& normal) noexcept {
    const Quatd inverse = rotation.Conjugate();
    const Vec3d localNormal = inverse.RotateVector(normal);
    const double facing = Dot(normal, rotation.RotateVector(modelAxis));
    if (1.0 - math::Abs(facing) <= ParallelTolerance) {
        if (facing >= 0.0) {
            return rotation;
        }

        // 반대쪽이다. modelAxis에 수직인 축으로 반 바퀴 돌린다.
        const Vec3d side = math::Abs(modelAxis.x) > math::Abs(modelAxis.y)
                               ? Vec3d(-modelAxis.z, 0.0, modelAxis.x)
                               : Vec3d(0.0, -modelAxis.z, modelAxis.y);
        return NormalizedOr(rotation * Quatd::FromUnitAxisAngle(side.NormalizedOr(Vec3d::UnitX()),
                                                                math::Pi<double>),
                            rotation);
    }

    Vec3d reference = inverse.RotateVector(Vec3d::UnitZ());
    if (math::Abs(Dot(modelAxis, reference)) > PitchReferenceDot) {
        reference = localNormal;
    }

    const Vec3d pitchAxis = Cross(reference, modelAxis).NormalizedOr(Vec3d::UnitX());
    const double pitch = math::Acos(math::Clamp(Dot(reference, localNormal), -1.0, 1.0)) -
                         math::Acos(math::Clamp(Dot(reference, modelAxis), -1.0, 1.0));
    Quatd turned = rotation * Quatd::FromUnitAxisAngle(pitchAxis, pitch);
    const Vec3d axis = turned.RotateVector(modelAxis);
    if (Dot(normal, axis) < ParallelDot) {
        const double yaw = math::Atan2(normal.x, normal.y) - math::Atan2(axis.x, axis.y);
        turned = Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), -yaw) * turned;
    }

    return NormalizedOr(turned, rotation);
}

LevelViewportSceneSnap::LevelViewportSceneSnap(Allocator& allocator) noexcept
    : ignoredActors_(allocator), ignoredComponents_(allocator), hits_(allocator) {
}

Result<void> LevelViewportSceneSnap::Ignore(World& world, Span<const ObjectHandle> moved) noexcept {
    ignoredActors_.Clear();
    ignoredComponents_.Clear();
    auto added = ignoredComponents_.TryAppend(moved);
    // 목록의 끝에 자식을 더하며 걷는다. 부착은 나무라 끝난다.
    for (usize index = 0; added && index < ignoredComponents_.Size(); ++index) {
        const ObjectHandle component = ignoredComponents_[index];
        const ObjectHandle actor = OwnerOf(world, component);
        if (!actor.IsNull() && IsRootOf(world, component, actor)) {
            added = ignoredActors_.TryPushBack(actor);
        }

        if (!added) {
            break;
        }

        auto children =
            world.With<SceneComponent>(component, [this](const SceneComponent& value) noexcept {
                return ignoredComponents_.TryAppend(value.Children());
            });
        if (!children && children.Error() == ErrorCode::OutOfMemory) {
            added = Result<void>::Failure(children.Error());
        }
    }

    if (!added) {
        ignoredActors_.Clear();
        ignoredComponents_.Clear();
    }

    return added;
}

bool LevelViewportSceneSnap::IsIgnored(ObjectHandle actor, ObjectHandle component) const noexcept {
    for (const ObjectHandle ignored : ignoredActors_) {
        if (ignored == actor) {
            return true;
        }
    }

    for (const ObjectHandle ignored : ignoredComponents_) {
        if (!component.IsNull() && ignored == component) {
            return true;
        }
    }

    return false;
}

void LevelViewportSceneSnap::Trace(World& world, const Vec3d& start, const Vec3d& end) noexcept {
    QueryParams params;
    params.traceTag = "EditorSnap";
    params.traceComplex = true;
    params.ignoreActors = ignoredActors_.View();
    params.ignoreComponents = ignoredComponents_.View();
    const auto traced = LineTraceAll(
        world, start, end, QueryFilter::ByObjectTypes(AllObjectTypes(world.CollisionProfiles())),
        params, hits_);
    if (!traced) {
        Log::Warning(LogLevelEditor, "The snap could not search the level ({Error})",
                     ErrorCodeName(traced.Error()));
        hits_.Clear();
        return;
    }

    usize kept = 0;
    for (usize index = 0; index < hits_.Size(); ++index) {
        if (IsPlaceable(world, hits_[index])) {
            hits_[kept++] = hits_[index];
        }
    }

    // 줄이기는 실패하지 않는다.
    (void)hits_.TryResize(kept);
}

Optional<LevelSurfaceHit> LevelViewportSceneSnap::Nearest(World& world, const Vec3d& start,
                                                          const Vec3d& end) noexcept {
    Trace(world, start, end);
    if (hits_.IsEmpty()) {
        return {};
    }

    HitResult found = hits_[0];
    const Vec3d direction = (end - start).NormalizedOr(Vec3d::UnitX());
    const double reach = math::Min(SurfaceRefineReach, found.distance);
    Trace(world, found.location - direction * reach, found.location + direction * reach);
    for (const HitResult& near : hits_) {
        if (near.component == found.component) {
            found = near;
            break;
        }
    }

    LevelSurfaceHit hit;
    hit.point = found.location;
    hit.normal = found.impactNormal.NormalizedOr(direction * -1.0);
    hit.actor = found.actor;
    return hit;
}

Optional<LevelSurfaceHit>
LevelViewportSceneSnap::TraceView(World& world, const EditorViewportProjection& projection,
                                  const Vec2d& pixel) noexcept {
    const Ray<double> ray = projection.PixelToRay(pixel);
    return Nearest(world, ray.origin, ray.origin + ray.direction * SurfaceTraceLength);
}

Optional<LevelSurfaceHit>
LevelViewportSceneSnap::TraceAlong(World& world, const EditorViewportProjection& projection,
                                   const Vec3d& point, const Vec3d& axis) noexcept {
    const Vec3d into = Dot(projection.Axes().forward, axis) < 0.0 ? axis * -1.0 : axis;
    Vec3d start = point - into * SurfaceTraceLength;
    Vec3d end = point + into * SurfaceTraceLength;
    return TrimToView(projection, start, end) ? Nearest(world, start, end)
                                              : Optional<LevelSurfaceHit>();
}

Optional<Vec3d> LevelViewportSceneSnap::SnapToActor(World& world,
                                                    const EditorViewportProjection& projection,
                                                    const EditorViewportGizmoDragInfo& drag,
                                                    const Vec3d& translation,
                                                    double distancePixels) noexcept {
    const bool followsGizmo = drag.part == Part::TranslateScreen;
    const Optional<Vec2d> aim = followsGizmo ? projection.WorldToPixel(drag.origin + translation)
                                             : Optional<Vec2d>(drag.pixel);
    if (!aim || !(distancePixels > 0.0)) {
        return {};
    }

    const Ray<double> ray = projection.PixelToRay(*aim);
    Trace(world, ray.origin, ray.origin + ray.direction * SurfaceTraceLength);
    Optional<Vec3d> nearest;
    double nearestPixels = distancePixels;
    for (const HitResult& hit : hits_) {
        auto location = world.With<Actor>(
            hit.actor, [](const Actor& actor) noexcept { return actor.ActorLocation(); });
        const Optional<Vec2d> pixel =
            location ? projection.WorldToPixel(location.Value()) : Optional<Vec2d>();
        if (!pixel) {
            continue;
        }

        const double pixels = (*pixel - *aim).Length();
        if (pixels < nearestPixels || (!nearest && pixels == nearestPixels)) {
            nearestPixels = pixels;
            nearest = location.Value();
        }
    }

    if (!nearest) {
        return {};
    }

    const Vec3d moved = *nearest - drag.origin;
    if (followsGizmo) {
        return moved;
    }

    // 잡은 축의 성분만 맞춘다.
    const Part part = drag.part;
    const bool axes[] = {
        part == Part::TranslateX || part == Part::TranslateXY || part == Part::TranslateXZ,
        part == Part::TranslateY || part == Part::TranslateXY || part == Part::TranslateYZ,
        part == Part::TranslateZ || part == Part::TranslateYZ || part == Part::TranslateXZ};
    Vec3d snapped{};
    for (usize axis = 0; axis < 3; ++axis) {
        if (axes[axis]) {
            snapped = snapped + drag.axes[axis] * Dot(moved, drag.axes[axis]);
        }
    }

    return snapped;
}

LevelSurfacePlace PlaceOnSurface(World& world, ObjectHandle component, const LevelSurfaceHit& hit,
                                 const Quatd& startRotation,
                                 const LevelSurfaceOptions& options) noexcept {
    const ObjectHandle owner = OwnerOf(world, component);
    const bool isRoot = !owner.IsNull() && IsRootOf(world, component, owner);
    const double clearance = isRoot ? ClearanceOf(world, component, hit.normal) : 0.0;
    LevelSurfacePlace place;
    place.location = hit.point + hit.normal * math::Max(options.offset, clearance);
    place.rotation = startRotation;
    if (options.alignRotation) {
        const bool facesSurface = isRoot && (Is<LightComponent>(world, component) ||
                                             Is<DecalComponent>(world, component));
        place.rotation = AlignAxisToNormal(
            startRotation, facesSurface ? Vec3d::UnitX() * -1.0 : Vec3d::UnitZ(), hit.normal);
    }

    return place;
}

LevelDropPlace SnapLevelDrop(World& world, LevelViewportSceneSnap& snap,
                             const EditorViewportSnapping* snapping,
                             const EditorViewportCamera& camera, IntVec2 viewSize, IntVec2 pixel,
                             const Vec3d& location) noexcept {
    LevelDropPlace place;
    place.location = location;
    if (snapping == nullptr) {
        return place;
    }

    const Optional<EditorViewportProjection> projection =
        EditorViewportProjection::Make(camera, viewSize);
    Vec3d lifted{};
    if (projection && snapping->IsOn(EditorViewportSnapKind::Surface)) {
        // 뺄 것이 없으면 실패하지 않는다.
        (void)snap.Ignore(world, {});
        const Vec2d center(static_cast<double>(pixel.x) + 0.5, static_cast<double>(pixel.y) + 0.5);
        if (const Optional<LevelSurfaceHit> hit = snap.TraceView(world, *projection, center)) {
            const EditorViewportSettings& values = snapping->Values();
            place.location = hit->point;
            lifted = hit->normal * math::Max(static_cast<double>(values.surfaceOffset), 0.0);
            if (values.rotateToSurface) {
                place.normal = hit->normal;
            }
        }
    }

    place.location = SnapToGrid(place.location, snapping->Current().location) + lifted;
    return place;
}

Quatd LevelDropRotation(const LevelDropPlace& place, TypeId actor) noexcept {
    if (!place.normal) {
        return Quatd::Identity();
    }

    const bool facesSurface = actor == GeneratedType<DecalActor>::Id();
    return AlignAxisToNormal(Quatd::Identity(),
                             facesSurface ? Vec3d::UnitX() * -1.0 : Vec3d::UnitZ(), *place.normal);
}

} // namespace rocks::editor
