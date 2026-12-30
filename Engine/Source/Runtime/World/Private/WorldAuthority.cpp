#include <Object/ConstructionContext.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>

#include <Core/Move.h>
#include <Core/Text/NameComponent.h>
#include <Platform/Fatal.h>

namespace rocks {

// --- 객체 단위 권한(Docs/Design/EngineRuntime 44.9절) ---

bool World::HasActorAuthority(ObjectHandle actor) const noexcept {
    if (hasAuthority_) {
        return true;
    }

    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr && !record->netReceived && !record->netBundle;
}

bool World::IsReplicatedClass(ObjectHandle object) const noexcept {
    if (const ActorRecord* record = FindActorRecord(object)) {
        return record->netClass;
    }

    const ComponentRecord* entry = FindComponentRecord(object);
    return entry != nullptr && entry->netClass;
}

Result<void> World::MarkActorReceived(ObjectHandle actor) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    record->netReceived = true;
    return Result<void>::Success();
}

bool World::IsActorReceived(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr && record->netReceived;
}

bool World::IsActorHeldByServer(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr && record->netReceived && !record->netReleased;
}

Result<void> World::SetComponentReceived(ObjectHandle component, bool received) noexcept {
    ComponentRecord* record = FindComponentRecord(component);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (received && !IsActorReceived(record->actor)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    record->netReceived = received;
    return Result<void>::Success();
}

bool World::IsComponentReceived(ObjectHandle component) const noexcept {
    const ComponentRecord* record = FindComponentRecord(component);
    return record != nullptr && record->netReceived;
}

Result<void> World::DestroyFinishedComponent(ObjectHandle component) noexcept {
    if (IsComponentReceived(component) && IsActorHeldByServer(GetOwningActor(component))) {
        return Result<void>::Success();
    }

    return DestroyComponent(component);
}

Result<void> World::ReleaseReceivedActor(ObjectHandle actor, bool keepNetObjects) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    record->netReleased = true;
    if (record->netHeld && !keepNetObjects) {
        record->netHeld.Reset();
        // 파괴가 아니어도 회수할 것이 생겼다. 도는 중인 수집은 이미 표시했을 수 있다.
        gcPending_ = true;
        destroyedDuringCycle_ = true;
    }

    // 놓으면 떼기 통지가 나가고, 그 코드가 수명을 고칠 수 있다. 수명을 먼저 건다.
    auto armed = ArmActorLifeSpan(actor, record->initialLifeSpan);
    (void)SetActorMovedByServer(actor, false);
    usize index = 0;
    const ActorRecord* current = FindActorRecord(actor);
    while (current != nullptr && index < current->components.Size()) {
        const usize count = current->components.Size();
        const ObjectHandle component = current->components[index];
        (void)SetComponentMovedByServer(component, false);
        // 통지를 받은 코드가 목록을 바꿨으면 처음부터 다시 본다. 이미 푼 것에는 아무 일도 없다.
        current = FindActorRecord(actor);
        const bool same = current != nullptr && current->components.Size() == count &&
                          current->components[index] == component;
        index = same ? index + 1 : 0;
    }

    return armed;
}

Result<void> World::ReclaimReceivedActor(ObjectHandle actor) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (!record->netReceived) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (record->state == ActorState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    record->netReleased = false;
    // 힙의 항목은 번호가 달라 무시된다.
    record->lifeSpanSequence = 0;
    return Result<void>::Success();
}

Result<ObjectHandle> World::NewNetObject(ObjectHandle actor, TypeId type) noexcept {
    using Made = Result<ObjectHandle>;
    if (!CanMutate()) {
        return Made::Failure(ErrorCode::ShuttingDown);
    }

    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Made::Failure(ErrorCode::StaleHandle);
    }

    if (record->state == ActorState::PendingDestroy) {
        return Made::Failure(ErrorCode::Destroyed);
    }

    // Actor와 Component는 World의 장부에 들어야 한다. 여기서 만들면 아무도 깨우거나 정리하지
    // 않는다.
    auto wanted = objects_.Types().Acquire(type);
    if (!wanted) {
        return Made::Failure(wanted.Error());
    }

    if (wanted.Value().IsA(ObjectTypeIdOf<Actor>()) ||
        wanted.Value().IsA(ObjectTypeIdOf<Component>())) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    ObjectAccessScope scope(Access());

    // 만든 뒤에는 실패하지 않게 자리부터 잡는다.
    if (!record->netHeld) {
        auto list = UniquePtr<Array<RootRef<Object>>>::TryMake(allocator_, allocator_);
        if (!list) {
            return Made::Failure(list.Error());
        }

        record->netHeld = Move(list.Value());
    }

    if (auto reserved = record->netHeld->TryReserve(record->netHeld->Size() + 1); !reserved) {
        return Made::Failure(reserved.Error());
    }

    char name[MaxNameComponentBytes];
    auto named = ComposeComponentName(actor, type, Span<char>(name, MaxNameComponentBytes));
    if (!named) {
        return Made::Failure(named.Error());
    }

    ConstructionContext transaction(objects_, Access(), CreationKey());
    if (RunsGameplayHooks()) {
        if (auto set = transaction.SetCreationOrigin(ObjectOrigin::Runtime); !set) {
            return Made::Failure(set.Error());
        }
    }

    auto pending = transaction.Create<Object>(type, actor, StringView(name, named.Value()));
    if (!pending) {
        return Made::Failure(pending.Error());
    }

    auto created = transaction.Commit();
    if (!created) {
        return Made::Failure(created.Error());
    }

    const ObjectHandle object = created.Value().Handle();
    // 생성자가 World를 바꿨을 수 있으므로 다시 찾는다.
    record = FindActorRecord(actor);
    if (record == nullptr || !record->netHeld) {
        return Made::Failure(ErrorCode::StaleHandle);
    }

    if (auto held = record->netHeld->TryPushBack(Move(created.Value())); !held) {
        return Made::Failure(held.Error());
    }

    return Made::Success(object);
}

bool World::DropNetObject(ObjectHandle actor, ObjectHandle object) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    const usize count = record != nullptr && record->netHeld ? record->netHeld->Size() : 0;
    for (usize index = 0; index < count; ++index) {
        if ((*record->netHeld)[index].Handle() == object) {
            (void)record->netHeld->TryRemoveAtSwap(index);
            gcPending_ = true;
            destroyedDuringCycle_ = true;
            return true;
        }
    }

    return false;
}

bool World::HoldsNetObject(ObjectHandle actor, ObjectHandle object) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    const usize count = record != nullptr && record->netHeld ? record->netHeld->Size() : 0;
    for (usize index = 0; index < count; ++index) {
        if ((*record->netHeld)[index].Handle() == object) {
            return true;
        }
    }

    return false;
}

usize World::CountNetObjects(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr && record->netHeld ? record->netHeld->Size() : 0;
}

ObjectHandle World::GetNetObject(ObjectHandle actor, usize index) const noexcept {
    return index < CountNetObjects(actor) ? (*FindActorRecord(actor)->netHeld)[index].Handle()
                                          : ObjectHandle{};
}

bool World::HasOwnNetMembers(ObjectHandle object, bool actor) noexcept {
    // 파생 타입의 표는 base의 것을 앞에 두고 늘기만 하므로 합만 견줘도 된다.
    const auto count = [](const TypeLease& type) noexcept {
        return type.NetFieldCount() + type.NetRpcCount();
    };
    auto type = objects_.AcquireType(Access(), object);
    const uint32 members = type ? count(type.Value()) : 0;
    if (members == 0) {
        return false;
    }

    uint32& shared = actor ? actorNetMembers_ : componentNetMembers_;
    if (shared == UnknownNetMembers) {
        auto base = objects_.AcquireRegisteredType(Access(), actor ? ObjectTypeIdOf<Actor>()
                                                                   : ObjectTypeIdOf<Component>());
        if (!base) {
            // 파생 타입은 base 없이 등록되지 않는다.
            platform::Fatal("World could not find the Actor or Component type of its own object");
        }

        shared = count(base.Value());
    }

    return members > shared;
}

void World::SetDedicatedServer(bool value) noexcept {
    isDedicatedServer_ = value;
    ApplyRpcWorld();
}

void World::SetHasAuthority(bool authority) noexcept {
    hasAuthority_ = authority;
    ApplyRpcWorld();
}

void World::ApplyRpcWorld() noexcept {
    const RpcWorldKind kind = !hasAuthority_       ? RpcWorldKind::Client
                              : isDedicatedServer_ ? RpcWorldKind::Server
                                                   : RpcWorldKind::Standalone;
    if (!objects_.SetRpcWorld(Access(), kind, this)) {
        platform::Fatal("The role of a World was changed outside its owner thread");
    }
}

void World::NoteActorNetClass(ObjectHandle actor) noexcept {
    const bool replicated = HasOwnNetMembers(actor, true);
    if (ActorRecord* record = FindActorRecord(actor)) {
        record->netClass = replicated;
        record->netBundle = record->netBundle || replicated;
    }
}

void World::RefreshNetBundle(ActorRecord& record) noexcept {
    if (!record.netBundle) {
        return;
    }

    record.netBundle = record.netClass;
    for (const ObjectHandle component : record.components) {
        const ComponentRecord* entry = componentRecords_.Find(component.slot);
        if (entry != nullptr && entry->component == component && entry->netClass) {
            record.netBundle = true;
            return;
        }
    }
}

} // namespace rocks
