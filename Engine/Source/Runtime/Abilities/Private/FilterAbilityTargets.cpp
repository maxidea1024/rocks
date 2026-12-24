#include <Abilities/AbilityTargetActors.generated.h>
#include <Abilities/AbilityTargetActors.h>
#include <Abilities/FilterAbilityTargets.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Move.h>
#include <Object/ObjectAccessContext.h>
#include <World/Actor.generated.h>
#include <World/Physics/HitResult.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// 거르기 한 번이다. 대상을 온 순서대로 본다.
class TargetSieve {
public:
    TargetSieve(World& world, const AbilityTargetFilter& filter, ObjectHandle self,
                Allocator& allocator) noexcept
        : world_(world), filter_(filter), self_(self), seen_(allocator) {
    }

    // actor가 남는지다.
    Result<bool> Keeps(ObjectHandle actor) noexcept {
        if (world_.IsDestroyRequested(actor)) {
            return Result<bool>::Success(false);
        }

        const auto derived = world_.With<Actor>(actor, [&](const Actor& value) noexcept {
            return filter_.requiredClass.IsNull() ||
                   value.GetType().IsA(filter_.requiredClass.Id());
        });
        if (!derived || (MatchesSelf(actor) && derived.Value()) == filter_.reversed) {
            return Result<bool>::Success(false);
        }

        if (!filter_.unique) {
            return Result<bool>::Success(true);
        }

        const bool repeated = seen_.Contains(actor);
        auto added = repeated ? Result<void>::Success() : Remember(actor);
        return added ? Result<bool>::Success(!repeated) : Result<bool>::Failure(added.Error());
    }

    // Actor가 없는 맞은 자리가 남는지다.
    bool KeepsNoActor() const noexcept {
        const bool matches =
            filter_.self == AbilityTargetSelf::Any && filter_.requiredClass.IsNull();
        return matches != filter_.reversed;
    }

private:
    bool MatchesSelf(ObjectHandle actor) const noexcept {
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

    Result<void> Remember(ObjectHandle actor) noexcept {
        auto added = seen_.Add(actor);
        return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    World& world_;
    const AbilityTargetFilter& filter_;
    ObjectHandle self_;
    HashSet<ObjectHandle> seen_;
};

Result<void> FilterActors(TargetSieve& sieve, const AbilityTargetActors& source,
                          AbilityTargetData& out, Allocator& allocator) noexcept {
    Array<ObjectHandle> kept(allocator);
    for (const WeakObjectRef<Actor>& actor : source.actors) {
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

Result<void> FilterHit(TargetSieve& sieve, const HitResult& hit, AbilityTargetData& out) noexcept {
    const auto keeps =
        hit.actor.IsNull() ? Result<bool>::Success(sieve.KeepsNoActor()) : sieve.Keeps(hit.actor);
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
    if (!filter.requiredClass.IsNull()) {
        const auto type = filter.requiredClass.Resolve(world.Objects().Types());
        if (!type) {
            return Filtered::Failure(type.Error());
        }
    }

    Allocator& allocator = world.Objects().ObjectAllocator();
    TargetSieve sieve(world, filter, self, allocator);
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
