#include "AbilitySystemState.h"

#include "AbilityTrace.h"
#include "Script/AbilityScriptNotices.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Core/Diagnostics/Log.h>
#include <World/World.h>

namespace rocks::detail {

AbilitySystemState::AbilitySystemState(AbilitySystemComponent& component,
                                       const tags::TagDictionary* dictionary,
                                       const SharedPtr<AbilityWorldState>& world,
                                       Allocator& allocator) noexcept
    : component_(component), attributes_(*this, component, allocator), attributeWatches_(allocator),
      tagWatches_(allocator), effectWatches_(allocator), abilityWatches_(allocator),
      eventWatches_(allocator), confirmWatches_(allocator), scriptWatches_(*this, allocator),
      cues_(*this, world, allocator), effects_(*this, world, allocator), startingAssets_(allocator),
      tagEffects_(*this, allocator), abilities_(*this, world, dictionary, allocator),
      input_(*this, allocator), kits_(*this, allocator), world_(world) {
    if (dictionary != nullptr) {
        tags_.Emplace(*dictionary, allocator);
    }
}

RandomStream& AbilitySystemState::Random() noexcept {
    if (!random_.HasValue()) {
        random_.Emplace(component_.GetWorld().RandomSeedOf(component_.Handle()));
    }

    return random_.Value();
}

void AbilitySystemState::NotifyEffect(const AbilityEffectEvent& event) noexcept {
    TraceEffect(*this, event);
    // 원본이 받는 알림의 효과는 다른 컴포넌트의 것이다. 번호가 우연히 같을 수 있다. Blocked의 값은
    // 막힌 적용의 것이라 막은 효과를 보는 쪽에 보내지 않는다.
    const bool isOwn =
        event.target == component_.Handle() && event.kind != AbilityEffectEventKind::Blocked;
    const uint64 serial = isOwn ? event.effect.serial : AnyEffect;
    // 감시자가 이 효과를 지우면 그 알림이 이 안에서 온다. Sparks는 보낸 순서로 받으므로 먼저
    // 보낸다.
    if (!closed_) {
        AbilityScriptNotices::Send(component_, event);
    }

    effectWatches_.Notify(
        [serial](uint64 key) noexcept { return key == AnyEffect || key == serial; }, event);
}

void AbilitySystemState::NotifyAbility(const AbilityEvent& event) noexcept {
    // 위와 같은 까닭으로 먼저 보낸다.
    if (!closed_) {
        AbilityScriptNotices::Send(component_, event);
    }

    abilityWatches_.Notify([](uint64) noexcept { return true; }, event);
}

void AbilitySystemState::ReleaseEffectWatches(uint64 serial) noexcept {
    effectWatches_.Release([serial](uint64 key) noexcept { return key == serial; });
}

Result<void> AbilitySystemState::ListForInput() noexcept {
    if (listedForInput_) {
        return Result<void>::Success();
    }

    if (!world_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto listed = world_->inputUsers.TryPushBack(WeakPtr<AbilitySystemState>(SharedFromThis()));
    listedForInput_ = listed.IsOk();
    return listed;
}

void AbilitySystemState::TickInput(bool paused) noexcept {
    input_.ReleaseSilent();
    if (!paused) {
        abilities_.RetryHeldInputs();
    }
}

void AbilitySystemState::FollowTemplates() noexcept {
    // 앞의 것이 부른 게임 코드가 컴포넌트를 World에서 뺐으면 뒤의 것은 아무 일도 하지 않는다.
    tagEffects_.FollowTemplates();
    abilities_.FollowTemplates();
    input_.FollowTemplates();
}

bool AbilitySystemState::KeepsInputTick() noexcept {
    listedForInput_ = abilities_.HasPressedInput() || input_.IsFollowing();
    return listedForInput_;
}

bool AbilitySystemState::RefreshConditions() noexcept {
    const bool given = effects_.GiveWaiting();
    if (!tags_.HasValue() || tags_.Value().Revision() == conditionRevision_) {
        return given;
    }

    conditionRevision_ = tags_.Value().Revision();
    effects_.RefreshConditions(tags_.Value().Owned());
    return true;
}

void AbilitySystemState::SettleConditions() noexcept {
    if (!RefreshConditions()) {
        return;
    }

    if (auto settled = attributes_.Settle(); !settled) {
        Log::Error(LogAbilities, "Attributes could not be recalculated for a notification: {Error}",
                   ErrorCodeName(settled.Error()));
    }
}

Result<void> AbilitySystemState::Settle() noexcept {
    // 다 바꾼 뒤에 한 번에 센다.
    if (IsReplacing()) {
        return Result<void>::Success();
    }

    (void)RefreshConditions();
    return attributes_.Settle();
}

Result<void> AbilitySystemState::EvaluateRestored() noexcept {
    (void)RefreshConditions();
    return attributes_.EvaluateRestored();
}

template <class Review>
bool AbilitySystemState::NotifyTag(const Review& review) noexcept {
    if (!tags_.HasValue()) {
        return false;
    }

    const Optional<TagCountChange> change = tags_.Value().PopChange();
    if (!change.HasValue()) {
        return false;
    }

    const TagCountChange& changed = change.Value();
    const uint64 before = tags_.Value().CountRevision();
    abilities_.OnTagChanged(changed);
    if (tags_.Value().CountRevision() != before) {
        review();
    }

    tagWatches_.Notify(
        [&](const TagWatchKey& key) noexcept {
            return (!key.tag.IsValid() || key.tag == changed.tag) &&
                   (key.kind == TagWatchKind::Count || changed.ChangesPresence());
        },
        changed);
    return true;
}

bool AbilitySystemState::NotifyAttribute() noexcept {
    AttributeChange change;
    AttributeNode* const node = attributes_.PopChanged(change);
    if (node == nullptr) {
        return false;
    }

    attributes_.NotifyCurrentChanged(*node, change.old, change.now);
    // 같으면 복구하는 동안만 달랐다. 감시자가 아는 값은 그대로다.
    if (change.old != change.now) {
        attributeWatches_.Notify(
            [&](const AttributeKey& key) noexcept { return key == change.attribute; }, change);
    }

    return true;
}

bool AbilitySystemState::DropNotifications() noexcept {
    bool dropped = false;
    if (tags_.HasValue()) {
        while (const Optional<TagCountChange> change = tags_.Value().PopChange()) {
            dropped = true;
            abilities_.OnTagDropped(change.Value());
        }
    }

    AttributeChange change;
    while (AttributeNode* const node = attributes_.PopChanged(change)) {
        node->restored.Reset();
        dropped = true;
    }

    return dropped;
}

void AbilitySystemState::Flush() noexcept {
    if (closed_ || IsReplacing()) {
        return;
    }

    if (AttributeSolver::IsSolving()) {
        AttributeSolver::FlushLater(*this);
        return;
    }

    if (attributes_.IsInHook()) {
        return;
    }

    // 감시자가 컴포넌트를 World에서 빼도 이 함수는 끝까지 돈다.
    const SharedPtr<AbilitySystemState> hold = SharedFromThis();
    if (flushing_ || IsAttachingRestored()) {
        // 감시자 안에서 태그를 바꾼 코드도 바로 새 값을 읽는다.
        SettleConditions();
        return;
    }

    const auto owner = component_.GetWorld().GetEntityId(component_.GetOwner());
    // 다시 셈하면 이 함수를 또 부른다. 그 부르기는 위에서 돌아간다.
    flushing_ = true;
    SettleConditions();
    if (closed_) {
        flushing_ = false;
        return;
    }

    uint32 sent = 0;
    uint32 reviews = MaxReviews;
    tagEffects_.BeginFlush();
    // 감시자가 받을 때는 효과가 새 태그에 맞게 정리되어 있다(5.3절).
    const auto review = [&]() noexcept {
        do {
            effects_.ReviewConditions(reviews);
        } while (tagEffects_.Review(reviews));

        SettleConditions();
    };
    review();
    while (sent < MaxNotifications && (NotifyTag(review) || NotifyAttribute())) {
        ++sent;
        // 감시자가 바꾼 것은 효과끼리의 고리가 아니다. 감시자의 고리는 MaxNotifications가 끊는다.
        if (reviews != 0) {
            reviews = MaxReviews;
        }

        review();
    }

    if (reviews == 0) {
        Log::Error(LogAbilities,
                   "The effects of actor {Owner} removed and applied each other more than {Limit} "
                   "times in a row; tag conditions and tag effects wait for the next change",
                   owner, MaxReviews);
    }

    if (sent == MaxNotifications && DropNotifications()) {
        Log::Error(LogAbilities,
                   "The watchers of actor {Owner} changed attributes or tags more "
                   "than {Limit} times in a row; the remaining notifications are dropped",
                   owner, MaxNotifications);
        // 태그를 가진 동안 도는 능력은 알림을 버려도 태그와 어긋나지 않는다.
        uint32 round = 0;
        for (; round < MaxDropReviews && abilities_.ReviewDroppedTags(); ++round) {
            review();
            (void)DropNotifications();
        }

        if (round == MaxDropReviews && abilities_.ForgetDroppedTags()) {
            Log::Error(LogAbilities,
                       "The abilities of actor {Owner} started and ended each other by tags more "
                       "than {Limit} times in a row; they wait for the next tag change",
                       owner, MaxDropReviews);
        }
    }

    flushing_ = false;
}

void AbilitySystemState::Close() noexcept {
    closed_ = true;
    // 신호가 게임 코드의 알림보다 먼저다(8.3절).
    cues_.Close();
    // 떠나며 부르는 게임 코드가 태그를 바꿔도 효과를 새로 걸지 않는다.
    tagEffects_.Close();
    effects_.Close();
    scriptWatches_.Close();
    effectWatches_.Clear();
    abilityWatches_.Clear();
    eventWatches_.Clear();
    confirmWatches_.Clear();
    attributeWatches_.Clear();
    tagWatches_.Clear();
    attributes_.Close();
    if (tags_.HasValue()) {
        (void)tags_.Value().DropChanges();
    }
}

} // namespace rocks::detail
