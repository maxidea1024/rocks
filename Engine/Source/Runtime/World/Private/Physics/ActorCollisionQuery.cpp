#include <Collision/CollisionProfileTable.h>
#include <Collision/CollisionShape.h>
#include <Core/Assert.h>
#include <Core/Math/Quaternion.h>
#include <Core/Optional.h>
#include <Platform/Clock.h>
#include <World/Physics/ActorCollisionQuery.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/World.h>

namespace rocks {

namespace actor_collision_query {

// 비어 있으면 고르는 값이 잘못된 것이다.
Optional<QueryFilter> FilterOf(const World& world, const CollisionTrace& trace) noexcept {
    const CollisionProfileTable& profiles = world.CollisionProfiles();
    switch (trace.filter) {
    case CollisionTraceFilter::Channel:
        return QueryFilter::ByChannel(trace.channel);
    case CollisionTraceFilter::ObjectTypes:
        if (const uint64 types = trace.objectTypes & AllObjectTypes(profiles); types != 0) {
            return QueryFilter::ByObjectTypes(types);
        }

        return {};
    case CollisionTraceFilter::Profile:
        if (const CollisionProfile* profile = profiles.FindProfile(trace.profile)) {
            return QueryFilter::ByChannel(profile->objectType, profile->responses);
        }

        return {};
    }

    return {};
}

} // namespace actor_collision_query

ActorCollisionQuery::ActorCollisionQuery(const World& world, ObjectHandle actor) noexcept
    : world_(world), actor_(actor), thread_(platform::CurrentThreadId()) {
}

CollisionTraceResult ActorCollisionQuery::Trace(const CollisionTrace& trace,
                                                CollisionTraceHit& hit) const noexcept {
    ROCKS_ASSERT(platform::CurrentThreadId() == thread_);
    const Optional<QueryFilter> filter = actor_collision_query::FilterOf(world_, trace);
    if (!filter) {
        return CollisionTraceResult::InvalidFilter;
    }

    QueryParams params;
    params.traceComplex = trace.traceComplex;
    params.ignoreActors = Span<const ObjectHandle>(&actor_, 1);
    HitResult found;
    const bool isHit =
        trace.radius > 0.0
            ? ShapeTraceFirst(world_, trace.start, trace.end, Quatd(),
                              CollisionShape::Sphere(trace.radius), *filter, params, found)
            : LineTraceFirst(world_, trace.start, trace.end, *filter, params, found);
    if (!isHit) {
        return CollisionTraceResult::Clear;
    }

    hit.position = found.impactPoint;
    hit.normal = found.impactNormal;
    hit.center = found.location;
    return CollisionTraceResult::Hit;
}

} // namespace rocks
