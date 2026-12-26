#include <Abilities/AbilityTargetData.h>
#include <Abilities/TargetRadiusActor.h>
#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Debug/DebugDraw.h>
#include <World/Physics/WorldCollision.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr int32 AreaSegments = 24;

struct NearActor {
    ObjectHandle actor{};
    double distanceSquared = 0.0;
};

} // namespace

TargetRadiusActor::TargetRadiusActor(Allocator& allocator) noexcept
    : AbilityTargetActor(allocator) {
}

TargetRadiusActor::~TargetRadiusActor() noexcept {
}

Result<void> TargetRadiusActor::CheckSettings() const noexcept {
    return math::IsFinite(radius) && radius >= 0.0
               ? AbilityTargetActor::CheckSettings()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

void TargetRadiusActor::OnAim() noexcept {
    center_ = SourceTransform().translation;
    if (debugDraw) {
        DrawDebugSphere(GetWorld(), center_, static_cast<float>(radius), AreaSegments,
                        Color::Green());
    }
}

Vec3d TargetRadiusActor::AimLocation() const noexcept {
    return center_;
}

Result<void> TargetRadiusActor::CollectTargets(AbilityTargetData& targets) noexcept {
    World& world = GetWorld();
    Allocator& allocator = world.Objects().ObjectAllocator();
    const Vec3d center = center_;
    const uint64 types = pawnsOnly ? CollisionObjectTypeBit(CollisionChannel::Pawn)
                                   : AllObjectTypes(world.CollisionProfiles());
    Array<OverlapResult> overlaps(allocator);
    const auto found = OverlapAll(world, center, Quatd::Identity(), CollisionShape::Sphere(radius),
                                  QueryFilter::ByObjectTypes(types), {}, overlaps);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    // 한 Actor의 여러 컴포넌트가 닿을 수 있다.
    HashSet<ObjectHandle> seen(allocator);
    Array<NearActor> near(allocator);
    for (const OverlapResult& overlap : overlaps) {
        if (seen.Contains(overlap.actor) || !Passes(overlap.actor)) {
            continue;
        }

        const auto place = world.With<Actor>(
            overlap.actor, [](const Actor& actor) noexcept { return actor.ActorLocation(); });
        if (!place) {
            continue;
        }

        if (const auto added = seen.Add(overlap.actor); !added) {
            return Result<void>::Failure(added.Error());
        }

        const NearActor entry{overlap.actor, (place.Value() - center).LengthSquared()};
        if (auto added = near.TryPushBack(entry); !added) {
            return added;
        }
    }

    if (near.IsEmpty()) {
        return Result<void>::Success();
    }

    algo::Sort(near.View(), [](const NearActor& first, const NearActor& second) noexcept {
        return first.distanceSquared < second.distanceSquared;
    });
    Array<ObjectHandle> actors(allocator);
    if (auto reserved = actors.TryReserve(near.Size()); !reserved) {
        return reserved;
    }

    for (const NearActor& entry : near) {
        if (auto added = actors.TryPushBack(entry.actor); !added) {
            return added;
        }
    }

    return targets.AddActors(actors.View(), center);
}

} // namespace rocks
