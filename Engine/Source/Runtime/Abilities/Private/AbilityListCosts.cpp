#include "AbilityList.h"
#include "AbilityListScopes.h"
#include "AbilitySystemState.h"
#include "AttributeSolver.h"
#include "EffectSpecAccess.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/Ability.generated.h>
#include <Abilities/Ability.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <World/World.h>

// 능력의 비용과 재사용 대기, 능력이 쓰는 효과다(Docs/Design/Abilities 6.5절).
namespace rocks::detail {

// --- 능력의 적용 값 ---

Result<AbilityEffectSpec> AbilityList::MakeSpec(const AbilityGrant& grant, uint32 effect) noexcept {
    AbilitySystemComponent& component = owner_.Component();
    AbilityEffectContext context = component.MakeEffectContext();
    context.sourceObject = grant.sourceObject;
    context.ability = HandleOf(grant);
    context.abilityDefinition = grant.asset;
    context.abilityLevel = grant.level;
    auto spec = component.MakeEffectSpec(grant.templates, effect, grant.level, Move(context));
    if (!spec) {
        return spec;
    }

    auto added = EffectSpecAccess::State(spec.Value()).AddSourceTags(grant.tags);
    return added ? Move(spec) : Result<AbilityEffectSpec>::Failure(added.Error());
}

Result<AbilityEffectSpec> AbilityList::MakeSpec(const AbilityInstance& instance,
                                                Name effect) noexcept {
    for (const AbilityDefinitionTemplate::NamedEffect& entry :
         instance.grant->Definition().effects) {
        if (entry.name == effect) {
            return MakeSpec(*instance.grant, entry.effect);
        }
    }

    return Result<AbilityEffectSpec>::Failure(ErrorCode::NotFound);
}

Result<AbilityEffectSpec> AbilityList::MakePrice(AbilityInstance& instance, uint32 effect,
                                                 PreparePrice prepare) noexcept {
    using Made = Result<AbilityEffectSpec>;
    auto spec = MakeSpec(*instance.grant, effect);
    if (!spec) {
        return spec;
    }

    auto prepared = Result<void>::Failure(ErrorCode::Destroyed);
    {
        const AttributeSolver::Calculation calculating;
        (void)Call(instance,
                   [&](Ability& ability) noexcept { prepared = (ability.*prepare)(spec.Value()); });
    }

    AttributeSolver::FlushWaiting();
    return prepared ? Move(spec) : Made::Failure(prepared.Error());
}

// --- 검사 ---

bool AbilityList::IsCoolingDown(const AbilityGrant& grant) const noexcept {
    // 사전이 있는 World라 태그의 수도 있다. 빈 집합이면 거짓이다.
    return owner_.Tags()->Owned().HasAny(grant.Definition().cooldownBlocks);
}

bool AbilityList::Covers(const EffectSpecState& cost) const noexcept {
    const Array<EffectModifierTemplate>& modifiers = cost.Effect().modifiers;
    const Span<const EffectSpecState::ModifierValue> values = cost.Modifiers();
    const auto applies = [&](usize index) noexcept {
        return modifiers[index].sourceTags.Matches(cost.SourceTags()) &&
               modifiers[index].targetTags.Matches(cost.TargetTags());
    };
    for (usize index = 0; index < modifiers.Size(); ++index) {
        if (!applies(index)) {
            continue;
        }

        const AttributeNode* const node = owner_.Attributes().Find(modifiers[index].attribute);
        if (node == nullptr || !node->HasValue()) {
            return false;
        }

        // 같은 수치의 변경은 함께 본다.
        float total = 0.0f;
        for (usize other = 0; other < modifiers.Size(); ++other) {
            if (modifiers[other].attribute == modifiers[index].attribute && applies(other)) {
                total += values[other].stacked;
            }
        }

        if (total < 0.0f && node->value.currentValue + total < 0.0f) {
            return false;
        }
    }

    return true;
}

Result<bool> AbilityList::CanPay(EffectSpecState& cost) noexcept {
    if (auto captured = cost.CaptureTarget(owner_); !captured) {
        return Result<bool>::Failure(captured.Error());
    }

    if (auto calculated = cost.CalculateModifiers(owner_); !calculated) {
        // 셈하지 못한 까닭은 로그에 있다. 공짜로 하지 않는다.
        return calculated.Error() == ErrorCode::InvalidArgument
                   ? Result<bool>::Success(false)
                   : Result<bool>::Failure(calculated.Error());
    }

    return Result<bool>::Success(Covers(cost));
}

Result<AbilityFailure> AbilityList::CheckPrices(const AbilityGrant& grant) noexcept {
    using Checked = Result<AbilityFailure>;
    if (IsCoolingDown(grant)) {
        return Checked::Success(AbilityFailure::Cooldown);
    }

    const Optional<uint32>& cost = grant.Definition().cost;
    if (!cost.HasValue()) {
        return Checked::Success(AbilityFailure::None);
    }

    auto spec = MakePrice(*grant.primary, cost.Value(), &Ability::PrepareCost);
    if (!spec) {
        return Checked::Failure(spec.Error());
    }

    // 묻는 동안 미룬 알림이 능력을 뺄 수 있다.
    if (grant.gone) {
        return Checked::Failure(ErrorCode::NotFound);
    }

    const auto payable = CanPay(EffectSpecAccess::State(spec.Value()));
    if (!payable) {
        return Checked::Failure(payable.Error());
    }

    return Checked::Success(payable.Value() ? AbilityFailure::None : AbilityFailure::Cost);
}

// --- 내기 ---

AbilityFailure AbilityList::Commit(AbilityInstance& instance, Payment payment) noexcept {
    const bool runs = instance.phase == Phase::Running || instance.phase == Phase::Ending;
    if (closed_ || !runs || AttributeSolver::IsSolving()) {
        return AbilityFailure::Rejected;
    }

    const Lock lock(*this);
    const SharedPtr<AbilityInstance> held = instance.SharedFromThis();
    const SharedPtr<AbilityGrant> grant = instance.grant->SharedFromThis();
    const auto paid = Pay(*grant, instance, payment);
    if (closed_) {
        return AbilityFailure::Rejected;
    }

    if (!paid) {
        ReportGrant(*grant, ErrorCodeName(paid.Error()));
        return AbilityFailure::Rejected;
    }

    if (paid.Value() == AbilityFailure::None && payment == Payment::CostAndCooldown) {
        Notify({.kind = AbilityEventKind::Committed}, *grant);
    }

    return paid.Value();
}

Result<AbilityFailure> AbilityList::Pay(const AbilityGrant& grant, AbilityInstance& instance,
                                        Payment payment) noexcept {
    using Paid = Result<AbilityFailure>;
    // 먼저 둘 다 묻는다. 그래야 하나만 내는 일이 없다.
    const AbilityDefinitionTemplate& data = grant.Definition();
    Optional<AbilityEffectSpec> cooldown;
    Optional<AbilityEffectSpec> cost;
    if (payment != Payment::Cost && data.cooldown.HasValue()) {
        const auto asked = AskCooldown(grant, instance, cooldown);
        if (!asked || !asked.Value()) {
            return asked ? Paid::Success(AbilityFailure::Cooldown) : Paid::Failure(asked.Error());
        }
    }

    if (payment != Payment::Cooldown && data.cost.HasValue()) {
        const auto asked = AskCost(grant, instance, cost);
        if (!asked || !asked.Value()) {
            return asked ? Paid::Success(AbilityFailure::Cost) : Paid::Failure(asked.Error());
        }
    }

    AbilityEffectHandle attached;
    if (cooldown.HasValue()) {
        const auto applied = owner_.Effects().Apply(EffectSpecAccess::State(cooldown.Value()));
        if (!applied) {
            return Paid::Failure(applied.Error());
        }

        if (applied.Value().outcome == AbilityEffectOutcome::Refused) {
            return Paid::Success(AbilityFailure::Cooldown);
        }

        attached = applied.Value().effect;
    }

    if (!cost.HasValue()) {
        return Paid::Success(AbilityFailure::None);
    }

    const auto paid = PayCost(cost.Value());
    // 대기가 붙은 것을 들은 쪽이 컴포넌트를 World에서 빼면 되돌릴 것도 없다.
    if (closed_ || (paid && paid.Value())) {
        return Paid::Success(AbilityFailure::None);
    }

    if (!attached.IsNull()) {
        TakeBackCooldown(grant, attached, cooldown.Value().StackCount());
    }

    return paid ? Paid::Success(AbilityFailure::Cost) : Paid::Failure(paid.Error());
}

Result<bool> AbilityList::AskCooldown(const AbilityGrant& grant, AbilityInstance& instance,
                                      Optional<AbilityEffectSpec>& out) noexcept {
    using Asked = Result<bool>;
    if (IsCoolingDown(grant)) {
        return Asked::Success(false);
    }

    const AbilityDefinitionTemplate& data = grant.Definition();
    auto spec = MakePrice(instance, data.cooldown.Value(), &Ability::PrepareCooldown);
    if (!spec) {
        return Asked::Failure(spec.Error());
    }

    for (const tags::TagId tag : data.cooldownTags.Tags()) {
        if (auto added = spec.Value().AddGrantedTag(tag); !added) {
            return Asked::Failure(added.Error());
        }
    }

    return Rehearse(Move(spec.Value()), out);
}

Result<bool> AbilityList::AskCost(const AbilityGrant& grant, AbilityInstance& instance,
                                  Optional<AbilityEffectSpec>& out) noexcept {
    using Asked = Result<bool>;
    auto spec = MakePrice(instance, grant.Definition().cost.Value(), &Ability::PrepareCost);
    if (!spec) {
        return Asked::Failure(spec.Error());
    }

    auto accepted = Rehearse(Move(spec.Value()), out);
    return accepted && accepted.Value()
               ? Asked::Success(Covers(EffectSpecAccess::State(out.Value())))
               : Move(accepted);
}

Result<bool> AbilityList::Rehearse(AbilityEffectSpec&& spec,
                                   Optional<AbilityEffectSpec>& out) noexcept {
    using Asked = Result<bool>;
    // 묻는 동안 미룬 알림이 컴포넌트를 World에서 뺄 수 있다. 그러면 NotReady다.
    const auto refusal = owner_.Effects().Rehearse(EffectSpecAccess::Shared(spec));
    if (!refusal) {
        return Asked::Failure(refusal.Error());
    }

    if (refusal.Value() != AbilityEffectRefusal::None) {
        return Asked::Success(false);
    }

    out.Emplace(Move(spec));
    return Asked::Success(true);
}

Result<bool> AbilityList::PayCost(AbilityEffectSpec& cost) noexcept {
    using Paid = Result<bool>;
    if (closed_) {
        return Paid::Failure(ErrorCode::NotReady);
    }

    // 대기가 붙은 것을 들은 쪽이 수치를 바꿨을 수 있다.
    EffectSpecState& state = EffectSpecAccess::State(cost);
    auto payable = CanPay(state);
    if (!payable || !payable.Value()) {
        return payable;
    }

    const auto applied = owner_.Effects().Apply(state);
    return applied ? Paid::Success(applied.Value().outcome != AbilityEffectOutcome::Refused)
                   : Paid::Failure(applied.Error());
}

void AbilityList::TakeBackCooldown(const AbilityGrant& grant, const AbilityEffectHandle& cooldown,
                                   uint32 stacks) noexcept {
    const AbilityDefinitionTemplate& data = grant.Definition();
    const AbilityTemplateSet& effects = *grant.templates;
    Log::Error(LogAbilities,
               "Ability {Asset} takes its cooldown ({Cooldown}) back, because its cost ({Cost}) "
               "was accepted before the cooldown and refused after it",
               data.name, effects.Effect(data.cooldown.Value()).name,
               effects.Effect(data.cost.Value()).name);
    // 게임이 이미 지웠으면 할 일이 없다.
    const auto removed = owner_.Effects().Remove(cooldown.serial, stacks);
    if (!removed && removed.Error() != ErrorCode::NotFound) {
        ReportGrant(grant, ErrorCodeName(removed.Error()));
    }
}

// --- 조회 ---

Optional<AbilityCooldownTime>
AbilityList::CooldownRemaining(const AbilityGrant& grant) const noexcept {
    if (closed_ || !grant.templates || !IsCoolingDown(grant)) {
        return {};
    }

    const tags::TagIdSet& blocks = grant.Definition().cooldownBlocks;
    const double now = owner_.Effects().Now();
    AbilityCooldownTime time;
    bool found = false;
    (void)owner_.Effects().ForEach([&](const ActiveEffect& effect) noexcept {
        const EffectSpecState& spec = effect.Spec();
        const bool blocking = !effect.IsInhibited() && (spec.Effect().grantedTags.HasAny(blocks) ||
                                                        spec.grantedTags.HasAny(blocks));
        if (!blocking) {
            return Result<void>::Success();
        }

        if (!effect.HasDuration()) {
            time.endless = true;
            return Result<void>::Success();
        }

        const float remaining = static_cast<float>(math::Max(effect.EndTime() - now, 0.0));
        if (!found || remaining > time.remaining) {
            time.remaining = remaining;
            time.duration = static_cast<float>(effect.duration);
        }

        found = true;
        return Result<void>::Success();
    });
    if (time.endless || !found) {
        return AbilityCooldownTime{.endless = true};
    }

    return time;
}

} // namespace rocks::detail
