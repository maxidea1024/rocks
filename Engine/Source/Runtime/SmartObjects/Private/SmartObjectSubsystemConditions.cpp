#include "SmartObjectConditions.h"
#include "SmartObjectWorldState.h"

#include <Core/Containers/HashMap.h>
#include <Core/Move.h>
#include <SmartObjects/SmartObjectSubsystem.h>

// Smart Object의 선택 조건과 태그 구독이다(Docs/Design/SmartObject 4.10절).
namespace rocks {

// --- 활성화 ---

void SmartObjectSubsystem::ActivateConditions(SmartObjectHandle object) noexcept {
    SmartObjectRuntime& found = state_->objects[ToSlotHandle(object)];
    if (!found.definition->ConditionLayout()) {
        return;
    }

    ReadScope reading(*this);
    SmartObjectConditionContext context(*this, *world_, found, object);
    context.Activate(found.conditions);
    for (usize index = 0; index < found.slots.Size(); ++index) {
        context.SetSlot(SlotOf(object, index));
        context.Activate(found.slots[index].conditions);
    }
}

void SmartObjectSubsystem::DeactivateConditions(SmartObjectHandle object) noexcept {
    SmartObjectRuntime& found = state_->objects[ToSlotHandle(object)];
    if (!found.definition->ConditionLayout()) {
        return;
    }

    ReadScope reading(*this);
    SmartObjectConditionContext context(*this, *world_, found, object);
    for (usize index = found.slots.Size(); index > 0; --index) {
        context.SetSlot(SlotOf(object, index - 1));
        context.Deactivate(found.slots[index - 1].conditions);
    }

    context.SetSlot(SmartObjectSlotHandle{});
    context.Deactivate(found.conditions);
}

// --- 거르기 ---

Result<void> SmartObjectSubsystem::FilterByConditions(Array<SmartObjectSlotHandle>& slots,
                                                      const InstancedStruct<>& user) noexcept {
    Array<SmartObjectSlotHandle> kept(allocator_);
    // 객체의 등록 순서와 객체 전체의 답이다. 순서는 World 안에서 겹치지 않는다.
    HashMap<uint64, bool> answers(allocator_);
    Array<SmartObjectUserLink> links(allocator_);
    const SmartObjectTemplate* linked = nullptr;
    ReadScope reading(*this);
    for (const SmartObjectSlotHandle slot : slots) {
        SmartObjectSlotRuntime* const found = FindLiveSlot(slot);
        if (found == nullptr) {
            continue;
        }

        SmartObjectRuntime& object = *FindLive(slot.object);
        if (object.definition->ConditionLayout()) {
            if (linked != object.definition.Get()) {
                if (auto made =
                        LinkSmartObjectUser(user, *object.definition->ConditionLayout(), links);
                    !made) {
                    return made;
                }

                linked = object.definition.Get();
            }

            SmartObjectConditionContext context(*this, *world_, object, slot.object);
            context.SetUser(user, links.View());
            const bool* const known = answers.Find(object.serial);
            const bool passes = known != nullptr ? *known : context.IsTrue(object.conditions);
            if (known == nullptr) {
                if (auto added = answers.Insert(object.serial, passes); !added) {
                    return Result<void>::Failure(added.Error());
                }
            }

            context.SetSlot(slot);
            if (!passes || !context.IsTrue(found->conditions)) {
                continue;
            }
        }

        if (auto added = kept.TryPushBack(slot); !added) {
            return added;
        }
    }

    // 줄기만 하므로 할당하지 않는다.
    slots.Clear();
    (void)slots.TryAppend(kept.View());
    return Result<void>::Success();
}

// --- 태그 ---

Result<SmartObjectTagWatch>
SmartObjectSubsystem::WatchTags(SmartObjectHandle object,
                                WorldConditionInvalidator invalidator) noexcept {
    return AddWatch(object, IndexNone, Move(invalidator));
}

Result<SmartObjectTagWatch>
SmartObjectSubsystem::WatchSlotTags(SmartObjectSlotHandle slot,
                                    WorldConditionInvalidator invalidator) noexcept {
    return FindLiveSlot(slot) != nullptr
               ? AddWatch(slot.object, slot.slot, Move(invalidator))
               : Result<SmartObjectTagWatch>::Failure(ErrorCode::StaleHandle);
}

Result<SmartObjectTagWatch>
SmartObjectSubsystem::AddWatch(SmartObjectHandle object, usize slot,
                               WorldConditionInvalidator invalidator) noexcept {
    using Output = Result<SmartObjectTagWatch>;
    SmartObjectRuntime* const found = FindLive(object);
    if (found == nullptr) {
        return Output::Failure(ErrorCode::StaleHandle);
    }

    if (++state_->lastWatch == 0) {
        ++state_->lastWatch;
    }

    SmartObjectTagWatcher watcher;
    watcher.id = state_->lastWatch;
    watcher.slot = slot;
    watcher.invalidator = Move(invalidator);
    if (auto added = found->watchers.TryPushBack(Move(watcher)); !added) {
        return Output::Failure(added.Error());
    }

    SmartObjectTagWatch watch;
    watch.object = object;
    watch.id = state_->lastWatch;
    return Output::Success(watch);
}

void SmartObjectSubsystem::UnwatchTags(const SmartObjectTagWatch& watch) noexcept {
    SmartObjectRuntime* const found = FindAny(watch.object);
    if (found == nullptr) {
        return;
    }

    for (usize index = 0; index < found->watchers.Size(); ++index) {
        if (found->watchers[index].id == watch.id) {
            (void)found->watchers.TryRemoveAtSwap(index);
            return;
        }
    }
}

bool SmartObjectSubsystem::MatchesTags(SmartObjectHandle object,
                                       const tags::TagQuery& query) const noexcept {
    const SmartObjectRuntime* const found = FindAny(object);
    return found != nullptr && tags::MatchesQuery(query, found->tags);
}

bool SmartObjectSubsystem::SlotMatchesTags(SmartObjectSlotHandle slot,
                                           const tags::TagQuery& query) const noexcept {
    const SmartObjectSlotRuntime* const found = FindAnySlot(slot);
    return found != nullptr && tags::MatchesQuery(query, found->tags);
}

} // namespace rocks
