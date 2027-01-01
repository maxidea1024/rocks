// 놓을 자리의 충돌 검사(Docs/Design/Foliage 9.5절). UE의 식은 InstancedFoliage.cpp의
// CheckCollisionWithWorld에 있다.
#include <FoliageTools/Surface/FoliageFitCheck.h>

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliagePlantMatch.h"
#include "FoliageVolumePlants.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Surface/FoliageSurfaceTracer.h>
#include <World/Component.generated.h>
#include <World/Physics/WorldCollision.h>
#include <World/World.h>

namespace rocks {

namespace {

Transform FoliageFitTransform(const FoliageFitPose& pose) noexcept {
    return Transform(Quatd(pose.rotation), pose.ground, Vec3d(pose.scale));
}

bool IsSameFoliageGround(const FoliageSurfaceHit& left, const FoliageSurfaceHit& right) noexcept {
    return left.surface.component == right.surface.component ||
           (!left.base.component.IsNull() && left.base.component == right.base.component);
}

Vec3d FoliageAbsolute(const Vec3d& value) noexcept {
    return Vec3d(math::Abs(value.x), math::Abs(value.y), math::Abs(value.z));
}

} // namespace

Result<bool> IsFoliageSupported(FoliageSurfaceTracer& tracer, const FoliageSurfaceHit& surface,
                                const FoliageFitShape& shape, const FoliageFitPose& pose) noexcept {
    const double radius = shape.footprint.radius;
    if (!(radius > 0.0)) {
        return Result<bool>::Success(true);
    }

    const Transform instance = FoliageFitTransform(pose);
    const Vec3d up =
        pose.alignToNormal ? surface.normal : instance.TransformDirection(Vec3d(0.0, 0.0, 1.0));
    const Vec3d scale(pose.scale);
    const double depth = radius * 2.0 * math::Max(scale.x, scale.y);
    const Vec2d sides[] = {Vec2d(radius, 0.0), Vec2d(-radius, 0.0), Vec2d(0.0, radius),
                           Vec2d(0.0, -radius)};
    for (const Vec2d& side : sides) {
        const Vec3d corner(shape.footprint.center.x + side.x, shape.footprint.center.y + side.y,
                           radius);
        FoliageSurfaceQuery query;
        query.segment.start = pose.ground + corner * scale;
        query.segment.end = query.segment.start - up * depth;
        query.self = pose.self;
        query.ignoredVolumes = pose.ignoredVolumes;
        query.ignoredActors =
            Span<const ObjectHandle>(&pose.selfActor, pose.selfActor.IsNull() ? 0 : 1);
        auto found = tracer.Trace(query);
        if (!found) {
            return Result<bool>::Failure(found.Error());
        }

        if (!found.Value() || !IsSameFoliageGround(*found.Value(), surface)) {
            return Result<bool>::Success(false);
        }

        auto local = instance.TryInverseTransformPoint(found.Value()->position);
        if (!local || local.Value().z >= radius) {
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

Result<bool> IsFoliageClear(FoliageSurfaceTracer& tracer, const FoliageSurfaceHit& surface,
                            const FoliageFitShape& shape, const FoliageFitPose& pose) noexcept {
    const Transform instance = FoliageFitTransform(pose);
    const Vec3d center =
        instance.TransformPoint(shape.bounds.origin + Vec3d(0.0, 0.0, pose.zOffset));
    const Vec3d half =
        FoliageAbsolute(shape.bounds.boxExtent * Vec3d(pose.scale) * shape.collisionScale);
    World& world = tracer.GetWorld();
    ObjectHandle ground = surface.actor;
    if (surface.kind == FoliageSurfaceKind::Foliage) {
        // 닿은 식생의 Actor는 칸의 식생을 모두 담는다. 바닥의 Actor를 빼고 닿은 것은 아래에서
        // 하나만 뺀다. 액터 식생이면 그 Actor를 통째로 뺀다.
        auto owner = world.With<Component>(
            surface.base.component, [](const Component& base) noexcept { return base.GetOwner(); });
        ground = owner ? owner.Value() : ObjectHandle{};
    }

    const auto* foliage = world.GetSubsystem<FoliageWorldSubsystem>();
    const bool isOnActor = surface.kind == FoliageSurfaceKind::Foliage && foliage != nullptr &&
                           foliage->FindActorInstance(surface.actor).HasValue();
    ObjectHandle ignored[3];
    usize ignoredCount = 0;
    for (const ObjectHandle actor :
         {ground, pose.selfActor, isOnActor ? surface.actor : ObjectHandle{}}) {
        if (!actor.IsNull()) {
            ignored[ignoredCount++] = actor;
        }
    }

    QueryParams params;
    params.ignoreActors = Span<const ObjectHandle>(ignored, ignoredCount);
    params.ignoreTouches = true;
    Array<OverlapResult> overlaps(FoliageAllocator());
    auto found =
        OverlapAll(world, center, instance.rotation, CollisionShape::Box(half),
                   QueryFilter::ByChannel(CollisionChannel::WorldStatic), params, overlaps);
    if (!found) {
        return Result<bool>::Failure(found.Error());
    }

    const bool isOnFoliage = surface.kind == FoliageSurfaceKind::Foliage;
    const auto touched =
        isOnFoliage ? FoliagePlantAt(foliage, surface.surface) : Optional<FoliageInstanceKey>();
    for (const OverlapResult& overlap : overlaps) {
        const FoliageSurfaceItem item{overlap.component, overlap.item};
        const auto plant = FoliagePlantAt(foliage, item);
        const bool isIgnored = (plant && (*plant == pose.self || plant == touched)) ||
                               (isOnFoliage && item == surface.surface) ||
                               IsPlantOfFoliageVolumes(world, foliage, item, pose.ignoredVolumes);
        if (overlap.blockingHit && !isIgnored &&
            !world.IsActorTemporarilyHiddenInEditor(overlap.actor)) {
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

Result<bool> DoesFoliageFit(FoliageSurfaceTracer& tracer, const FoliageSurfaceHit& surface,
                            const FoliageFitShape& shape, const FoliageFitPose& pose) noexcept {
    auto supported = IsFoliageSupported(tracer, surface, shape, pose);
    return supported && supported.Value() ? IsFoliageClear(tracer, surface, shape, pose)
                                          : Move(supported);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
