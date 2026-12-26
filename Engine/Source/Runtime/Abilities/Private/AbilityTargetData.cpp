#include <Abilities/AbilityTargetActors.generated.h>
#include <Abilities/AbilityTargetActors.h>
#include <Abilities/AbilityTargetData.h>
#include <Abilities/AbilityTargetLocation.generated.h>
#include <Abilities/AbilityTargetLocation.h>
#include <Base/InitializerList.h>
#include <World/Physics/HitResult.generated.h>
#include <World/World.h>

namespace rocks {

AbilityTargetData::AbilityTargetData(World& world) noexcept
    : AbilityTargetData(world.Objects().Types(), world.Objects().ObjectAllocator()) {
}

AbilityTargetData::AbilityTargetData(TypeRegistry& types, Allocator& allocator) noexcept
    : types_(&types), allocator_(&allocator), items_(allocator) {
}

Result<AbilityTargetData> AbilityTargetData::TryClone() const noexcept {
    using Cloned = Result<AbilityTargetData>;
    AbilityTargetData copy(*types_, *allocator_);
    if (auto reserved = copy.items_.TryReserve(items_.Size()); !reserved) {
        return Cloned::Failure(reserved.Error());
    }

    for (const InstancedStruct<>& item : items_) {
        auto value = item.TryClone(*allocator_);
        if (!value) {
            return Cloned::Failure(value.Error());
        }

        if (auto added = copy.Add(Move(value.Value())); !added) {
            return Cloned::Failure(added.Error());
        }
    }

    return Cloned::Success(Move(copy));
}

Result<void> AbilityTargetData::AddActors(Span<const ObjectHandle> actors,
                                          const Optional<Vec3d>& origin) noexcept {
    AbilityTargetActors item(*allocator_);
    if (auto reserved = item.actors.TryReserve(actors.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle actor : actors) {
        if (auto added = item.actors.TryPushBack(WeakObjectRef<Actor>(actor)); !added) {
            return added;
        }
    }

    item.origin = origin;
    return Add(Move(item));
}

Result<void> AbilityTargetData::AddHit(const HitResult& hit) noexcept {
    return Add(HitResult(hit));
}

Result<void> AbilityTargetData::AddLocation(const Vec3d& origin, const Vec3d& location) noexcept {
    AbilityTargetLocation item;
    item.origin = origin;
    item.location = location;
    return Add(Move(item));
}

Result<void> AbilityTargetData::Add(InstancedStruct<>&& item) noexcept {
    return items_.TryPushBack(Move(item));
}

Optional<Vec3d> AbilityTargetData::TargetLocation(usize index) const noexcept {
    if (const HitResult* const hit = Find<HitResult>(index); hit != nullptr) {
        return Optional<Vec3d>(hit->location);
    }

    const AbilityTargetLocation* const place = Find<AbilityTargetLocation>(index);
    return place != nullptr ? Optional<Vec3d>(place->location) : Optional<Vec3d>();
}

} // namespace rocks
