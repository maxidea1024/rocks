#include "SmartObjectWorldState.h"
#include "SmartObjectsLog.h"

#include <Core/Move.h>
#include <SmartObjects/SmartObjectComponent.generated.h>
#include <SmartObjects/SmartObjectComponent.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <SmartObjects/SmartObjectsTags.h>
#include <Tags/TagValues.h>
#include <World/World.h>

// Smart Object의 켜짐·태그·event와 읽기다(Docs/Design/SmartObject 4.6·4.8절).
namespace rocks {

ROCKS_DEFINE_TAG(SmartObjectGameplayReason, "SmartObject.EnabledReason.Gameplay");

namespace {

// 게임 규칙의 까닭이 쓰는 bit다.
constexpr uint32 GameplayReasonBit = 0;

} // namespace

// --- 켜고 끄기(4.6절) ---

usize SmartObjectSubsystem::FindReason(const tags::Tag& reason) const noexcept {
    const tags::TagDictionary& dictionary = *state_->dictionary;
    const tags::TagId gameplay = SmartObjectGameplayReason.Id();
    if (dictionary.Contains(gameplay) && dictionary.IdOf(gameplay) == reason.id) {
        return GameplayReasonBit;
    }

    for (uint32 index = GameplayReasonBit + 1; index < state_->reasonCount; ++index) {
        if (state_->reasons[index] == reason) {
            return index;
        }
    }

    return IndexNone;
}

Result<uint32> SmartObjectSubsystem::FindOrAddReason(const tags::Tag& reason) noexcept {
    const usize found = FindReason(reason);
    if (found != IndexNone) {
        return Result<uint32>::Success(static_cast<uint32>(found));
    }

    if (state_->reasonCount == MaxEnabledReasons) {
        Log::Error(LogSmartObjects,
                   "Smart objects can't be disabled for another reason: this world already uses "
                   "{Count} reasons",
                   MaxEnabledReasons);
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    state_->reasons[state_->reasonCount] = reason;
    return Result<uint32>::Success(state_->reasonCount++);
}

Result<void> SmartObjectSubsystem::SetEnabled(SmartObjectHandle object, bool enabled) noexcept {
    if (auto writable = CheckWritable("SetEnabled"); !writable) {
        return writable;
    }

    return SetReasonBit(object, GameplayReasonBit, enabled);
}

Result<void> SmartObjectSubsystem::SetEnabledForReason(SmartObjectHandle object,
                                                       const tags::Tag& reason,
                                                       bool enabled) noexcept {
    if (auto writable = CheckWritable("SetEnabledForReason"); !writable) {
        return writable;
    }

    if (FindLive(object) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (reason == tags::Tag{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 끈 적 없는 까닭을 켜는 것은 할 일이 없다. 까닭의 자리를 쓰지 않는다.
    if (enabled && FindReason(reason) == IndexNone) {
        return Result<void>::Success();
    }

    const auto bit = FindOrAddReason(reason);
    return bit ? SetReasonBit(object, bit.Value(), enabled) : Result<void>::Failure(bit.Error());
}

Result<void> SmartObjectSubsystem::SetReasonBit(SmartObjectHandle object, uint32 reason,
                                                bool enabled) noexcept {
    SmartObjectRuntime* const found = FindLive(object);
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const uint16 bit = static_cast<uint16>(1u << reason);
    found->disabledReasons =
        static_cast<uint16>(enabled ? found->disabledReasons & ~bit : found->disabledReasons | bit);
    AnnounceEnabled(object);
    return Result<void>::Success();
}

void SmartObjectSubsystem::AnnounceEnabled(SmartObjectHandle object) noexcept {
    SmartObjectRuntime* found = FindLive(object);
    if (found->IsEnabled() == found->announcedEnabled) {
        return;
    }

    found->announcedEnabled = found->IsEnabled();
    const uint32 announcement = ++found->announcements;
    const usize slotCount = found->slots.Size();
    SmartObjectEvent event;
    event.object = object;
    event.reason = found->announcedEnabled ? SmartObjectChangeReason::ObjectEnabled
                                           : SmartObjectChangeReason::ObjectDisabled;
    Send(event);
    for (usize index = 0; index < slotCount; ++index) {
        // 받은 쪽이 다시 켜거나 껐으면 그 호출이 자리까지 알렸다.
        found = FindLive(object);
        if (found == nullptr || found->announcements != announcement) {
            return;
        }

        AnnounceSlotEnabled(SlotOf(object, index));
    }
}

void SmartObjectSubsystem::AnnounceSlotEnabled(SmartObjectSlotHandle slot) noexcept {
    SmartObjectSlotRuntime& found = *FindLiveSlot(slot);
    const bool enabled = found.enabled && FindLive(slot.object)->IsEnabled();
    if (enabled == found.announcedEnabled) {
        return;
    }

    found.announcedEnabled = enabled;
    SendSlot(slot, enabled ? SmartObjectChangeReason::SlotEnabled
                           : SmartObjectChangeReason::SlotDisabled);
}

Result<bool> SmartObjectSubsystem::SetSlotEnabled(SmartObjectSlotHandle slot,
                                                  bool enabled) noexcept {
    if (auto writable = CheckWritable("SetSlotEnabled"); !writable) {
        return Result<bool>::Failure(writable.Error());
    }

    SmartObjectSlotRuntime* const found = FindLiveSlot(slot);
    if (found == nullptr) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    const bool previous = found->enabled;
    found->enabled = enabled;
    AnnounceSlotEnabled(slot);
    return Result<bool>::Success(previous);
}

Result<uint32> SmartObjectSubsystem::SetActorSmartObjectsEnabled(ObjectHandle actor,
                                                                 bool enabled) noexcept {
    return ForActorObjects(
        actor, [&](SmartObjectHandle object) noexcept { return SetEnabled(object, enabled); });
}

Result<uint32> SmartObjectSubsystem::SetActorSmartObjectsEnabledForReason(ObjectHandle actor,
                                                                          const tags::Tag& reason,
                                                                          bool enabled) noexcept {
    return ForActorObjects(actor, [&](SmartObjectHandle object) noexcept {
        return SetEnabledForReason(object, reason, enabled);
    });
}

template <class Fn>
Result<uint32> SmartObjectSubsystem::ForActorObjects(ObjectHandle actor, Fn&& fn) noexcept {
    Array<SmartObjectHandle> objects(allocator_);
    if (auto found = AppendActorObjects(actor, objects); !found) {
        return Result<uint32>::Failure(found.Error());
    }

    uint32 changed = 0;
    for (const SmartObjectHandle object : objects) {
        const Result<void> applied = fn(object);
        if (applied) {
            ++changed;
        } else if (applied.Error() != ErrorCode::StaleHandle) {
            // 앞 객체의 event를 받은 쪽이 없앤 객체는 건너뛴다.
            return Result<uint32>::Failure(applied.Error());
        }
    }

    return Result<uint32>::Success(changed);
}

Result<void>
SmartObjectSubsystem::AppendActorObjects(ObjectHandle actor,
                                         Array<SmartObjectHandle>& out) const noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto count = world_->GetComponents(actor, {});
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    Array<ObjectHandle> components(allocator_);
    if (auto sized = components.TryResize(count.Value()); !sized) {
        return sized;
    }

    (void)world_->GetComponents(actor, components.View());
    for (const ObjectHandle component : components) {
        SmartObjectHandle object;
        // 다른 형식의 컴포넌트면 실패한다.
        (void)world_->With<SmartObjectComponent>(
            component,
            [&](const SmartObjectComponent& found) noexcept { object = found.SmartObject(); });
        if (!object.IsSet()) {
            continue;
        }

        if (auto added = out.TryPushBack(object); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool SmartObjectSubsystem::IsEnabled(SmartObjectHandle object) const noexcept {
    const SmartObjectRuntime* const found = FindLive(object);
    return found != nullptr && found->IsEnabled();
}

bool SmartObjectSubsystem::IsEnabledForReason(SmartObjectHandle object,
                                              const tags::Tag& reason) const noexcept {
    const SmartObjectRuntime* const found = FindLive(object);
    if (found == nullptr) {
        return false;
    }

    // 끈 적 없는 까닭은 켜져 있다.
    const usize bit = FindReason(reason);
    return bit == IndexNone || (found->disabledReasons & (1u << bit)) == 0;
}

bool SmartObjectSubsystem::IsSlotEnabled(SmartObjectSlotHandle slot) const noexcept {
    const SmartObjectSlotRuntime* const found = FindLiveSlot(slot);
    return found != nullptr && found->enabled && IsEnabled(slot.object);
}

// --- 태그(4.8절) ---

Result<bool> SmartObjectSubsystem::AddTag(SmartObjectHandle object, const tags::Tag& tag) noexcept {
    return ChangeTag(object, {}, tag, true);
}

Result<bool> SmartObjectSubsystem::RemoveTag(SmartObjectHandle object,
                                             const tags::Tag& tag) noexcept {
    return ChangeTag(object, {}, tag, false);
}

Result<bool> SmartObjectSubsystem::AddSlotTag(SmartObjectSlotHandle slot,
                                              const tags::Tag& tag) noexcept {
    return slot.IsSet() ? ChangeTag(slot.object, slot, tag, true)
                        : Result<bool>::Failure(ErrorCode::StaleHandle);
}

Result<bool> SmartObjectSubsystem::RemoveSlotTag(SmartObjectSlotHandle slot,
                                                 const tags::Tag& tag) noexcept {
    return slot.IsSet() ? ChangeTag(slot.object, slot, tag, false)
                        : Result<bool>::Failure(ErrorCode::StaleHandle);
}

Result<bool> SmartObjectSubsystem::ChangeTag(SmartObjectHandle object, SmartObjectSlotHandle slot,
                                             const tags::Tag& tag, bool add) noexcept {
    if (auto writable = CheckWritable(add ? "AddTag" : "RemoveTag"); !writable) {
        return Result<bool>::Failure(writable.Error());
    }

    SmartObjectRuntime* const found = FindLive(object);
    SmartObjectSlotRuntime* const slotFound = FindLiveSlot(slot);
    if (found == nullptr || (slot.IsSet() && slotFound == nullptr)) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    const tags::TagId id = tags::Resolve(*state_->dictionary, tag);
    if (!id.IsValid()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    tags::TagIdSet& set = slotFound != nullptr ? slotFound->tags : found->tags;
    auto changed = add ? set.TryAdd(id) : Result<bool>::Success(set.Remove(id));
    if (!changed || !changed.Value()) {
        return changed;
    }

    const usize watched = slotFound != nullptr ? slot.slot : IndexNone;
    for (const SmartObjectTagWatcher& watcher : found->watchers) {
        if (watcher.slot == watched) {
            (void)watcher.invalidator.Invalidate();
        }
    }

    SmartObjectEvent event;
    event.object = object;
    event.slot = slot;
    event.reason = add ? SmartObjectChangeReason::TagAdded : SmartObjectChangeReason::TagRemoved;
    event.tag = tag;
    Send(event);
    return Result<bool>::Success(true);
}

bool SmartObjectSubsystem::HasTag(SmartObjectHandle object, const tags::Tag& tag) const noexcept {
    const SmartObjectRuntime* const found = FindAny(object);
    const tags::TagId id =
        found != nullptr ? tags::Resolve(*state_->dictionary, tag) : tags::TagId{};
    return id.IsValid() && found->tags.Has(id);
}

bool SmartObjectSubsystem::HasSlotTag(SmartObjectSlotHandle slot,
                                      const tags::Tag& tag) const noexcept {
    const SmartObjectSlotRuntime* const found = FindAnySlot(slot);
    const tags::TagId id =
        found != nullptr ? tags::Resolve(*state_->dictionary, tag) : tags::TagId{};
    return id.IsValid() && found->tags.Has(id);
}

// --- event(4.8절) ---

Result<void> SmartObjectSubsystem::SendSlotEvent(SmartObjectSlotHandle slot, const tags::Tag& tag,
                                                 const InstancedStruct<>& payload) noexcept {
    if (auto writable = CheckWritable("SendSlotEvent"); !writable) {
        return writable;
    }

    if (FindLiveSlot(slot) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    SmartObjectEvent event;
    event.object = slot.object;
    event.slot = slot;
    event.reason = SmartObjectChangeReason::Event;
    event.tag = tag;
    event.payload = payload.IsEmpty() ? nullptr : &payload;
    Send(event);
    return Result<void>::Success();
}

Result<DelegateHandle> SmartObjectSubsystem::Subscribe(SmartObjectHandle object,
                                                       EventDelegate delegate) noexcept {
    using EventList = MulticastDelegate<void(const SmartObjectEvent&)>;
    if (auto writable = CheckWritable("Subscribe"); !writable) {
        return Result<DelegateHandle>::Failure(writable.Error());
    }

    SmartObjectRuntime* const found = FindLive(object);
    if (found == nullptr) {
        return Result<DelegateHandle>::Failure(ErrorCode::StaleHandle);
    }

    if (!found->event) {
        auto made = SharedPtr<EventList>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<DelegateHandle>::Failure(made.Error());
        }

        found->event = Move(made.Value());
    }

    // 더하면서 버린 옛 구독의 값이 소멸하며 객체를 없애도 목록은 남는다.
    const auto event = found->event;
    return event->TryAdd(Move(delegate));
}

bool SmartObjectSubsystem::Unsubscribe(SmartObjectHandle object,
                                       DelegateHandle subscription) noexcept {
    const SmartObjectRuntime* const found = FindAny(object);
    if (found == nullptr || !found->event) {
        return false;
    }

    // 구독이 붙든 값의 소멸자가 객체를 없애도 목록은 남는다.
    const auto event = found->event;
    return event->Remove(subscription);
}

void SmartObjectSubsystem::Send(const SmartObjectEvent& event) noexcept {
    const SmartObjectRuntime* const found = FindAny(event.object);
    // 받는 쪽이 객체를 없애거나 저장소를 옮겨도 목록은 남는다.
    const auto listeners = found->event;
    if (!found->component.IsNull()) {
        (void)world_->With<SmartObjectComponent>(
            found->component,
            [&](SmartObjectComponent& component) noexcept { component.DeliverEvent(event); });
    }

    if (listeners) {
        listeners->Broadcast(event);
    }
}

void SmartObjectSubsystem::SendSlot(SmartObjectSlotHandle slot, SmartObjectChangeReason reason,
                                    const InstancedStruct<>* payload) noexcept {
    SmartObjectEvent event;
    event.object = slot.object;
    event.slot = slot;
    event.reason = reason;
    event.payload = payload != nullptr && !payload->IsEmpty() ? payload : nullptr;
    Send(event);
}

// --- 읽기 ---

const tags::TagDictionary& SmartObjectSubsystem::Dictionary() const noexcept {
    return *state_->dictionary;
}

bool SmartObjectSubsystem::IsValid(SmartObjectHandle object) const noexcept {
    return FindLive(object) != nullptr;
}

bool SmartObjectSubsystem::IsValid(SmartObjectSlotHandle slot) const noexcept {
    return FindLiveSlot(slot) != nullptr;
}

Result<uint32> SmartObjectSubsystem::SlotCount(SmartObjectHandle object) const noexcept {
    const SmartObjectRuntime* const found = FindAny(object);
    return found != nullptr ? Result<uint32>::Success(static_cast<uint32>(found->slots.Size()))
                            : Result<uint32>::Failure(ErrorCode::StaleHandle);
}

SharedPtr<const SmartObjectTemplate>
SmartObjectSubsystem::Definition(SmartObjectHandle object) const noexcept {
    const SmartObjectRuntime* const found = FindAny(object);
    return found != nullptr ? found->definition : SharedPtr<const SmartObjectTemplate>();
}

ObjectHandle SmartObjectSubsystem::ComponentOf(SmartObjectHandle object) const noexcept {
    const SmartObjectRuntime* const found = FindAny(object);
    return found != nullptr ? found->component : ObjectHandle{};
}

ObjectHandle SmartObjectSubsystem::OwnerActor(SmartObjectHandle object) const noexcept {
    const ObjectHandle component = ComponentOf(object);
    return component.IsNull() ? ObjectHandle{} : world_->GetOwningActor(component);
}

Result<SmartObjectSubsystem::DataView>
SmartObjectSubsystem::OwnerData(SmartObjectHandle object) const noexcept {
    const SmartObjectRuntime* const found = FindAny(object);
    return found != nullptr ? Result<DataView>::Success(DataView(&found->ownerData, 1))
                            : Result<DataView>::Failure(ErrorCode::StaleHandle);
}

Result<SmartObjectSubsystem::DataView>
SmartObjectSubsystem::SlotDefinitionData(SmartObjectSlotHandle slot) const noexcept {
    if (FindAnySlot(slot) == nullptr) {
        return Result<DataView>::Failure(ErrorCode::StaleHandle);
    }

    const SmartObjectTemplate& definition = *FindAny(slot.object)->definition;
    return Result<DataView>::Success(definition.Slots()[slot.slot].definitionData.View());
}

Result<Transform> SmartObjectSubsystem::ObjectTransform(SmartObjectHandle object) noexcept {
    SmartObjectRuntime* const found = FindAny(object);
    if (found == nullptr) {
        return Result<Transform>::Failure(ErrorCode::StaleHandle);
    }

    RefreshTransform(*found);
    return Result<Transform>::Success(found->transform);
}

Result<Transform> SmartObjectSubsystem::SlotTransform(SmartObjectSlotHandle slot) noexcept {
    if (FindAnySlot(slot) == nullptr) {
        return Result<Transform>::Failure(ErrorCode::StaleHandle);
    }

    SmartObjectRuntime& object = *FindAny(slot.object);
    RefreshTransform(object);

    // UE FTransform의 곱과 같다: 비균일 scale이 만드는 shear는 버린다.
    const Transform& world = object.transform;
    const Transform& local = object.definition->Slots()[slot.slot].local;
    return Result<Transform>::Success(Transform(world.rotation * local.rotation,
                                                world.TransformPoint(local.translation),
                                                world.scale * local.scale));
}

usize SmartObjectSubsystem::ObjectCount() const noexcept {
    return state_ ? state_->objects.Size() : 0;
}

} // namespace rocks
