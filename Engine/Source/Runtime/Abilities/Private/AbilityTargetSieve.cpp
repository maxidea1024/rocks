#include "AbilityTargetSieve.h"

#include <Base/InitializerList.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::detail {

AbilityTargetSieve::AbilityTargetSieve(World& world, const AbilityTargetFilter& filter,
                                       ObjectHandle self, Allocator& allocator) noexcept
    : world_(world), filter_(filter), self_(self), seen_(allocator) {
}

Result<void> AbilityTargetSieve::Check() const noexcept {
    if (filter_.requiredClass.IsNull()) {
        return Result<void>::Success();
    }

    const auto type = filter_.requiredClass.Resolve(world_.Objects().Types());
    return type ? Result<void>::Success() : Result<void>::Failure(type.Error());
}

Result<bool> AbilityTargetSieve::Keeps(ObjectHandle actor, bool includeLeaving) noexcept {
    if (actor.IsNull()) {
        const bool matches =
            filter_.self == AbilityTargetSelf::Any && filter_.requiredClass.IsNull();
        return Result<bool>::Success(matches != filter_.reversed);
    }

    if (!includeLeaving && world_.IsDestroyRequested(actor)) {
        return Result<bool>::Success(false);
    }

    const auto derived = world_.With<Actor>(actor, [&](const Actor& value) noexcept {
        return filter_.requiredClass.IsNull() || value.GetType().IsA(filter_.requiredClass.Id());
    });
    if (!derived || (MatchesSelf(actor) && derived.Value()) == filter_.reversed) {
        return Result<bool>::Success(false);
    }

    if (!filter_.unique) {
        return Result<bool>::Success(true);
    }

    if (seen_.Contains(actor)) {
        return Result<bool>::Success(false);
    }

    const auto added = seen_.Add(actor);
    return added ? Result<bool>::Success(true) : Result<bool>::Failure(added.Error());
}

bool AbilityTargetSieve::MatchesSelf(ObjectHandle actor) const noexcept {
    switch (filter_.self) {
    case AbilityTargetSelf::OnlySelf:
        return actor == self_;
    case AbilityTargetSelf::ExceptSelf:
        return !(actor == self_);
    case AbilityTargetSelf::Any:
        break;
    }

    return true;
}

} // namespace rocks::detail
