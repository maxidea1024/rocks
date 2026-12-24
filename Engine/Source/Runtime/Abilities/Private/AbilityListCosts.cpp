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

namespace {

// tag나 그 상위 태그가 blocks에 있는지다.
bool IsBlocking(const tags::TagIdSet& blocks, tags::TagId tag) noexcept {
    for (const tags::TagId block : blocks.Tags()) {
        if (blocks.Dictionary().Matches(tag, block)) {
            return true;
        }
    }

    return false;
}

} // namespace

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

    EffectSpecState& state = EffectSpecAccess::State(spec.Value());
    auto added = state.AddCallerValues(grant.callerValues.View());
    if (added) {
        added = state.AddSourceTags(grant.tags);
    }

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

Result<AbilityEffectSpec> AbilityList::MakePrice(const AbilityGrant& grant,
                                                 AbilityInstance& instance, uint32 effect,
                                                 PreparePrice prepare) noexcept {
    using Made = Result<AbilityEffectSpec>;
    auto spec = MakeSpec(grant, effect);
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
    // 미룬 알림이 컴포넌트를 World에서 뺄 수 있다.
    if (closed_) {
        return Made::Failure(ErrorCode::NotReady);
    }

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

Result<bool> AbilityList::CanPay(EffectSpecState& cost, bool report) noexcept {
    using Asked = Result<bool>;
    if (auto captured = cost.CaptureTarget(owner_); !captured) {
        return Asked::Failure(captured.Error());
    }

    const auto calculated = cost.CalculateModifiers(owner_, report);
    AttributeSolver::FlushWaiting();
    if (closed_) {
        return Asked::Failure(ErrorCode::NotReady);
    }

    if (!calculated) {
        // 셈하지 못했다고 공짜로 하지 않는다.
        return calculated.Error() == ErrorCode::InvalidArgument
                   ? Asked::Success(false)
                   : Asked::Failure(calculated.Error());
    }

    return Asked::Success(Covers(cost));
}

Result<bool> AbilityList::CanPayExtra(AbilityInstance& instance) noexcept {
    bool payable = false;
    bool called = false;
    {
        const AttributeSolver::Calculation calculating;
        called =
            Call(instance, [&](Ability& ability) noexcept { payable = ability.CanPayExtraCost(); });
    }

    AttributeSolver::FlushWaiting();
    if (closed_) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    return called ? Result<bool>::Success(payable) : Result<bool>::Failure(ErrorCode::Destroyed);
}

Result<AbilityFailure> AbilityList::CheckPrices(const AbilityGrant& grant, bool report) noexcept {
    using Checked = Result<AbilityFailure>;
    if (IsCoolingDown(grant)) {
        return Checked::Success(AbilityFailure::Cooldown);
    }

    // 묻는 동안 미룬 알림이 능력을 뺄 수 있다.
    const auto failed = [&](ErrorCode error) noexcept {
        return Checked::Failure(grant.gone ? ErrorCode::NotFound : error);
    };
    if (const Optional<uint32>& cost = grant.Definition().cost; cost.HasValue()) {
        auto spec = MakePrice(grant, *grant.primary, cost.Value(), &Ability::PrepareCost);
        if (!spec || grant.gone) {
            return failed(spec.Error());
        }

        const auto payable = CanPay(EffectSpecAccess::State(spec.Value()), report);
        if (!payable || grant.gone) {
            return failed(payable.Error());
        }

        if (!payable.Value()) {
            return Checked::Success(AbilityFailure::Cost);
        }
    }

    const auto extra = CanPayExtra(*grant.primary);
    if (!extra || grant.gone) {
        return failed(extra.Error());
    }

    return Checked::Success(extra.Value() ? AbilityFailure::None : AbilityFailure::Cost);
}

// --- 내기 ---

AbilityFailure AbilityList::Commit(AbilityInstance& instance, Payment payment) noexcept {
    if (closed_ || !instance.commits || AttributeSolver::IsSolving()) {
        return AbilityFailure::Rejected;
    }

    const Lock lock(*this);
    const SharedPtr<AbilityInstance> held = instance.SharedFromThis();
    const SharedPtr<AbilityGrant> grant = instance.grant->SharedFromThis();
    const Nesting nesting(*world_);
    if (!nesting.CanApply()) {
        ReportGrant(*grant, "abilities and effects start each other too deep");
        return AbilityFailure::Rejected;
    }

    const auto paid = Pay(*grant, instance, payment);
    if (closed_) {
        return AbilityFailure::Rejected;
    }

    if (!paid && instance.grant == nullptr) {
        // 시작마다 만든 객체가 그사이 끝났다. 남은 것을 물을 곳이 없다.
        return AbilityFailure::Cancelled;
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
    // 먼저 모두 묻는다. 그래야 하나만 내는 일이 없다.
    const AbilityDefinitionTemplate& data = grant.Definition();
    Optional<AbilityEffectSpec> cooldown;
    Optional<AbilityEffectSpec> cost;
    if (payment != Payment::Cost && data.cooldown.HasValue()) {
        const auto asked = AskCooldown(grant, instance, cooldown);
        if (!asked || !asked.Value()) {
            return asked ? Paid::Success(AbilityFailure::Cooldown) : Paid::Failure(asked.Error());
        }
    }

    if (payment != Payment::Cooldown) {
        const auto asked = AskCost(grant, instance, cost);
        if (!asked || !asked.Value()) {
            return asked ? Paid::Success(AbilityFailure::Cost) : Paid::Failure(asked.Error());
        }
    }

    AbilityEffectHandle attached;
    uint32 added = 0;
    if (cooldown.HasValue()) {
        // 비용을 묻는 동안 미룬 알림이 대기를 걸었을 수 있다.
        if (IsCoolingDown(grant)) {
            return Paid::Success(AbilityFailure::Cooldown);
        }

        const auto applied = owner_.Effects().Apply(EffectSpecAccess::State(cooldown.Value()));
        if (!applied) {
            return Paid::Failure(applied.Error());
        }

        if (applied.Value().outcome == AbilityEffectOutcome::Refused) {
            return Paid::Success(AbilityFailure::Cooldown);
        }

        attached = applied.Value().effect;
        added = applied.Value().addedStacks;
    }

    if (payment == Payment::Cooldown) {
        return Paid::Success(AbilityFailure::None);
    }

    const auto paid = PayCost(instance, cost);
    // 대기가 붙은 것을 들은 쪽이 컴포넌트를 World에서 빼면 되돌릴 것도 없다.
    if (closed_ || (paid && paid.Value())) {
        return Paid::Success(AbilityFailure::None);
    }

    if (!attached.IsNull()) {
        if (instance.grant != nullptr) {
            Log::Error(LogAbilities,
                       "Ability {Asset} takes its cooldown ({Cooldown}) back, because its cost "
                       "could be paid before the cooldown started and can't be paid after it",
                       data.name, grant.templates->Effect(data.cooldown.Value()).name);
        }

        if (added != 0) {
            TakeBackCooldown(grant, attached, added);
        }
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
    auto spec = MakePrice(grant, instance, data.cooldown.Value(), &Ability::PrepareCooldown);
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
    if (const Optional<uint32>& cost = grant.Definition().cost; cost.HasValue()) {
        auto spec = MakePrice(grant, instance, cost.Value(), &Ability::PrepareCost);
        if (!spec) {
            return Asked::Failure(spec.Error());
        }

        auto accepted = Rehearse(Move(spec.Value()), out);
        if (!accepted || !accepted.Value()) {
            return accepted;
        }

        if (!Covers(EffectSpecAccess::State(out.Value()))) {
            return Asked::Success(false);
        }
    }

    return CanPayExtra(instance);
}

Result<bool> AbilityList::Rehearse(AbilityEffectSpec&& spec,
                                   Optional<AbilityEffectSpec>& out) noexcept {
    using Asked = Result<bool>;
    const auto refusal = owner_.Effects().Rehearse(EffectSpecAccess::Shared(spec));
    AttributeSolver::FlushWaiting();
    // 묻는 동안 미룬 알림이 컴포넌트를 World에서 뺄 수 있다.
    if (closed_) {
        return Asked::Failure(ErrorCode::NotReady);
    }

    if (!refusal) {
        return Asked::Failure(refusal.Error());
    }

    if (refusal.Value() != AbilityEffectRefusal::None) {
        return Asked::Success(false);
    }

    out.Emplace(Move(spec));
    return Asked::Success(true);
}

Result<bool> AbilityList::PayCost(AbilityInstance& instance,
                                  Optional<AbilityEffectSpec>& cost) noexcept {
    using Paid = Result<bool>;
    if (closed_) {
        return Paid::Failure(ErrorCode::NotReady);
    }

    // 대기가 붙은 것을 들은 쪽이 수치나 물건을 썼을 수 있다.
    if (cost.HasValue()) {
        auto payable = CanPay(EffectSpecAccess::State(cost.Value()), true);
        if (!payable || !payable.Value()) {
            return payable;
        }
    }

    auto extra = CanPayExtra(instance);
    if (!extra || !extra.Value()) {
        return extra;
    }

    if (cost.HasValue()) {
        const auto applied = owner_.Effects().Apply(EffectSpecAccess::State(cost.Value()));
        if (!applied) {
            return Paid::Failure(applied.Error());
        }

        if (applied.Value().outcome == AbilityEffectOutcome::Refused) {
            return Paid::Success(false);
        }

        if (applied.Value().failedModifiers != 0) {
            // 까닭은 로그에 있다. 묶음이 막은 것은 게임이 받지 않기로 한 것이라 낸 것이다.
            return Paid::Failure(ErrorCode::DependencyFailed);
        }
    }

    // 비용을 들은 쪽이 객체를 놓게 했으면 부르지 못한다. 답한 뒤이므로 낸 것이다.
    (void)Call(instance, [](Ability& ability) noexcept { ability.PayExtraCost(); });
    return Paid::Success(true);
}

void AbilityList::TakeBackCooldown(const AbilityGrant& grant, const AbilityEffectHandle& cooldown,
                                   uint32 stacks) noexcept {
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
    const TagCountMap& counts = *owner_.Tags();
    for (const tags::TagId tag : counts.Owned().Tags()) {
        // 효과가 준 것만 끝나는 시각이 있다.
        const bool given = counts.GrantedCount(tag, TagGrant::Loose) != 0 ||
                           counts.GrantedCount(tag, TagGrant::Ability) != 0;
        if (given && IsBlocking(blocks, tag)) {
            return AbilityCooldownTime{.endless = true};
        }
    }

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
