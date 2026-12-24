#include "AbilitySystemState.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Core/Diagnostics/Log.h>
#include <World/World.h>

namespace rocks::detail {

AbilitySystemState::AbilitySystemState(AbilitySystemComponent& component,
                                       const tags::TagDictionary* dictionary,
                                       Allocator& allocator) noexcept
    : component_(component), attributes_(*this, component, allocator), attributeWatches_(allocator),
      tagWatches_(allocator) {
    if (dictionary != nullptr) {
        tags_.Emplace(*dictionary, allocator);
    }
}

bool AbilitySystemState::NotifyTag() noexcept {
    if (!tags_.HasValue()) {
        return false;
    }

    const Optional<TagCountChange> change = tags_.Value().PopChange();
    if (!change.HasValue()) {
        return false;
    }

    const TagCountChange& changed = change.Value();
    tagWatches_.Notify(
        [&](const TagWatchKey& key) noexcept {
            return key.tag == changed.tag &&
                   (key.kind == TagWatchKind::Count || changed.ChangesPresence());
        },
        changed);
    return true;
}

bool AbilitySystemState::NotifyAttribute() noexcept {
    float old = 0.0f;
    AttributeNode* const node = attributes_.PopChanged(old);
    if (node == nullptr) {
        return false;
    }

    const AttributeChange change{node->key, old, node->value.currentValue};
    attributes_.NotifyCurrentChanged(*node, change.old, change.now);
    attributeWatches_.Notify(
        [&](const AttributeKey& key) noexcept { return key == change.attribute; }, change);
    return true;
}

bool AbilitySystemState::DropNotifications() noexcept {
    bool dropped = tags_.HasValue() && tags_.Value().DropChanges();
    float old = 0.0f;
    while (attributes_.PopChanged(old) != nullptr) {
        dropped = true;
    }

    return dropped;
}

void AbilitySystemState::Flush() noexcept {
    if (flushing_ || closed_) {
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
    const auto owner = component_.GetWorld().GetEntityId(component_.GetOwner());
    flushing_ = true;
    uint32 sent = 0;
    while (sent < MaxNotifications && (NotifyTag() || NotifyAttribute())) {
        ++sent;
    }

    if (sent == MaxNotifications && DropNotifications()) {
        Log::Error(LogAbilities,
                   "The watchers of actor {Owner} changed attributes or tags more "
                   "than {Limit} times in a row; the remaining notifications are dropped",
                   owner, MaxNotifications);
    }

    flushing_ = false;
}

void AbilitySystemState::Close() noexcept {
    closed_ = true;
    attributeWatches_.Clear();
    tagWatches_.Clear();
    attributes_.Close();
    if (tags_.HasValue()) {
        (void)tags_.Value().DropChanges();
    }
}

} // namespace rocks::detail
