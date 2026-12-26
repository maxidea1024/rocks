#include "AbilityScriptValues.h"

#include <Abilities/AbilityTargetActors.generated.h>
#include <Abilities/AbilityTargetActors.h>
#include <Abilities/AbilityTargetLocation.generated.h>
#include <Abilities/AbilityTargetLocation.h>
#include <Abilities/Script/AbilityTargets.generated.h>
#include <Abilities/Script/AbilityTargets.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <World/Physics/HitResult.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

using Values = detail::AbilityScriptValues;

// item의 Actor마다 부른다. 사라진 것은 건너뛴다. call이 거짓을 돌려주면 멈추고 거짓이다.
template <class Call>
bool ForEachTargetActor(World& world, const InstancedStruct<>& item, Call&& call) noexcept {
    if (const auto* const hit = item.Get<HitResult>()) {
        return !Values::IsHere(world, hit->actor) || call(hit->actor);
    }

    const auto* const chosen = item.Get<AbilityTargetActors>();
    if (chosen == nullptr) {
        return true;
    }

    for (const WeakObjectRef<Actor>& actor : chosen->actors) {
        if (Values::IsHere(world, actor.Handle()) && !call(actor.Handle())) {
            return false;
        }
    }

    return true;
}

} // namespace

AbilityTargets::AbilityTargets(Allocator& allocator) noexcept
    : AbilityScriptObject(allocator), allocator_(&allocator) {
}

AbilityTargets::~AbilityTargets() noexcept = default;

bool AbilityTargets::HasValue() const noexcept {
    return data_.HasValue();
}

void AbilityTargets::DropValue() noexcept {
    data_.Reset();
}

const InstancedStruct<>* AbilityTargets::FindItem(int32 index) const noexcept {
    return index >= 0 && index < Count() ? &data_.Value().Items()[static_cast<usize>(index)]
                                         : nullptr;
}

// --- 읽기 ---

int32 AbilityTargets::Count() const noexcept {
    return CheckValue("Count") ? static_cast<int32>(data_.Value().Size()) : 0;
}

Array<WeakObjectRef<Actor>> AbilityTargets::ActorsAt(int32 index) const noexcept {
    Array<WeakObjectRef<Actor>> actors(*allocator_);
    const InstancedStruct<>* const item = FindItem(index);
    if (item == nullptr) {
        return actors;
    }

    Result<void> added = Result<void>::Success();
    (void)ForEachTargetActor(BoundWorld(), *item, [&](ObjectHandle actor) noexcept {
        added = actors.TryPushBack(WeakObjectRef<Actor>(actor));
        return added.IsOk();
    });
    if (!Check("ActorsAt", added)) {
        actors.Clear();
    }

    return actors;
}

Array<WeakObjectRef<Actor>> AbilityTargets::AllActors() const noexcept {
    constexpr StringView Function("AllActors");
    Array<WeakObjectRef<Actor>> actors(*allocator_);
    if (!CheckValue(Function)) {
        return actors;
    }

    Result<void> added = Result<void>::Success();
    const auto addNew = [&](ObjectHandle actor) noexcept {
        for (const WeakObjectRef<Actor>& known : actors) {
            if (known.Handle() == actor) {
                return true;
            }
        }

        added = actors.TryPushBack(WeakObjectRef<Actor>(actor));
        return added.IsOk();
    };
    for (const InstancedStruct<>& item : data_.Value().Items()) {
        if (!ForEachTargetActor(BoundWorld(), item, addNew)) {
            break;
        }
    }

    if (!Check(Function, added)) {
        actors.Clear();
    }

    return actors;
}

bool AbilityTargets::HasActor(WeakObjectRef<Actor> actor) const noexcept {
    if (!CheckValue("HasActor")) {
        return false;
    }

    const auto isOther = [&](ObjectHandle found) noexcept { return found != actor.Handle(); };
    for (const InstancedStruct<>& item : data_.Value().Items()) {
        if (!ForEachTargetActor(BoundWorld(), item, isOther)) {
            return true;
        }
    }

    return false;
}

Optional<Vec3d> AbilityTargets::LocationAt(int32 index) const noexcept {
    return FindItem(index) != nullptr ? data_.Value().TargetLocation(static_cast<usize>(index))
                                      : Optional<Vec3d>();
}

Optional<Vec3d> AbilityTargets::OriginAt(int32 index) const noexcept {
    const InstancedStruct<>* const item = FindItem(index);
    if (item == nullptr) {
        return {};
    }

    if (const auto* const hit = item->Get<HitResult>()) {
        return Optional<Vec3d>(hit->traceStart);
    }

    if (const auto* const place = item->Get<AbilityTargetLocation>()) {
        return Optional<Vec3d>(place->origin);
    }

    const auto* const chosen = item->Get<AbilityTargetActors>();
    return chosen != nullptr ? chosen->origin : Optional<Vec3d>();
}

Optional<TraceHit> AbilityTargets::HitAt(int32 index) const noexcept {
    const InstancedStruct<>* const item = FindItem(index);
    const auto* const hit = item != nullptr ? item->Get<HitResult>() : nullptr;
    return hit != nullptr ? Optional<TraceHit>(Values::FromHit(*hit)) : Optional<TraceHit>();
}

// --- 넣기 ---

template <class Add>
bool AbilityTargets::AddWith(StringView function, Add&& add) noexcept {
    return CheckValue(function) && Check(function, add(data_.Value()));
}

bool AbilityTargets::AddActor(WeakObjectRef<Actor> actor) noexcept {
    return AddWith("AddActor", [&](AbilityTargetData& data) noexcept {
        const ObjectHandle added = actor.Handle();
        return Values::IsHere(BoundWorld(), added)
                   ? data.AddActors(Span<const ObjectHandle>(&added, 1))
                   : Result<void>::Failure(ErrorCode::InvalidArgument);
    });
}

bool AbilityTargets::AddHit(const TraceHit& hit) noexcept {
    return AddWith("AddHit", [&](AbilityTargetData& data) noexcept {
        return data.AddHit(Values::ToHit(hit));
    });
}

bool AbilityTargets::AddLocation(Vec3d origin, Vec3d location) noexcept {
    return AddWith("AddLocation", [&](AbilityTargetData& data) noexcept {
        return data.AddLocation(origin, location);
    });
}

bool AbilityTargets::Append(WeakObjectRef<AbilityTargets> targets) noexcept {
    return AddWith("Append", [&](AbilityTargetData& data) noexcept -> Result<void> {
        const Values::Targets added = Values::Read(BoundWorld(), targets);
        if (added.data == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 자신을 붙여도 되고, 실패하면 그대로다.
        auto merged = data.TryClone();
        if (!merged) {
            return Result<void>::Failure(merged.Error());
        }

        for (const InstancedStruct<>& item : added.data->Items()) {
            auto copied = item.TryClone(*allocator_);
            if (!copied) {
                return Result<void>::Failure(copied.Error());
            }

            if (auto pushed = merged.Value().Add(Move(copied.Value())); !pushed) {
                return pushed;
            }
        }

        data = Move(merged.Value());
        return Result<void>::Success();
    });
}

} // namespace rocks
