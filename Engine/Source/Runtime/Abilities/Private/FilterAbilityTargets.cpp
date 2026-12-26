#include "AbilityTargetSieve.h"

#include <Abilities/AbilityTargetActors.generated.h>
#include <Abilities/AbilityTargetActors.h>
#include <Abilities/FilterAbilityTargets.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Object/ObjectAccessContext.h>
#include <World/Physics/HitResult.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

using detail::AbilityTargetSieve;

Result<void> FilterActors(AbilityTargetSieve& sieve, const AbilityTargetActors& source,
                          AbilityTargetData& out, Allocator& allocator) noexcept {
    Array<ObjectHandle> kept(allocator);
    for (const WeakObjectRef<Actor>& actor : source.actors) {
        // Keeps는 빈 handle을 벽에 맞은 자리로 본다. 여기서는 없는 Actor다.
        if (actor.Handle().IsNull()) {
            continue;
        }

        const auto keeps = sieve.Keeps(actor.Handle());
        if (!keeps) {
            return Result<void>::Failure(keeps.Error());
        }

        if (!keeps.Value()) {
            continue;
        }

        if (auto added = kept.TryPushBack(actor.Handle()); !added) {
            return added;
        }
    }

    return kept.IsEmpty() ? Result<void>::Success() : out.AddActors(kept.View(), source.origin);
}

Result<void> FilterHit(AbilityTargetSieve& sieve, const HitResult& hit,
                       AbilityTargetData& out) noexcept {
    const auto keeps = sieve.Keeps(hit.actor);
    if (!keeps) {
        return Result<void>::Failure(keeps.Error());
    }

    return keeps.Value() ? out.AddHit(hit) : Result<void>::Success();
}

Result<void> CopyItem(const InstancedStruct<>& item, AbilityTargetData& out,
                      Allocator& allocator) noexcept {
    auto copy = item.TryClone(allocator);
    return copy ? out.Add(Move(copy.Value())) : Result<void>::Failure(copy.Error());
}

} // namespace

Result<AbilityTargetData> FilterAbilityTargets(World& world, const AbilityTargetData& data,
                                               const AbilityTargetFilter& filter,
                                               ObjectHandle self) noexcept {
    using Filtered = Result<AbilityTargetData>;
    // 부르는 쪽이 다른 Registry의 문맥(에셋 객체의 콜백)에 있을 수 있다.
    const ObjectAccessScope scope(world.Access());
    Allocator& allocator = world.Objects().ObjectAllocator();
    AbilityTargetSieve sieve(world, filter, self, allocator);
    if (auto usable = sieve.Check(); !usable) {
        return Filtered::Failure(usable.Error());
    }

    AbilityTargetData out(world);
    for (const InstancedStruct<>& item : data.Items()) {
        const auto* const actors = item.Get<AbilityTargetActors>();
        const auto* const hit = item.Get<HitResult>();
        const auto done = actors != nullptr ? FilterActors(sieve, *actors, out, allocator)
                          : hit != nullptr  ? FilterHit(sieve, *hit, out)
                                            : CopyItem(item, out, allocator);
        if (!done) {
            return Filtered::Failure(done.Error());
        }
    }

    return Filtered::Success(Move(out));
}

} // namespace rocks
