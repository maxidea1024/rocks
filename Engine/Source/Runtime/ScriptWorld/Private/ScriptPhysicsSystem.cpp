#include "ScriptWorldLog.h"

#include <ScriptWorld/ScriptPhysicsSystem.generated.h>
#include <ScriptWorld/ScriptPhysicsSystem.h>
#include <Core/Math/MathUtility.h>
#include <ScriptWorld/TraceHit.generated.h>
#include <World/Actor.generated.h>
#include <World/Physics/OverlapResult.h>
#include <World/Physics/WorldCollision.h>
#include <World/World.h>

namespace rocks {

Optional<TraceHit> ScriptPhysicsSystem::Raycast(Vec3d from, Vec3d to,
                                                CollisionChannel channel) const noexcept {
    if (world == nullptr) {
        Log::Warning(LogScriptWorld,
                     "Sparks 'World.Physics.Raycast' was called after its world was released; "
                     "it finds nothing");
        return Optional<TraceHit>();
    }

    HitResult hit;
    if (!LineTraceFirst(*world, from, to, QueryFilter::ByChannel(channel), QueryParams{}, hit)) {
        return Optional<TraceHit>();
    }

    TraceHit found;
    found.actor = WeakObjectRef<Actor>(hit.actor);
    found.component = WeakObjectRef<PrimitiveComponent>(hit.component);
    found.hit = Move(hit);
    return Optional<TraceHit>(Move(found));
}

Array<WeakObjectRef<Actor>> ScriptPhysicsSystem::OverlapSphere(Vec3d center, double radius,
                                                               CollisionChannel channel,
                                                               int32 max) const noexcept {
    Array<WeakObjectRef<Actor>> actors(*allocator_);
    if (world == nullptr) {
        Log::Warning(LogScriptWorld,
                     "Sparks 'World.Physics.OverlapSphere' was called after its world was "
                     "released; it finds nothing");
        return actors;
    }

    if (!math::IsFinite(radius) || radius <= 0.0 || max < 1) {
        Log::Warning(LogScriptWorld,
                     "Sparks 'World.Physics.OverlapSphere' needs a positive finite radius and a "
                     "max of at least 1 (radius {Radius}, max {Max}); it finds nothing",
                     radius, max);
        return actors;
    }

    Array<OverlapResult> overlaps(*allocator_);
    auto found = OverlapAll(*world, center, Quatd(), CollisionShape::Sphere(radius),
                            QueryFilter::ByChannel(channel), QueryParams{}, overlaps);
    if (!found) {
        Log::Warning(LogScriptWorld,
                     "Sparks 'World.Physics.OverlapSphere' could not collect its overlaps "
                     "({Error}); it finds nothing",
                     ErrorCodeName(found.Error()));
        return actors;
    }

    for (const OverlapResult& overlap : overlaps) {
        if (actors.Size() >= static_cast<usize>(max)) {
            break;
        }

        bool seen = overlap.actor.IsNull();
        for (const WeakObjectRef<Actor>& actor : actors) {
            seen = seen || actor.Handle() == overlap.actor;
        }

        if (seen) {
            continue;
        }

        if (auto pushed = actors.TryPushBack(WeakObjectRef<Actor>(overlap.actor)); !pushed) {
            Log::Warning(
                LogScriptWorld,
                "Sparks 'World.Physics.OverlapSphere' could not hold its result ({Error}); "
                "it finds nothing",
                ErrorCodeName(pushed.Error()));
            actors.Clear();
            return actors;
        }
    }

    return actors;
}

} // namespace rocks
