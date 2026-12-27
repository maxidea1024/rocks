#include "WorldInternal.h"

#include <World/Actor.generated.h>
#include <World/World.h>

// prefab으로 만든 Actor의 출처와 배치 번호다(Docs/Design/GameNetworking 6.59절).
namespace rocks {

void World::SetKeepsPrefabOrigins(bool keeps) noexcept {
    keepsPrefabOrigins_ = keeps;
}

const PrefabActorOrigin* World::FindPrefabOrigin(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr && record->prefab && record->prefab->instance ? &record->prefab->origin
                                                                           : nullptr;
}

bool World::NotePrefabReplicated(ObjectHandle actor) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr || !record->prefab || !record->prefab->instance) {
        return false;
    }

    const bool first = !record->prefab->instance->replicated;
    record->prefab->instance->replicated = true;
    return first;
}

void World::EndPrefabCompanion(ObjectHandle actor) noexcept {
    if (ActorRecord* record = FindActorRecord(actor); record != nullptr && record->prefab) {
        record->prefab->origin.companion = false;
    }
}

bool World::UsesPlacedIndices(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr && (record->prefabIndices || IsActorPlacedInNetLevel(actor));
}

Result<void> World::CheckPrefabAdoption(const detail::ActorBatch& batch,
                                        const ActorAdoptOptions& options) const noexcept {
    const PrefabAdoption* prefab = options.prefabParts;
    if (prefab == nullptr) {
        return Result<void>::Success();
    }

    const auto invalid = [] { return Result<void>::Failure(ErrorCode::InvalidArgument); };
    const LevelRecord* level = FindLevelRecord(batch.level);
    if (prefab->actors.Size() != batch.actors.Size() ||
        (options.fromLevel && level != nullptr && level->roster)) {
        return invalid();
    }

    for (usize index = 0; index < prefab->removedRoots.Size(); ++index) {
        const uint32 root = prefab->removedRoots[index];
        if (root >= prefab->rootCount || (index > 0 && root <= prefab->removedRoots[index - 1])) {
            return invalid();
        }
    }

    usize at = 0;
    for (usize position = 0; position < batch.actors.Size(); ++position) {
        const uint32 root = prefab->actors[position].root;
        const usize count = prefab->actors[position].partCount;
        if ((root != NoPrefabRoot && root >= prefab->rootCount) ||
            count > prefab->parts.Size() - at) {
            return invalid();
        }

        for (const uint32 removed : prefab->removedRoots) {
            if (removed == root) {
                return invalid();
            }
        }

        uint32 before = 0;
        for (const PrefabAdoptPart& part : prefab->parts.Slice(at, count)) {
            if (part.placedIndex <= before ||
                part.placedIndex > prefab->actors[position].componentCount) {
                return invalid();
            }

            before = part.placedIndex;
            if (part.component.IsNull()) {
                continue;
            }

            const uint32* index = batch.componentIndex.Find(part.component.slot);
            if (index == nullptr || batch.components[*index].handle != part.component ||
                batch.components[*index].actor != batch.actors[position].handle) {
                return invalid();
            }
        }

        at += count;
    }

    return at == prefab->parts.Size() ? Result<void>::Success() : invalid();
}

Result<void> World::RecordPrefabActors(const detail::ActorBatch& batch) noexcept {
    if (batch.prefab == nullptr) {
        return Result<void>::Success();
    }

    const PrefabAdoption& prefab = *batch.prefab;
    SharedPtr<PrefabInstanceOrigin> instance;
    if (keepsPrefabOrigins_) {
        auto made = SharedPtr<PrefabInstanceOrigin>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        instance = Move(made.Value());
        instance->prefab = prefab.prefab;
        instance->layout = prefab.layout;
        instance->rootCount = prefab.rootCount;
        instance->instance = prefab.instance;
        instance->levelInstance = prefab.levelInstance;
        instance->customFrame = prefab.customFrame;
        instance->layered = prefab.layered;
        instance->overridden = prefab.overridden;
        if (auto taken = instance->removedRoots.TryAppend(prefab.removedRoots); !taken) {
            return taken;
        }

        if (auto reserved = instance->actors.TryReserve(batch.actors.Size()); !reserved) {
            return reserved;
        }
    }

    usize at = 0;
    for (usize position = 0; position < batch.actors.Size(); ++position) {
        const detail::BatchActor& actor = batch.actors[position];
        const PrefabAdoptActor& source = prefab.actors[position];
        const Span<const PrefabAdoptPart> parts = prefab.parts.Slice(at, source.partCount);
        at += source.partCount;
        ActorRecord& record = *FindActorRecord(actor.handle);
        record.prefabIndices = true;
        for (const PrefabAdoptPart& part : parts) {
            if (part.component.IsNull()) {
                continue;
            }

            uint16& number = FindComponentRecord(part.component)->placedIndex;
            if (number != 0) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            number = part.placedIndex;
        }

        // 클라이언트의 것은 서버에서 받은 것만 부분을 견준다.
        if (!instance && !batch.received) {
            continue;
        }

        auto made = UniquePtr<detail::PrefabActorRecord>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        detail::PrefabActorRecord& kept = *made.Value();
        // 수와 해시는 명단에만 쓴다. 여기서는 버린다.
        PlacedNetActor counted;
        for (const PrefabAdoptPart& part : parts) {
            auto added = part.component.IsNull()
                             ? (instance ? kept.origin.removed.TryPushBack(part.placedIndex)
                                         : Result<void>::Success())
                             : RecordPlacedNetPart(kept.parts, counted, part.component,
                                                   part.component == actor.root, false);
            if (!added) {
                return added;
            }
        }

        if (instance) {
            kept.instance = instance;
            kept.position = static_cast<uint32>(position);
            kept.origin.instance = instance.Get();
            kept.origin.root = source.root;
            kept.origin.componentCount = source.componentCount;
            (void)With<Actor>(actor.handle, [&](Actor& value) noexcept {
                kept.origin.companion =
                    !value.replication_.enabled && value.replication_.createOnClients;
            });
            // 용량은 위에서 확보했다.
            (void)instance->actors.TryPushBack(actor.handle);
        }

        record.prefab = Move(made.Value());
    }

    return Result<void>::Success();
}

void World::LeavePrefabInstance(ActorRecord& record) noexcept {
    if (record.prefab && record.prefab->instance) {
        record.prefab->instance->actors[record.prefab->position] = ObjectHandle{};
    }
}

void World::TakePrefabOrigin(ActorRecord& record,
                             UniquePtr<detail::PrefabActorRecord> prefab) noexcept {
    record.prefab = Move(prefab);
    if (record.prefab && record.prefab->instance) {
        record.prefab->instance->actors[record.prefab->position] = record.handle;
    }
}

} // namespace rocks
