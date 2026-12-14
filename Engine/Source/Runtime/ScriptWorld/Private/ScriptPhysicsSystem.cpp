#include "ScriptWorldLog.h"

#include <ScriptWorld/ScriptPhysicsSystem.generated.h>
#include <ScriptWorld/ScriptPhysicsSystem.h>
#include <ScriptWorld/TraceHit.generated.h>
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

} // namespace rocks
