#include "AbilityInstance.h"
#include "AbilitySystemAccess.h"
#include "AbilitySystemState.h"
#include "ApplySpecToTargets.h"
#include "AttributeSolver.h"
#include "EffectSpecAccess.h"

#include <Abilities/Ability.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AbilityTargetActors.generated.h>
#include <Abilities/AbilityTargetActors.h>
#include <Abilities/AbilityTargetData.h>
#include <Abilities/AbilityWorldSubsystem.h>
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

// 적용을 부른 능력의 시작 하나다. 그것이 끝났는지 본다.
class CallerRun {
public:
    explicit CallerRun(SharedPtr<const detail::AbilityInstance> instance) noexcept
        : instance_(Move(instance)), run_(instance_->run), wasActive_(instance_->IsActive()) {
    }

    // 돌지 않는 능력이나 OnEnd에서 부른 것은 끝날 시작이 없다.
    bool HasEnded() const noexcept {
        return wasActive_ && !(instance_->IsActive() && instance_->run == run_);
    }

private:
    SharedPtr<const detail::AbilityInstance> instance_;
    uint64 run_;
    bool wasActive_;
};

// caller는 능력이 부른 것이 아니면 null이다.
Result<uint32> ApplyToTargets(World& world, const AbilityTargetData& data,
                              const AbilityEffectSpec& spec, Array<AbilityEffectHandle>* attached,
                              const CallerRun* caller) noexcept {
    using Applied = Result<uint32>;
    if (detail::AttributeSolver::IsSolving()) {
        return Applied::Failure(ErrorCode::Busy);
    }

    // 아래에서 만나는 NotReady는 대상 하나의 사정이 된다.
    if (world.GetSubsystem<AbilityWorldSubsystem>() == nullptr) {
        return Applied::Failure(ErrorCode::NotReady);
    }

    Array<EffectTarget> targets(world.Objects().ObjectAllocator());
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
    uint32 applied = 0;
    ErrorCode first = ErrorCode::None;
    const auto note = [&](ErrorCode error) noexcept {
        first = first == ErrorCode::None ? error : first;
    };
    // 적용이 부른 게임 코드가 쓰는 쪽을 World에서 뺄 수 있다. 아래에서는 world만 쓴다.
    for (const EffectTarget& target : targets) {
        // 끝난 시작이 붙인 효과는 떼 줄 사람이 없다.
        if (caller != nullptr && caller->HasEnded()) {
            break;
        }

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
        if (!state) {
            continue;
        }

        const auto result =
            state->Effects().Apply(detail::EffectSpecAccess::State(working.Value()));
        if (!result) {
            // NotReady는 적용하는 도중에 대상이 World를 떠난 것이다. 사라진 Actor와 같다.
            if (result.Error() != ErrorCode::NotReady) {
                note(result.Error());
            }

            continue;
        }

        const AbilityEffectApplied& outcome = result.Value();
        const bool attaches =
            attached != nullptr && outcome.outcome == AbilityEffectOutcome::Attached;
        if (attaches && caller != nullptr && caller->HasEnded()) {
            // 이 적용이 시작을 끝냈다. OnEnd는 아직 적지 않은 이 효과를 떼지 못했다.
            if (outcome.addedStacks != 0) {
                const auto removed =
                    state->Effects().Remove(outcome.effect.serial, outcome.addedStacks);
                if (!removed && removed.Error() != ErrorCode::NotFound) {
                    note(removed.Error());
                }
            }

            break;
        }

        applied += outcome.outcome != AbilityEffectOutcome::Refused ? 1 : 0;
        if (attaches) {
            // 자리는 잡아 두었다. 적용이 부른 게임 코드가 목록을 바꿨을 때만 실패할 수 있다.
            if (auto added = attached->TryPushBack(outcome.effect); !added) {
                note(added.Error());
            }
        }
    }

    return first == ErrorCode::None ? Applied::Success(applied) : Applied::Failure(first);
}

} // namespace

Result<uint32> detail::ApplySpecToTargets(World& world, const AbilityTargetData& data,
                                          const AbilityEffectSpec& spec) noexcept {
    return ApplyToTargets(world, data, spec, nullptr, nullptr);
}

Result<uint32>
AbilitySystemComponent::ApplyEffectToTargets(const AbilityTargetData& data,
                                             const AbilityEffectSpec& spec,
                                             Array<AbilityEffectHandle>* attached) noexcept {
    return state_ ? ApplyToTargets(GetWorld(), data, spec, attached, nullptr)
                  : Result<uint32>::Failure(ErrorCode::NotReady);
}

Result<uint32> Ability::ApplyEffectToTargets(const AbilityTargetData& data, Name effect,
                                             Array<AbilityEffectHandle>* attached) noexcept {
    const auto spec = MakeEffectSpec(effect);
    if (!spec) {
        return Result<uint32>::Failure(spec.Error());
    }

    const CallerRun caller(instance_->SharedFromThis());
    return ApplyToTargets(AbilitySystem()->GetWorld(), data, spec.Value(), attached, &caller);
}

Result<AbilityTargetData> Ability::FilterTargets(const AbilityTargetData& data,
                                                 const AbilityTargetFilter& filter) const noexcept {
    AbilitySystemComponent* const abilities = AbilitySystem();
    return abilities != nullptr
               ? FilterAbilityTargets(abilities->GetWorld(), data, filter, AvatarActor())
               : Result<AbilityTargetData>::Failure(ErrorCode::NotReady);
}

} // namespace rocks
