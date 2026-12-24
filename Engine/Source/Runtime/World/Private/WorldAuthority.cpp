#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>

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

    const ComponentRecord* entry = componentRecords_.Find(object.slot);
    return entry != nullptr && entry->component == object && entry->netClass;
}

Result<void> World::MarkActorReceived(ObjectHandle actor) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    record->netReceived = true;
    return Result<void>::Success();
}

bool World::HasOwnNetFields(ObjectHandle object, bool actor) noexcept {
    auto type = objects_.AcquireType(Access(), object);
    const uint32 fields = type ? type.Value().NetFieldCount() : 0;
    if (fields == 0) {
        return false;
    }

    uint32& shared = actor ? actorNetFields_ : componentNetFields_;
    if (shared == UnknownNetFields) {
        auto base = objects_.AcquireRegisteredType(Access(), actor ? ObjectTypeIdOf<Actor>()
                                                                   : ObjectTypeIdOf<Component>());
        if (!base) {
            // 파생 타입은 base 없이 등록되지 않는다.
            platform::Fatal("World could not find the Actor or Component type of its own object");
        }

        shared = base.Value().NetFieldCount();
    }

    return fields > shared;
}

void World::NoteActorNetClass(ObjectHandle actor) noexcept {
    const bool replicated = HasOwnNetFields(actor, true);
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
