#include "SmartObjectCollectionId.h"
#include "SmartObjectWorldState.h"
#include "SmartObjectsLog.h"

#include <ContentHashing/DeriveGuid.h>
#include <SmartObjects/SmartObjectCollectionComponent.generated.h>
#include <SmartObjects/SmartObjectCollectionComponent.h>
#include <SmartObjects/SmartObjectComponent.generated.h>
#include <SmartObjects/SmartObjectComponent.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <World/LevelTransform.h>
#include <World/World.h>

// 레벨이 언로드돼도 남는 객체다(Docs/Design/SmartObject 7.4절).
namespace rocks {

Result<void> SmartObjectSubsystem::Register(SmartObjectCollectionComponent& collection) noexcept {
    if (auto writable = CheckWritable("Register"); !writable) {
        return writable;
    }

    if (!collection.active_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const bool started = state_->phase != SmartObjectPhase::BeforeStart;
    if (started) {
        if (auto running = CheckRunning("Register"); !running) {
            return running;
        }
    }

    SmartObjectCollectionRecord record;
    record.order = state_->nextSerial;
    const auto added = state_->collections.Insert(collection.Handle(), record);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    if (added.Value() == InsertOutcome::AlreadyPresent) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    ++state_->nextSerial;
    if (!started) {
        return Result<void>::Success();
    }

    auto made = AddCollection(collection);
    if (!made) {
        (void)state_->collections.Erase(collection.Handle());
    }

    return made;
}

void SmartObjectSubsystem::AddPendingCollections() noexcept {
    // 등록 순서가 앞인 것부터 하나씩 고른다. 모음은 레벨마다 하나라 적다.
    uint64 done = 0;
    for (;;) {
        ObjectHandle next;
        uint64 nextOrder = 0;
        for (const auto [collection, record] : state_->collections) {
            if (record.order > done && (next.IsNull() || record.order < nextOrder)) {
                next = collection;
                nextOrder = record.order;
            }
        }

        // 앞 모음의 event를 받은 쪽이 편집 World를 멈췄으면 그만둔다.
        if (next.IsNull() || !IsRunning()) {
            return;
        }

        done = nextOrder;
        (void)world_->With<SmartObjectCollectionComponent>(
            next, [&](SmartObjectCollectionComponent& collection) noexcept {
                if (auto made = AddCollection(collection); !made) {
                    Log::Error(LogSmartObjects,
                               "The smart object collection of actor {Owner} is not added: {Error}",
                               world_->GetEntityId(collection.GetOwner()),
                               ErrorCodeName(made.Error()));
                }
            });
    }
}

Result<void>
SmartObjectSubsystem::AddCollection(SmartObjectCollectionComponent& collection) noexcept {
    const auto level = world_->GetActorLevel(collection.GetOwner());
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    const auto instance = world_->GetLevelInstanceGuid(level.Value());
    if (!instance) {
        return Result<void>::Failure(instance.Error());
    }

    const auto levelTransform = world_->GetLevelTransform(level.Value());
    if (!levelTransform) {
        return Result<void>::Failure(levelTransform.Error());
    }

    state_->collections.Find(collection.Handle())->levelInstance = instance.Value();
    const Span<const SmartObjectCollectionEntry> entries = collection.Entries();
    if (auto reserved =
            state_->byCollectionId.Reserve(state_->byCollectionId.Count() + entries.Size());
        !reserved) {
        return reserved;
    }

    for (usize index = 0; index < entries.Size(); ++index) {
        const SmartObjectCollectionEntry& entry = entries[index];
        // 로드하지 못한 정의는 로드한 쪽이 알렸다.
        if (index >= collection.definitions_.Size() || !collection.definitions_[index]) {
            continue;
        }

        const Guid id = EntryId(entry, instance.Value());
        if (const SmartObjectHandle* const known = state_->byCollectionId.Find(id)) {
            SmartObjectRuntime& object = state_->objects[ToSlotHandle(*known)];
            if (object.collection.IsNull()) {
                object.collection = collection.Handle();
            } else {
                Log::Warning(LogSmartObjects,
                             "The smart object at entity {Entity} path '{Path}' is already in "
                             "another collection",
                             entry.component.entity, entry.component.subPath.View());
            }

            continue;
        }

        auto created = Insert(collection.definitions_[index],
                              ApplyLevelTransformTo(levelTransform.Value(), entry.transform,
                                                    LevelTransformParts::All()),
                              {}, ObjectHandle{});
        if (!created) {
            Log::Error(LogSmartObjects,
                       "The smart object at entity {Entity} path '{Path}' is not added from its "
                       "collection: {Error}",
                       entry.component.entity, entry.component.subPath.View(),
                       ErrorCodeName(created.Error()));
            continue;
        }

        LinkCollectionId(created.Value(), id, collection.Handle());
    }

    return Result<void>::Success();
}

Result<void> SmartObjectSubsystem::Unregister(SmartObjectCollectionComponent& collection) noexcept {
    if (!state_) {
        return Result<void>::Success();
    }

    if (auto writable = CheckWritable("Unregister"); !writable) {
        return writable;
    }

    const SmartObjectCollectionRecord* const record = state_->collections.Find(collection.Handle());
    if (record == nullptr) {
        return Result<void>::Success();
    }

    const Guid levelInstance = record->levelInstance;
    (void)state_->collections.Erase(collection.Handle());
    // 만든 순서의 거꾸로 없앤다.
    const Span<const SmartObjectCollectionEntry> entries = collection.Entries();
    for (usize index = entries.Size(); index > 0; --index) {
        const SmartObjectHandle* const known =
            state_->byCollectionId.Find(EntryId(entries[index - 1], levelInstance));
        if (known == nullptr) {
            continue;
        }

        const SmartObjectHandle object = *known;
        SmartObjectRuntime& found = state_->objects[ToSlotHandle(object)];
        if (found.collection != collection.Handle()) {
            continue;
        }

        found.collection = ObjectHandle{};
        if (found.component.IsNull()) {
            DestroyNow(object);
        }
    }

    return Result<void>::Success();
}

Guid SmartObjectSubsystem::EntryId(const SmartObjectCollectionEntry& entry,
                                   const Guid& levelInstance) noexcept {
    const Guid entity = levelInstance == Guid{} ? entry.component.entity
                                                : DeriveGuid(World::LevelInstanceEntityDomain,
                                                             levelInstance, entry.component.entity);
    return SmartObjectCollectionId(entity, entry.component.subPath.View());
}

void SmartObjectSubsystem::LinkCollectionId(SmartObjectHandle object, const Guid& id,
                                            ObjectHandle collection) noexcept {
    // 부르는 쪽이 자리를 잡아 두어 실패하지 않는다.
    (void)state_->byCollectionId.Insert(id, object);
    SmartObjectRuntime& found = state_->objects[ToSlotHandle(object)];
    found.collectionId = id;
    found.collection = collection;
}

Result<bool> SmartObjectSubsystem::BindToCollection(const Guid& id, SmartObjectComponent& component,
                                                    ObjectHandle& collection) noexcept {
    using Output = Result<bool>;
    const SmartObjectHandle* const known = state_->byCollectionId.Find(id);
    if (known == nullptr) {
        return Output::Success(false);
    }

    const SmartObjectHandle object = *known;
    const SmartObjectRuntime& found = state_->objects[ToSlotHandle(object)];
    if (!found.component.IsNull()) {
        return Output::Failure(ErrorCode::AlreadyExists);
    }

    if (found.definition == component.Definition()) {
        const auto bound = Bind(object, component);
        return bound ? Output::Success(true) : Output::Failure(bound.Error());
    }

    Log::Warning(LogSmartObjects,
                 "The smart object of actor {Owner} replaces the one in its collection: the "
                 "definition or its parameters changed after the level was saved",
                 world_->GetEntityId(component.GetOwner()));
    const ObjectHandle keeper = found.collection;
    DestroyNow(object);
    // 알림을 받은 쪽이 이 컴포넌트를 먼저 등록하거나 풀었을 수 있다.
    if (component.object_.IsSet()) {
        return Output::Failure(ErrorCode::AlreadyExists);
    }

    if (!component.active_) {
        return Output::Failure(ErrorCode::NotReady);
    }

    // 그사이 모음이 풀렸으면 보통 객체다.
    collection = state_->collections.Contains(keeper) ? keeper : ObjectHandle{};
    return Output::Success(false);
}

Result<void> SmartObjectSubsystem::Bind(SmartObjectHandle object,
                                        SmartObjectComponent& component) noexcept {
    if (auto moved = SetTransform(object, component.SmartObjectTransform()); !moved) {
        return moved;
    }

    // 조건의 주인 Actor가 바뀐다(4.10절).
    DeactivateConditions(object);
    state_->objects[ToSlotHandle(object)].component = component.Handle();
    component.object_ = object;
    ActivateConditions(object);
    SmartObjectEvent event;
    event.object = object;
    event.reason = SmartObjectChangeReason::ComponentBound;
    Send(event);
    return Result<void>::Success();
}

void SmartObjectSubsystem::Detach(SmartObjectHandle object) noexcept {
    const SmartObjectRuntime* found = FindLive(object);
    // 푸는 알림을 받은 쪽이 다시 풀면 바깥이 마저 한다.
    if (found == nullptr || found->unbinding) {
        return;
    }

    Unbind(object);
    // 알림을 받은 쪽이 모음을 풀었으면 남겨 둘 곳이 없다.
    found = FindLive(object);
    if (found != nullptr && found->component.IsNull() && found->collection.IsNull()) {
        DestroyNow(object);
        return;
    }

    // 알림을 받은 쪽이 객체를 없애거나 컴포넌트를 다시 묶을 수 있다.
    for (usize index = 0;; ++index) {
        found = FindLive(object);
        if (found == nullptr || !found->component.IsNull() || index >= found->slots.Size()) {
            return;
        }

        if (found->slots[index].state == SmartObjectSlotState::Occupied) {
            Interrupt(SlotOf(object, index), found->slots[index].user);
        }
    }
}

Result<void> SmartObjectSubsystem::DestroyUnbound(const SmartObjectComponent& component) noexcept {
    if (!state_ || !component.CanBePartOfCollection() || state_->byCollectionId.Count() == 0) {
        return Result<void>::Success();
    }

    if (auto writable = CheckWritable("DestroyUnbound"); !writable) {
        return writable;
    }

    const auto id = SmartObjectCollectionId(*world_, component.Handle());
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    const SmartObjectHandle* const known = state_->byCollectionId.Find(id.Value());
    if (known == nullptr) {
        return Result<void>::Success();
    }

    // 없애는 동안 목록이 바뀌므로 복사한다.
    const SmartObjectHandle object = *known;
    if (state_->objects[ToSlotHandle(object)].component.IsNull()) {
        DestroyNow(object);
    }

    return Result<void>::Success();
}

bool SmartObjectSubsystem::IsInCollection(SmartObjectHandle object) const noexcept {
    const SmartObjectRuntime* const found = FindAny(object);
    return found != nullptr && !found->collection.IsNull();
}

} // namespace rocks
