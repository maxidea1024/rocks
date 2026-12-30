#include "AbilityList.h"
#include "AbilityListScopes.h"
#include "AbilitySystemState.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityEventData.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/TagCountChange.h>
#include <Core/Diagnostics/Log.h>
#include <Gameplay/FindTagOwner.h>
#include <Object/Interface.h>
#include <Object/ObjectAccessContext.h>
#include <Tags/ITagOwner.generated.h>
#include <Tags/ITagOwner.h>
#include <Tags/TagDictionary.h>
#include <World/World.h>

// 능력이 이벤트와 태그로 스스로 시작하는 일이다(Docs/Design/Abilities 6.6절).
//
// 목록을 잠근 동안에는 능력이 늘지 않고, 컴포넌트가 World를 떠날 때만 빠진다. 그래서 고른 것을 따로
// 모으지 않고 목록을 그대로 돈다.
//
// 태그를 가졌는지는 마지막으로 알린 수(TagCountMap::ReportedCount)로 본다. 지금 수로 보면, 알림을
// 기다리는 태그로 시작한 능력이 알림 없이 사라진 태그 때문에 취소되지 않을 수 있다.
namespace rocks::detail {

namespace {

using Trigger = AbilityDefinitionTemplate::Trigger;

// call이 참인 첫 항목이다. 없으면 null이다.
template <class Call>
const Trigger* FindTrigger(const AbilityGrant& grant, const Call& call) noexcept {
    for (const Trigger& trigger : grant.Definition().triggers) {
        if (call(trigger)) {
            return &trigger;
        }
    }

    return nullptr;
}

} // namespace

// --- 이벤트 ---

Result<void> AbilityList::CheckEvent(const AbilityEventData& event) const noexcept {
    if (auto usable = CheckUse(); !usable) {
        return usable;
    }

    const tags::TagDictionary& dictionary = blocks_.Value().Dictionary();
    const auto isOurs = [&](const Optional<tags::TagIdSet>& tags) noexcept {
        return !tags.HasValue() || &tags.Value().Dictionary() == &dictionary;
    };
    return dictionary.Contains(event.tag) && isOurs(event.instigatorTags) &&
                   isOurs(event.targetTags)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<AbilityActivation> AbilityList::Activate(uint64 serial,
                                                const AbilityEventData& event) noexcept {
    auto usable = CheckEvent(event);
    return usable ? Activate(serial, StartRequest{AbilityStartCause::Code, &event})
                  : Result<AbilityActivation>::Failure(usable.Error());
}

Result<uint32> AbilityList::SendEvent(const AbilityEventData& event) noexcept {
    if (auto usable = CheckEvent(event); !usable) {
        return Result<uint32>::Failure(usable.Error());
    }

    const tags::TagDictionary& dictionary = blocks_.Value().Dictionary();
    const Lock lock(*this);
    AbilityWatchList<EventWatchKey, AbilityEventData>& watches = owner_.EventWatches();
    // 이 이벤트로 시작한 능력이 같은 이벤트를 기다리기 시작해도 이번 것은 듣지 않는다(7.2절).
    const uint64 limit = watches.Mark();
    uint32 started = 0;
    for (usize index = 0; index < grants_.Size(); ++index) {
        const SharedPtr<AbilityGrant> grant = grants_[index];
        const bool hears = grant->prepared && !grant->IsLeaving() &&
                           FindTrigger(*grant, [&](const Trigger& trigger) noexcept {
                               return trigger.kind == AbilityTriggerKind::Event &&
                                      dictionary.Matches(event.tag, trigger.tag);
                           }) != nullptr;
        if (hears && StartAndReport(grant, {AbilityStartCause::Event, &event})) {
            ++started;
        }
    }

    const Nesting nesting(*world_);
    if (nesting.IsTooDeep()) {
        const AbilitySystemComponent& component = owner_.Component();
        Log::Error(LogAbilities,
                   "The event {Tag} of actor {Owner} is not told to its watchers: events send each "
                   "other too deep",
                   dictionary.Name(event.tag),
                   component.GetWorld().GetEntityId(component.GetOwner()));
        return Result<uint32>::Success(started);
    }

    watches.Notify(
        [&](const EventWatchKey& key) noexcept {
            return key.exact ? key.tag == event.tag : dictionary.Matches(event.tag, key.tag);
        },
        event, limit);
    return Result<uint32>::Success(started);
}

AbilityFailure AbilityList::CheckEventTags(const AbilityDefinitionTemplate& data,
                                           const AbilityEventData& event) const noexcept {
    const auto check = [&](const tags::ResolvedTagRequirements& requirements,
                           const Optional<tags::TagIdSet>& given, ObjectHandle actor) noexcept {
        if (requirements.IsEmpty()) {
            return AbilityFailure::None;
        }

        return given.HasValue() ? CheckRequirements(requirements, given.Value())
                                : CheckActorTags(requirements, actor);
    };
    const AbilityFailure failure = check(data.source, event.instigatorTags, event.instigator);
    if (failure != AbilityFailure::None) {
        return failure;
    }

    // 당한 쪽을 적지 않았으면 이벤트를 받은 쪽이다. 사전이 있는 World라 태그의 수도 있다.
    return event.target.IsNull() && !event.targetTags.HasValue()
               ? CheckRequirements(data.target, owner_.Tags()->Owned())
               : check(data.target, event.targetTags, event.target);
}

AbilityFailure AbilityList::CheckActorTags(const tags::ResolvedTagRequirements& requirements,
                                           ObjectHandle actor) const noexcept {
    const tags::TagDictionary& dictionary = blocks_.Value().Dictionary();
    World& world = owner_.Component().GetWorld();
    const ObjectAccessScope scope(world.Access());
    if (auto borrow = world.Resolve<Object>(FindTagOwner(world, actor))) {
        const auto holder = ObjectCast<tags::ITagOwner>(borrow.Value());
        const tags::TagIdSet* const owned =
            holder && holder.Value() != nullptr ? holder.Value()->OwnedTags() : nullptr;
        if (owned != nullptr && &owned->Dictionary() == &dictionary) {
            return CheckRequirements(requirements, *owned);
        }
    }

    // 태그를 가질 수 없는 것이거나 사라진 Actor다.
    return CheckRequirements(requirements, tags::TagIdSet(dictionary, *allocator_));
}

// --- 태그 ---

void AbilityList::OnTagChanged(const TagCountChange& change) noexcept {
    // 시작하기 전에 생긴 태그는 처음부터 있던 태그와 같다.
    if (!begun_ || !change.ChangesPresence() || !CheckUse()) {
        return;
    }

    const bool added = change.now != 0;
    const Lock lock(*this);
    for (usize index = 0; index < grants_.Size(); ++index) {
        const SharedPtr<AbilityGrant> grant = grants_[index];
        if (!grant->prepared) {
            continue;
        }

        const Trigger* const found = FindTrigger(*grant, [&](const Trigger& trigger) noexcept {
            return trigger.tag == change.tag && trigger.kind != AbilityTriggerKind::Event;
        });
        if (found == nullptr) {
            continue;
        }

        const bool whilePresent = found->kind == AbilityTriggerKind::TagPresent;
        if (added) {
            // 태그를 가진 동안 도는 능력이 이미 돌고 있으면 할 일이 없다.
            if (!grant->IsLeaving() && !(whilePresent && grant->IsActive())) {
                StartByTag(grant, *found);
            }
        } else if (whilePresent && !PresentTag(*grant).IsValid()) {
            CancelGrant(*grant);
        }
    }
}

void AbilityList::OnTagDropped(const TagCountChange& change) noexcept {
    // 시작하기 전의 것은 컴포넌트가 시작할 때 본다.
    if (!begun_ || !change.ChangesPresence()) {
        return;
    }

    for (const SharedPtr<AbilityGrant>& grant : grants_) {
        const bool hears =
            grant->prepared && FindTrigger(*grant, [&](const Trigger& trigger) noexcept {
                                   return trigger.kind == AbilityTriggerKind::TagPresent &&
                                          trigger.tag == change.tag;
                               }) != nullptr;
        grant->missedTags = grant->missedTags || hears;
        grant->missedGain = grant->missedGain || (hears && change.now != 0);
    }
}

bool AbilityList::ReviewDroppedTags() noexcept {
    if (!CheckUse()) {
        return false;
    }

    bool reviewed = false;
    const Lock lock(*this);
    for (usize index = 0; index < grants_.Size(); ++index) {
        const SharedPtr<AbilityGrant> grant = grants_[index];
        if (!grant->missedTags) {
            continue;
        }

        const bool gained = grant->missedGain;
        grant->missedTags = false;
        grant->missedGain = false;
        reviewed = true;
        if (!PresentTag(*grant).IsValid()) {
            CancelGrant(*grant);
        } else if (gained) {
            StartSelf(grant);
        }
    }

    return reviewed;
}

bool AbilityList::ForgetDroppedTags() noexcept {
    bool found = false;
    for (const SharedPtr<AbilityGrant>& grant : grants_) {
        found = found || grant->missedTags;
        grant->missedTags = false;
        grant->missedGain = false;
    }

    return found;
}

void AbilityList::StartSelf(const SharedPtr<AbilityGrant>& grant) noexcept {
    // 떠나는 동안에는 시작하지 않는다. 스스로 시작시킨 것이 기다리면 그것으로 된다.
    const bool canStart = begun_ && CheckUse() && !grant->IsLeaving() && !grant->startWaiting &&
                          !grant->restarting && !grant->IsActive();
    if (!canStart) {
        return;
    }

    if (grant->Definition().passive) {
        (void)StartAndReport(grant, {AbilityStartCause::Passive});
        return;
    }

    if (const tags::TagId tag = PresentTag(*grant); tag.IsValid()) {
        StartByTag(grant, {AbilityTriggerKind::TagPresent, tag});
    }
}

void AbilityList::StartByTag(const SharedPtr<AbilityGrant>& grant,
                             const Trigger& trigger) noexcept {
    const ObjectHandle owner = owner_.Component().OwnerActor();
    AbilityEventData event;
    event.tag = trigger.tag;
    event.magnitude = static_cast<float>(owner_.Tags()->ReportedCount(trigger.tag));
    event.instigator = owner;
    event.target = owner;
    const bool whilePresent = trigger.kind == AbilityTriggerKind::TagPresent;
    (void)StartAndReport(
        grant,
        {whilePresent ? AbilityStartCause::TagPresent : AbilityStartCause::TagAdded, &event});
}

tags::TagId AbilityList::PresentTag(const AbilityGrant& grant) const noexcept {
    const Trigger* const found = FindTrigger(grant, [this](const Trigger& trigger) noexcept {
        return trigger.kind == AbilityTriggerKind::TagPresent &&
               owner_.Tags()->ReportedCount(trigger.tag) != 0;
    });
    return found != nullptr ? found->tag : tags::TagId{};
}

void AbilityList::CancelGrant(AbilityGrant& grant) noexcept {
    const auto cancel = [this](const SharedPtr<AbilityInstance>& instance) noexcept {
        if (instance->IsActive() && instance->cancelable) {
            EndNow(instance, true);
        }
    };
    cancel(SharedPtr<AbilityInstance>(grant.primary));
    // 끝난 것은 목록에서 빠지므로 뒤에서부터 본다.
    for (usize left = grant.executions.Size(); left != 0; --left) {
        if (left <= grant.executions.Size()) {
            cancel(SharedPtr<AbilityInstance>(grant.executions[left - 1]));
        }
    }
}

} // namespace rocks::detail
