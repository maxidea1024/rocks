// ActiveEffectList의 부분이다: 다른 효과를 고르고, 막고, 지우고, 이어서 거는 일
// (Docs/Design/Abilities 5.4·5.8절).

#include "AbilitySystemAccess.h"
#include "AbilitySystemState.h"
#include "AbilityWorldState.h"
#include "ActiveEffectList.h"
#include "EffectQueryMatch.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::detail {

namespace {

// queries 가운데 하나라도 맞는지다.
Result<bool> MatchesAny(const Array<AbilityEffectQuery>& queries, const EffectSpecState& spec,
                        const AbilityEffectHandle& effect, Allocator& allocator) noexcept {
    for (const AbilityEffectQuery& query : queries) {
        auto matched = MatchesQuery(query, spec, effect, allocator);
        if (!matched || matched.Value()) {
            return matched;
        }
    }

    return Result<bool>::Success(false);
}

Result<uint32> RefuseDeepRemoval() noexcept {
    Log::Error(LogAbilities,
               "Ability Effects are not removed: watchers remove effects from each other more than "
               "{Limit} levels deep",
               AbilityWorldState::MaxDepth);
    return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
}

} // namespace

// --- 고르기 ---

Result<void> ActiveEffectList::Select(const AbilityEffectQuery& query,
                                      Array<uint64>& out) const noexcept {
    // 붙은 효과가 없어도 틀린 질의는 틀렸다고 답한다.
    const TagCountMap* const tags = owner_.Tags();
    if (ReadsOtherDictionary(query, tags != nullptr ? &tags->Dictionary() : nullptr)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return ForEach([&](const ActiveEffect& effect) noexcept {
        const auto matched = MatchesQuery(query, effect.Spec(), HandleOf(effect), *allocator_);
        if (!matched) {
            return Result<void>::Failure(matched.Error());
        }

        return matched.Value() ? out.TryPushBack(effect.serial) : Result<void>::Success();
    });
}

uint32 ActiveEffectList::RemoveSelected(const Array<uint64>& serials, uint32 stacks) noexcept {
    uint32 removed = 0;
    for (const uint64 serial : serials) {
        // 앞의 것을 빼는 동안 게임 코드가 지웠을 수 있다.
        if (ActiveEffect* const effect = FindMutable(serial)) {
            RemoveStacks(*effect, stacks);
            ++removed;
        }
    }

    return removed;
}

Result<uint32> ActiveEffectList::RemoveMatching(const AbilityEffectQuery& query,
                                                uint32 stacks) noexcept {
    using Removed = Result<uint32>;
    if (AttributeSolver::IsSolving()) {
        return Removed::Failure(ErrorCode::Busy);
    }

    if (stacks == 0) {
        return Removed::Failure(ErrorCode::InvalidArgument);
    }

    const Nesting nesting(*this);
    if (nesting.IsTooDeep()) {
        return RefuseDeepRemoval();
    }

    Array<uint64> serials(*allocator_);
    if (auto selected = Select(query, serials); !selected) {
        return Removed::Failure(selected.Error());
    }

    return Removed::Success(RemoveSelected(serials, stacks));
}

Result<uint32> ActiveEffectList::RemoveWithTags(const tags::TagIdSet& tags) noexcept {
    using Removed = Result<uint32>;
    if (AttributeSolver::IsSolving()) {
        return Removed::Failure(ErrorCode::Busy);
    }

    const Nesting nesting(*this);
    if (nesting.IsTooDeep()) {
        return RefuseDeepRemoval();
    }

    Array<uint64> serials(*allocator_);
    auto selected = ForEach([&](const ActiveEffect& effect) noexcept {
        return HasAnyOwningTag(effect.Spec(), tags) ? serials.TryPushBack(effect.serial)
                                                    : Result<void>::Success();
    });
    if (!selected) {
        return Removed::Failure(selected.Error());
    }

    return Removed::Success(RemoveSelected(serials, AllStacks));
}

// --- 규칙 ---

Result<const ActiveEffect*>
ActiveEffectList::FindImmunity(const EffectSpecState& spec) const noexcept {
    using Found = Result<const ActiveEffect*>;
    for (const UniquePtr<ActiveEffect>& effect : effects_) {
        const Array<AbilityEffectQuery>& immunity = effect->Spec().Effect().immunity;
        if (immunity.IsEmpty() || effect->removed || effect->IsInhibited()) {
            continue;
        }

        const auto matched = MatchesAny(immunity, spec, {}, *allocator_);
        if (!matched) {
            return Found::Failure(matched.Error());
        }

        if (matched.Value()) {
            return Found::Success(effect.Get());
        }
    }

    return Found::Success(nullptr);
}

void ActiveEffectList::RemoveOthers(const EffectSpecState& spec) noexcept {
    const AbilityEffectTemplate& data = spec.Effect();
    if (data.removeOther.IsEmpty()) {
        return;
    }

    Array<uint64> serials(*allocator_);
    auto selected = ForEach([&](const ActiveEffect& effect) noexcept {
        if (effect.Spec().Effect().asset == data.asset) {
            return Result<void>::Success();
        }

        const auto matched =
            MatchesAny(data.removeOther, effect.Spec(), HandleOf(effect), *allocator_);
        if (!matched) {
            return Result<void>::Failure(matched.Error());
        }

        return matched.Value() ? serials.TryPushBack(effect.serial) : Result<void>::Success();
    });
    if (!selected) {
        Log::Error(LogAbilities, "Ability Effect ({Asset}) could not remove other effects: {Error}",
                   data.name, ErrorCodeName(selected.Error()));
        return;
    }

    (void)RemoveSelected(serials, AllStacks);
}

// --- 이어지는 효과 ---

AbilityEffectHandle ActiveEffectList::ApplyLinked(const EffectSpecState& spec, uint32 index,
                                                  EffectSpecState::LinkedData data) noexcept {
    if (closing_) {
        return {};
    }

    const SharedPtr<AbilitySystemState> source =
        AbilitySystemAccess::StateOf(owner_.Component().GetWorld(), spec.context.sourceComponent);
    const auto linked =
        EffectSpecState::TryMakeLinked(spec, index, source.Get(), data, *allocator_);
    const auto applied =
        linked ? ApplyOwned(linked.Value()) : Result<AbilityEffectApplied>::Failure(linked.Error());
    if (applied) {
        return applied.Value().effect;
    }

    // 게임 코드가 컴포넌트를 World에서 뺀 것은 잘못이 아니다.
    if (!closing_) {
        Log::Error(LogAbilities,
                   "Ability Effect ({Owner}) could not apply its linked effect ({Asset}): {Error}",
                   spec.Effect().name, spec.Effects()->Effect(index).name,
                   ErrorCodeName(applied.Error()));
    }

    return {};
}

void ActiveEffectList::ApplyLinks(const EffectSpecState& spec, ActiveEffect* effect) noexcept {
    using LinkedData = EffectSpecState::LinkedData;
    const AbilityEffectTemplate& data = spec.Effect();
    const LinkedData copied = data.copyCallerData ? LinkedData::Copied : LinkedData::Fresh;
    for (uint32 index = 0; index < static_cast<uint32>(data.onApplied.Size()); ++index) {
        if (closing_ || (effect != nullptr && effect->removed)) {
            return;
        }

        const EffectLinkTemplate& link = data.onApplied[index];
        if (!spec.SourceActorTags().HasAll(link.requiredSourceTags)) {
            continue;
        }

        if (!link.endWithOwner || effect == nullptr) {
            (void)ApplyLinked(spec, link.effect, copied);
            continue;
        }

        if (auto opened = OpenLink(*effect, index, link.stacksToRemove); !opened) {
            Log::Error(LogAbilities,
                       "Ability Effect ({Owner}) could not apply its linked effect ({Asset}): "
                       "{Error}",
                       data.name, spec.Effects()->Effect(link.effect).name,
                       ErrorCodeName(opened.Error()));
            continue;
        }

        CloseLink(*effect, index, ApplyLinked(spec, link.effect, copied).serial);
    }
}

Result<void> ActiveEffectList::OpenLink(ActiveEffect& owner, uint32 link,
                                        uint32 stacksToRemove) noexcept {
    // 먼저 떨어진 것은 잊는다. 그러지 않으면 오래 쌓는 효과의 목록이 끝없이 길어진다.
    usize kept = 0;
    for (usize index = 0; index < owner.linked.Size(); ++index) {
        const ActiveEffect::LinkedEffect entry = owner.linked[index];
        if (entry.serial == 0 || Find(entry.serial) != nullptr) {
            owner.linked[kept] = entry;
            ++kept;
        }
    }

    while (owner.linked.Size() > kept) {
        (void)owner.linked.TryPopBack();
    }

    return owner.linked.TryPushBack({0, link, stacksToRemove});
}

void ActiveEffectList::CloseLink(ActiveEffect& owner, uint32 link, uint64 serial) noexcept {
    // 거는 동안 owner에 또 쌓여 만든 자리는 이미 닫혔다. 그래서 마지막으로 열린 것이 이 자리다.
    usize opened = owner.linked.Size();
    bool known = serial == 0;
    for (usize index = 0; index < owner.linked.Size(); ++index) {
        const ActiveEffect::LinkedEffect& entry = owner.linked[index];
        if (entry.link == link) {
            opened = entry.serial == 0 ? index : opened;
            known = known || entry.serial == serial;
        }
    }

    if (!known && !owner.removed) {
        owner.linked[opened].serial = serial;
        return;
    }

    const uint32 stacksToRemove = owner.linked[opened].stacksToRemove;
    (void)owner.linked.TryRemoveAt(opened, 1);
    // owner가 떨어졌다. 이미 적힌 것은 그때 뺐다.
    ActiveEffect* const child = known ? nullptr : FindMutable(serial);
    if (child != nullptr) {
        RemoveStacks(*child, stacksToRemove);
    }
}

void ActiveEffectList::ApplyCompletion(const ActiveEffect& effect,
                                       AbilityEffectRemoval reason) noexcept {
    // 거는 동안에도 사본과 적용 값이 남아 있게 쥔다.
    const SharedPtr<EffectSpecState> spec = effect.attachment->Spec();
    const AbilityEffectTemplate& data = spec->Effect();
    const Array<uint32>* const lists[] = {
        reason == AbilityEffectRemoval::Expired ? &data.onExpired : &data.onRemovedEarly,
        &data.onCompleteAlways};
    for (const Array<uint32>* const list : lists) {
        for (const uint32 index : *list) {
            (void)ApplyLinked(*spec, index, EffectSpecState::LinkedData::Copied);
        }
    }
}

void ActiveEffectList::RemoveLinked(const ActiveEffect& effect) noexcept {
    for (const ActiveEffect::LinkedEffect& entry : effect.linked) {
        // 먼저 떨어졌으면 할 일이 없다.
        if (ActiveEffect* const child = FindMutable(entry.serial)) {
            RemoveStacks(*child, entry.stacksToRemove);
        }
    }
}

} // namespace rocks::detail
