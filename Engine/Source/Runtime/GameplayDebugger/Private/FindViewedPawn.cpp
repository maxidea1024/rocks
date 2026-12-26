#include "FindViewedPawn.h"

#include <Core/Math/MathUtility.h>
#include <Gameplay/Components/SpectatorPawnMovement.generated.h>
#include <Gameplay/Components/SpectatorPawnMovement.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <World/World.h>

namespace rocks::detail {

ObjectHandle FindViewedPawn(World& world, const ViewedPawnQuery& query) noexcept {
    const double minCosine =
        math::Cos(math::DegreesToRadians(math::Min(query.maxAngleDegrees, 180.0)));
    ObjectHandle best;
    double bestCosine = minCosine;
    double bestDistance = query.maxDistance;
    world.ForEachActor([&](ObjectHandle candidate) noexcept {
        if (candidate == query.ownPawn || world.IsDestroyRequested(candidate)) {
            return;
        }

        Vec3d location;
        const auto isSeen = world.With<Pawn>(candidate, [&](Pawn& pawn) noexcept {
            location = pawn.ActorLocation();
            return !pawn.IsHidden() && pawn.GetActorEnableCollision();
        });
        if (!isSeen || !isSeen.Value()) {
            return;
        }

        const Vec3d offset = location - query.location;
        const double distance = offset.Length();
        if (!(distance > 0.0) || distance > query.maxDistance) {
            return;
        }

        const double cosine = Dot(offset, query.direction) / distance;
        const bool isBetter = cosine > bestCosine ||
                              (cosine == bestCosine && (best.IsNull() || distance < bestDistance));
        if (isBetter && world.FindComponent<SpectatorPawnMovement>(candidate).IsNull()) {
            best = candidate;
            bestCosine = cosine;
            bestDistance = distance;
        }
    });
    return best;
}

} // namespace rocks::detail
