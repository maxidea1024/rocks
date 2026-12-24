#include "AbilitySystemAccess.h"
#include "AbilitySystemState.h"
#include "EffectSpecAccess.h"

#include <Abilities/Ability.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AbilityTargetActors.generated.h>
#include <Abilities/AbilityTargetActors.h>
#include <Abilities/AbilityTargetData.h>
#include <Abilities/FilterAbilityTargets.h>
#include <Abilities/FindAbilitySystem.h>
#include <World/Physics/HitResult.generated.h>
#include <World/World.h>

// 대상 자료에 효과를 적용한다(Docs/Design/Abilities 7.3절).
namespace rocks {

namespace {

// 효과를 받을 Actor 하나와 문맥에 적을 자리다.
struct EffectTarget {
    ObjectHandle actor{};
    Optional<HitResult> hit{};
    Optional<Vec3d> origin{};
};

Result<void> CollectTargets(const AbilityTargetData& data, Array<EffectTarget>& out) noexcept {
    for (const InstancedStruct<>& item : data.Items()) {
        if (const auto* const hit = item.Get<HitResult>()) {
            if (auto added = out.TryPushBack(EffectTarget{hit->actor, *hit, hit->traceStart});
                !added) {
                return added;
            }

            continue;
        }

        const auto* const chosen = item.Get<AbilityTargetActors>();
        if (chosen == nullptr) {
            continue;
        }

        for (const WeakObjectRef<Actor>& actor : chosen->actors) {
            if (auto added = out.TryPushBack(EffectTarget{actor.Handle(), {}, chosen->origin});
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<uint32>
AbilitySystemComponent::ApplyEffectToTargets(const AbilityTargetData& data,
                                             const AbilityEffectSpec& spec,
                                             Array<AbilityEffectHandle>* attached) noexcept {
    using Applied = Result<uint32>;
    if (!state_) {
        return Applied::Failure(ErrorCode::NotReady);
    }

    Array<EffectTarget> targets(*allocator_);
    if (auto collected = CollectTargets(data, targets); !collected) {
        return Applied::Failure(collected.Error());
    }

    if (attached != nullptr) {
        if (auto reserved = attached->TryReserve(attached->Size() + targets.Size()); !reserved) {
            return Applied::Failure(reserved.Error());
        }
    }

    auto working = spec.TryClone();
    if (!working) {
        return Applied::Failure(working.Error());
    }

    AbilityEffectContext& context = working.Value().Context();
    const bool keepsHit = context.hit.HasValue();
    const bool keepsOrigin = context.origin.HasValue();
    World& world = GetWorld();
    uint32 applied = 0;
    ErrorCode first = ErrorCode::None;
    const auto note = [&](ErrorCode error) noexcept {
        first = first == ErrorCode::None ? error : first;
    };
    // 적용이 부른 게임 코드가 이 컴포넌트를 World에서 뺄 수 있다. 아래에서는 this를 쓰지 않는다.
    for (const EffectTarget& target : targets) {
        const ObjectHandle found = FindAbilitySystem(world, target.actor);
        if (found.IsNull()) {
            continue;
        }

        if (!keepsHit) {
            context.hit = target.hit;
        }

        if (!keepsOrigin) {
            context.origin = target.origin;
        }

        const SharedPtr<detail::AbilitySystemState> state =
            detail::AbilitySystemAccess::StateOf(world, found);
        const auto result =
            state ? state->Effects().Apply(detail::EffectSpecAccess::State(working.Value()))
                  : Result<AbilityEffectApplied>::Failure(ErrorCode::NotReady);
        if (!result) {
            note(result.Error());
            continue;
        }

        const AbilityEffectApplied& outcome = result.Value();
        applied += outcome.outcome != AbilityEffectOutcome::Refused ? 1 : 0;
        if (attached != nullptr && outcome.outcome == AbilityEffectOutcome::Attached) {
            // 자리는 잡아 두었다. 적용이 부른 게임 코드가 목록을 바꿨을 때만 실패할 수 있다.
            if (auto added = attached->TryPushBack(outcome.effect); !added) {
                note(added.Error());
            }
        }
    }

    return first == ErrorCode::None ? Applied::Success(applied) : Applied::Failure(first);
}

Result<uint32> Ability::ApplyEffectToTargets(const AbilityTargetData& data, Name effect,
                                             Array<AbilityEffectHandle>* attached) noexcept {
    const auto spec = MakeEffectSpec(effect);
    return spec ? AbilitySystem()->ApplyEffectToTargets(data, spec.Value(), attached)
                : Result<uint32>::Failure(spec.Error());
}

Result<AbilityTargetData> Ability::FilterTargets(const AbilityTargetData& data,
                                                 const AbilityTargetFilter& filter) const noexcept {
    AbilitySystemComponent* const abilities = AbilitySystem();
    return abilities != nullptr
               ? FilterAbilityTargets(abilities->GetWorld(), data, filter, AvatarActor())
               : Result<AbilityTargetData>::Failure(ErrorCode::NotReady);
}

} // namespace rocks
