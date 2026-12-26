#include "AbilityCommands.h"
#include "AbilityList.h"
#include "AbilityListScopes.h"
#include "AbilityPrice.h"
#include "AbilitySystemState.h"
#include "AbilityText.h"
#include "AttributeSolver.h"
#include "EffectSpecAccess.h"

#include <Abilities/Ability.generated.h>
#include <Abilities/Ability.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Core/Math/MathUtility.h>
#include <Tags/TagQuery.h>
#include <World/ObjectName.h>
#include <World/World.h>

// 능력이 시작하지 못하는 까닭을 조건마다 적는다(Docs/Design/Abilities 11.1.1절). 조건의 차례는
// AbilityList::CanActivate와 같아야 한다.
namespace rocks::detail {

namespace {

// 비용에서 모자란 몫이 이보다 작으면 유효 숫자 여섯으로는 같은 수로 보일 수 있다.
constexpr float RoundedShare = 1.0e-4f;

// candidates 가운데 counts에 있는(present가 거짓이면 없는) 태그의 이름을 적는다. 반환: 적은 것이
// 있는지다.
bool AppendMatchingTags(const TagCountMap& counts, const tags::TagIdSet& candidates, bool present,
                        StringBuilderBase& out) noexcept {
    bool found = false;
    for (const tags::TagId tag : candidates.Tags()) {
        if ((counts.Count(tag) != 0) == present) {
            out.Append(found ? ", " : "").Append(counts.Dictionary().Name(tag));
            found = true;
        }
    }

    return found;
}

} // namespace

class AbilityList::Explainer {
public:
    Explainer(AbilityList& list, const AbilityGrant& grant) noexcept
        : list_(list), owner_(list.owner_), grant_(grant), lines_(*list.allocator_) {
    }

    // 조건을 차례로 본다. 오류는 AbilityList::Explain과 같다.
    Result<void> Run() noexcept {
        if (!grant_.prepared) {
            // 정의를 읽어야 다른 조건을 안다.
            Blocked(AbilityFailure::NotReady).Append("its assets aren't ready yet\n");
            return Result<void>::Success();
        }

        // 묻는 동안 같은 객체를 다시 시작하지 않는다.
        const Using use(grant_.primary);
        const bool hasAvatar = ExplainState();
        ExplainCooldown();
        // 능력의 함수는 몸 Actor가 있다고 본다.
        if (hasAvatar) {
            if (auto explained = ExplainCosts(); !explained || lost_) {
                return explained;
            }
        }

        ExplainTags();
        ExplainInput();
        return hasAvatar ? ExplainAnswer() : Result<void>::Success();
    }

    // 막은 첫 까닭이다.
    AbilityFailure Failure() const noexcept {
        return failure_;
    }

    // 머리줄과 조건의 줄을 out 뒤에 더한다. 오류(그대로): 할당 실패.
    Result<void> Write(StringBuilderBase& out) const noexcept {
        if (auto status = lines_.Status(); !status) {
            return status;
        }

        StringBuilder<> text(*list_.allocator_);
        AppendAbilityName(list_.owner_.Component().GetWorld(), grant_, text);
        text.AppendFormat(" (ability {}) ", grant_.serial);
        if (failure_ == AbilityFailure::None) {
            text.Append("can start\n");
        } else {
            text.AppendFormat("can't start: {}\n", AbilityFailureName(failure_));
        }

        text.Append(lines_.View());
        auto status = text.Status();
        return status ? out.TryAppend(text.View()) : Move(status);
    }

private:
    StringBuilderBase& Passed() noexcept {
        return StartLine("  ok      ");
    }

    StringBuilderBase& Blocked(AbilityFailure failure) noexcept {
        failure_ = failure_ == AbilityFailure::None ? failure : failure_;
        return StartLine("  BLOCKED ");
    }

    StringBuilderBase& StartLine(StringView mark) noexcept {
        lines_.Append(mark);
        return lines_;
    }

    void EndLine() noexcept {
        lines_.Append("\n");
    }

    // 능력에 묻지 못했다. 이미 막혔으면 CanActivate는 여기까지 오지 않으므로 그 까닭을 답한다.
    Result<void> Unasked(StringView what, AbilityFailure failure, ErrorCode error) noexcept {
        if (!list_.IsKept(grant_)) {
            return CheckKept();
        }

        if (failure_ == AbilityFailure::None) {
            return Result<void>::Failure(error);
        }

        Blocked(failure).AppendFormat("{}: can't be checked ({})", what, ErrorCodeName(error));
        EndLine();
        return Result<void>::Success();
    }

    // 능력에 물은 바로 뒤, 그 답을 적기 전에 부른다. 묻는 동안 능력이 빠졌으면 더 볼 것이 없다.
    // 이미 막혔으면 CanActivate는 여기까지 묻지 않았으므로 lost_를 켜고 그 까닭을 답한다.
    Result<void> CheckKept() noexcept {
        if (list_.IsKept(grant_)) {
            return Result<void>::Success();
        }

        if (failure_ == AbilityFailure::None) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        lost_ = true;
        StartLine("  the ability was removed while it was asked, so the rest is not checked\n");
        return Result<void>::Success();
    }

    // 반환: 몸 Actor가 있는지다.
    bool ExplainState() noexcept {
        const AbilitySystemComponent& component = owner_.Component();
        const ObjectHandle avatar = component.AvatarActor();
        if (avatar.IsNull()) {
            Blocked(AbilityFailure::NoAvatar).Append("there is no avatar Actor");
        } else {
            Passed().Append("avatar: ");
            AppendObjectName(component.GetWorld(), avatar, lines_);
        }

        EndLine();
        if (list_.inhibited_) {
            Blocked(AbilityFailure::Inhibited).Append("activation of all abilities is inhibited");
        } else {
            Passed().Append("activation is allowed");
        }

        EndLine();
        if (BlocksItself(grant_)) {
            Blocked(AbilityFailure::AlreadyActive).Append("it is already running");
        } else {
            Passed().Append(grant_.IsActive() ? "running, but it can start again" : "not running");
        }

        EndLine();
        return !avatar.IsNull();
    }

    void ExplainCooldown() noexcept {
        if (IgnoresAbilityCooldown()) {
            Passed().Append("cooldown: ignored by game.abilities.ignore_cooldown\n");
            return;
        }

        const Optional<AbilityCooldownTime> time = list_.CooldownRemaining(grant_);
        if (!time.HasValue()) {
            Passed().Append("cooldown\n");
            return;
        }

        Blocked(AbilityFailure::Cooldown).Append("cooldown: ");
        if (time.Value().endless) {
            lines_.Append("no end time (");
        } else {
            lines_.AppendFormat("{:.1f} of {:.1f} s left (", time.Value().remaining,
                                time.Value().duration);
        }

        (void)AppendMatchingTags(*owner_.Tags(), grant_.Definition().cooldownBlocks, true, lines_);
        lines_.Append(")");
        EndLine();
    }

    Result<void> ExplainCosts() noexcept {
        if (IgnoresAbilityCost()) {
            Passed().Append("cost: ignored by game.abilities.ignore_cost\n");
            return Result<void>::Success();
        }

        if (auto explained = ExplainCostEffect(); !explained || lost_) {
            return explained;
        }

        const auto extra = list_.CanPayExtra(*grant_.primary);
        if (!extra) {
            return Unasked("extra cost", AbilityFailure::Cost, extra.Error());
        }

        if (auto kept = CheckKept(); !kept || lost_) {
            return kept;
        }

        if (extra.Value()) {
            Passed().Append("extra cost");
        } else {
            Blocked(AbilityFailure::Cost).Append("extra cost: CanPayExtraCost refused");
        }

        EndLine();
        return Result<void>::Success();
    }

    Result<void> ExplainCostEffect() noexcept {
        const Optional<uint32>& cost = grant_.Definition().cost;
        if (!cost.HasValue()) {
            Passed().Append("cost: free\n");
            return Result<void>::Success();
        }

        auto spec = list_.MakePrice(grant_, *grant_.primary, cost.Value(), &Ability::PrepareCost);
        if (!spec) {
            return Unasked("cost", AbilityFailure::Cost, spec.Error());
        }

        EffectSpecState& state = EffectSpecAccess::State(spec.Value());
        const auto payable = list_.CanPay(state, false);
        if (!payable) {
            return Unasked("cost", AbilityFailure::Cost, payable.Error());
        }

        if (auto kept = CheckKept(); !kept || lost_) {
            return kept;
        }

        if (state.Modifiers().Size() != state.Effect().modifiers.Size()) {
            // 크기를 셈하지 못했다.
            Blocked(AbilityFailure::Cost).AppendFormat("cost: {} ", state.Effect().name);
            const usize described = lines_.ByteCount();
            state.DescribeModifierProblem(owner_, lines_);
            if (lines_.ByteCount() == described) {
                // 게임의 계산이 이번에는 값을 냈다.
                lines_.Append("could not be calculated");
            }

            EndLine();
            AttributeSolver::FlushWaiting();
            return CheckKept();
        }

        bool isExplained = false;
        (void)ForEachPrice(owner_.Attributes(), state, [&](const AbilityPrice& price) noexcept {
            // 막혔으면 막은 것만 적는다.
            if (payable.Value() || !price.IsCovered()) {
                ExplainPrice(state, price);
                isExplained = true;
            }

            return true;
        });
        if (!isExplained && payable.Value()) {
            // 태그 조건이 맞는 변경이 없다.
            Passed().Append("cost: free now\n");
        } else if (!isExplained) {
            Blocked(AbilityFailure::Cost)
                .AppendFormat("cost: {} can't be paid\n", state.Effect().name);
        }

        return Result<void>::Success();
    }

    void ExplainPrice(const EffectSpecState& cost, const AbilityPrice& price) noexcept {
        if (price.attribute == nullptr) {
            // 묶음이 없어 이름을 모른다.
            Blocked(AbilityFailure::Cost)
                .AppendFormat("cost: {} changes an attribute the owner doesn't have (field {})\n",
                              cost.Effect().name, price.modifier->attribute.field);
            return;
        }

        if (price.IsCovered()) {
            Passed();
        } else {
            Blocked(AbilityFailure::Cost);
        }

        if (price.total > 0.0f) {
            lines_.AppendFormat("cost: adds {:.6g} to ", price.total);
        } else {
            lines_.AppendFormat("cost: needs {:.6g} of ", 0.0f - price.total);
        }

        const AttributeNode& node = *price.attribute;
        AppendAttributeName(node, lines_);
        lines_.AppendFormat(", has {:.6g}", node.value.currentValue);
        const float missing = 0.0f - (node.value.currentValue + price.total);
        if (missing > 0.0f && missing < math::Abs(price.total) * RoundedShare) {
            // 위의 두 수가 같게 적혔을 수 있다.
            lines_.AppendFormat(" ({:.6g} too little)", missing);
        }

        EndLine();
    }

    void ExplainTags() noexcept {
        const tags::TagDictionary& dictionary = owner_.Tags()->Dictionary();
        if (list_.IsBlocked(grant_.tags)) {
            Blocked(AbilityFailure::TagsBlocked).Append("ability tags: blocked by ");
            bool found = false;
            for (const tags::TagId block : list_.BlockedTags()->Owned().Tags()) {
                if (grant_.tags.Has(block)) {
                    lines_.Append(found ? ", " : "").Append(dictionary.Name(block));
                    found = true;
                }
            }
        } else {
            Passed().Append("ability tags");
        }

        EndLine();
        const TagCountMap& owned = *owner_.Tags();
        const tags::ResolvedTagRequirements& needs = grant_.Definition().activation;
        const bool isIgnored = owned.Owned().HasAny(needs.Ignored());
        if (isIgnored) {
            Blocked(AbilityFailure::TagsBlocked).Append("owner tags: has ");
            (void)AppendMatchingTags(owned, needs.Ignored(), true, lines_);
            EndLine();
        }

        const bool hasRequired = owned.Owned().HasAll(needs.Required());
        if (!hasRequired) {
            Blocked(AbilityFailure::TagsMissing).Append("owner tags: needs ");
            (void)AppendMatchingTags(owned, needs.Required(), false, lines_);
            EndLine();
        }

        const bool fitsQuery =
            needs.Query().IsEmpty() || tags::MatchesQuery(needs.Query(), owned.Owned());
        if (!fitsQuery) {
            Blocked(AbilityFailure::TagsMissing)
                .Append("owner tags: the tag query doesn't match\n");
        }

        if (!isIgnored && hasRequired && fitsQuery) {
            Passed().Append("owner tags\n");
        }
    }

    void ExplainInput() noexcept {
        if (list_.IsInputBlocked(grant_.inputTag)) {
            Blocked(AbilityFailure::InputBlocked)
                .AppendFormat("input: {} is blocked\n",
                              owner_.Tags()->Dictionary().Name(grant_.inputTag));
        } else {
            Passed().Append("input\n");
        }
    }

    // 능력의 CanActivate에 묻는다.
    Result<void> ExplainAnswer() noexcept {
        AbilityActivationReasons reasons(*list_.allocator_);
        const auto asked = list_.Ask(grant_, nullptr, reasons);
        if (!asked) {
            return Unasked("CanActivate", AbilityFailure::Rejected, asked.Error());
        }

        if (auto kept = CheckKept(); !kept || lost_) {
            return kept;
        }

        if (asked.Value() == AbilityFailure::None) {
            Passed().Append("CanActivate");
        } else {
            Blocked(asked.Value()).Append("CanActivate refused: ");
            AppendTagNames(owner_.Tags()->Dictionary(), reasons.Tags(), lines_);
        }

        EndLine();
        return Result<void>::Success();
    }

    AbilityList& list_;
    AbilitySystemState& owner_;
    const AbilityGrant& grant_;
    StringBuilder<> lines_;
    AbilityFailure failure_ = AbilityFailure::None;
    // 막힌 뒤에 묻다가 능력이 빠졌다. 지금까지 본 것만 적는다.
    bool lost_ = false;
};

Result<AbilityFailure> AbilityList::Explain(uint64 serial, StringBuilderBase& out) noexcept {
    using Explained = Result<AbilityFailure>;
    if (auto usable = CheckUse(); !usable) {
        return Explained::Failure(usable.Error());
    }

    const SharedPtr<AbilityGrant> grant = FindShared(serial, false);
    if (!grant || grant->IsLeaving()) {
        return Explained::Failure(ErrorCode::NotFound);
    }

    const Lock lock(*this);
    Explainer explainer(*this, *grant);
    auto written = explainer.Run();
    if (written) {
        written = explainer.Write(out);
    }

    return written ? Explained::Success(explainer.Failure()) : Explained::Failure(written.Error());
}

} // namespace rocks::detail
