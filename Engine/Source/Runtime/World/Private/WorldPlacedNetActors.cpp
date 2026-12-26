#include "WorldInternal.h"

#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>

// 레벨에 놓인 Actor의 명단이다(Docs/Design/EngineRuntime 44.16절, 게임 네트워킹 6.50절).
namespace rocks {

namespace world_placed_net_actors {

constexpr StringView LevelNetKeyDomain = "Rocks.World.LevelNetKey.v1";

} // namespace world_placed_net_actors

void World::SetKeepsPlacedNetActors(bool keeps) noexcept {
    keepsPlacedNetActors_ = keeps;
}

Guid World::GetLevelNetKey(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr ||
        (record->levelAsset.value == Guid{} && record->instanceGuid == Guid{})) {
        return Guid{};
    }

    const GuidByteArray instance = GuidBytes(record->instanceGuid);
    const GuidByteArray asset = GuidBytes(record->levelAsset.value);
    const uint32 number = static_cast<uint32>(record->streamingCell);
    const uint8 cell[4] = {static_cast<uint8>(number >> 24), static_cast<uint8>(number >> 16),
                           static_cast<uint8>(number >> 8), static_cast<uint8>(number)};
    const Span<const uint8> parts[3] = {instance.View(), asset.View(),
                                        Span<const uint8>(cell, sizeof(cell))};
    return DeriveGuid(world_placed_net_actors::LevelNetKeyDomain,
                      Span<const Span<const uint8>>(parts, 3));
}

bool World::KeepsNetRoster(const detail::ActorBatch& batch) const noexcept {
    if (!batch.fromLevel || batch.received || !RunsGameplayHooks() ||
        (hasAuthority_ && !keepsPlacedNetActors_)) {
        return false;
    }

    const LevelRecord* level = FindLevelRecord(batch.level);
    return level != nullptr && !level->adoptionFinished && GetLevelNetKey(batch.level) != Guid{};
}

Result<void> World::RecordPlacedNetActors(detail::ActorBatch& batch) noexcept {
    if (!KeepsNetRoster(batch)) {
        return Result<void>::Success();
    }

    LevelRecord& level = *FindLevelRecord(batch.level);
    if (!level.roster) {
        auto made = UniquePtr<LevelNetRoster>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        level.roster = Move(made.Value());
        level.roster->state.kept = true;
    }

    LevelNetRoster& roster = *level.roster;
    batch.inRoster = true;
    batch.firstRosterActor = roster.actors.Size();
    batch.firstRosterPart = roster.parts.Size();
    ++roster.batches;
    for (const detail::BatchActor& actor : batch.actors) {
        ActorReplication settings;
        auto read = With<Actor>(actor.handle,
                                [&](Actor& value) noexcept { settings = value.replication_; });
        auto type = objects_.AcquireType(Access(), actor.handle);
        if (!read || !type) {
            return Result<void>::Failure(read ? type.Error() : read.Error());
        }

        if (!settings.enabled) {
            continue;
        }

        PlacedNetActor placed;
        placed.actor = actor.handle;
        placed.entity = actor.entityId;
        placed.type = type.Value().Id();
        placed.firstPart = static_cast<uint32>(roster.parts.Size());
        placed.componentCount = static_cast<uint32>(actor.componentCount);
        placed.replicateTransform = settings.replicateTransform;
        for (usize index = 0; index < actor.componentCount; ++index) {
            const ObjectHandle component =
                batch.components[actor.firstComponent + index].handle;
            if (auto added = RecordPlacedNetPart(roster, placed, component,
                                                 component == actor.root);
                !added) {
                return added;
            }
        }

        if (auto pushed = roster.actors.TryPushBack(placed); !pushed) {
            return pushed;
        }

        ActorRecord& record = *FindActorRecord(actor.handle);
        record.netPlaced = true;
        // 서버가 정한 것이다. hook이 권한을 물으면 처음부터 없다.
        record.netReceived = !hasAuthority_;
    }

    return Result<void>::Success();
}

Result<void> World::RecordPlacedNetPart(LevelNetRoster& roster, PlacedNetActor& owner,
                                        ObjectHandle component, bool root) noexcept {
    auto type = objects_.AcquireType(Access(), component);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    ComponentRecord& record = *FindComponentRecord(component);
    PlacedNetPart part;
    part.component = component;
    part.type = type.Value().Id();
    part.placedIndex = record.placedIndex;
    part.ownFields = record.netClass;
    auto read = With<Component>(
        component, [&](Component& value) noexcept { part.replicated = value.replicated_; });
    if (!read) {
        return read;
    }

    owner.componentTypes = HashCombine(owner.componentTypes, Hash<TypeId>{}(part.type));
    if (!part.replicated && !part.ownFields) {
        return Result<void>::Success();
    }

    if (part.replicated && !root) {
        // SceneComponent가 아니면 배치가 없다.
        (void)With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
            part.replicateTransform = value.replicateTransform_;
        });
    }

    if (auto pushed = roster.parts.TryPushBack(part); !pushed) {
        return pushed;
    }

    ++owner.partCount;
    record.netReceived = !hasAuthority_;
    return Result<void>::Success();
}

void World::ForgetPlacedNetActors(detail::ActorBatch& batch) noexcept {
    LevelRecord* level = FindLevelRecord(batch.level);
    if (!batch.inRoster || level == nullptr || !level->roster) {
        return;
    }

    // 줄이기만 하므로 실패하지 않는다.
    LevelNetRoster& roster = *level->roster;
    (void)roster.actors.TryRemoveAt(batch.firstRosterActor,
                                    roster.actors.Size() - batch.firstRosterActor);
    (void)roster.parts.TryRemoveAt(batch.firstRosterPart,
                                   roster.parts.Size() - batch.firstRosterPart);
    --roster.batches;
    batch.inRoster = false;
}

void World::AnnouncePlacedNetActors(const detail::ActorBatch& batch) noexcept {
    if (!batch.inRoster) {
        return;
    }

    for (const detail::BatchActor& actor : batch.actors) {
        if (ActorRecord* record = FindActorRecord(actor.handle);
            record != nullptr && record->netPlaced) {
            record->placementAnnounced = true;
        }
    }

    if (!hasAuthority_) {
        HoldPlacedNetActors(batch);
    }

    for (const detail::BatchActor& actor : batch.actors) {
        if (IsPlacedNetActor(actor.handle)) {
            NotifyActorObservers(ActorNotice{ActorNoticeKind::Placed, actor.handle, {}});
        }
    }
}

void World::HoldPlacedNetActors(const detail::ActorBatch& batch) noexcept {
    // 배치를 옮기는 권한이 바뀐 통지는 component의 가상 함수로 간다. 등록하기 전이라 World를 바꾸지
    // 않지만, 명단이 옮겨져도 되게 번호로 돈다.
    const auto roster = [&]() noexcept -> LevelNetRoster* {
        LevelRecord* level = FindLevelRecord(batch.level);
        return level != nullptr ? level->roster.Get() : nullptr;
    };
    for (usize index = batch.firstRosterActor;; ++index) {
        const LevelNetRoster* actors = roster();
        if (actors == nullptr || index >= actors->actors.Size()) {
            break;
        }

        const PlacedNetActor placed = actors->actors[index];
        if (placed.replicateTransform) {
            (void)SetActorMovedByServer(placed.actor, true);
        }
    }

    for (usize index = batch.firstRosterPart;; ++index) {
        const LevelNetRoster* parts = roster();
        if (parts == nullptr || index >= parts->parts.Size()) {
            break;
        }

        const PlacedNetPart part = parts->parts[index];
        if (part.replicateTransform) {
            (void)SetComponentMovedByServer(part.component, true);
        }
    }
}

void World::SortPlacedNetActors(LevelRecord& level) noexcept {
    if (!level.roster) {
        return;
    }

    algo::Sort(level.roster->actors.View(),
               [](const PlacedNetActor& left, const PlacedNetActor& right) noexcept {
                   return left.entity.high != right.entity.high
                              ? left.entity.high < right.entity.high
                              : left.entity.low < right.entity.low;
               });
}

PlacedNetActor* World::FindPlacedEntry(ObjectHandle level, const Guid& entity) noexcept {
    LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr || !record->roster) {
        return nullptr;
    }

    Array<PlacedNetActor>& actors = record->roster->actors;
    if (!record->adoptionFinished) {
        // 아직 늘어놓지 않았다.
        for (PlacedNetActor& actor : actors) {
            if (actor.entity == entity) {
                return &actor;
            }
        }

        return nullptr;
    }

    usize low = 0;
    usize high = actors.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const Guid& at = actors[middle].entity;
        if (at.high < entity.high || (at.high == entity.high && at.low < entity.low)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < actors.Size() && actors[low].entity == entity ? &actors[low] : nullptr;
}

Span<const PlacedNetActor> World::PlacedNetActors(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    return record != nullptr && record->roster ? record->roster->actors.View()
                                               : Span<const PlacedNetActor>();
}

Span<const PlacedNetPart> World::PlacedNetParts(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    return record != nullptr && record->roster ? record->roster->parts.View()
                                               : Span<const PlacedNetPart>();
}

Span<const Guid> World::RemovedNetActors(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    return record != nullptr && record->roster ? record->roster->removed.View()
                                               : Span<const Guid>();
}

LevelRosterState World::GetLevelRosterState(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    return record != nullptr && record->roster ? record->roster->state : LevelRosterState{};
}

const PlacedNetActor* World::FindPlacedNetActor(ObjectHandle level,
                                                const Guid& entity) const noexcept {
    // 찾기만 한다. 고칠 수 있는 것을 돌려주지 않는다.
    return const_cast<World*>(this)->FindPlacedEntry(level, entity);
}

bool World::IsPlacedNetActor(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr && record->netPlaced;
}

uint16 World::GetPlacedIndex(ObjectHandle component) const noexcept {
    const ComponentRecord* record = FindComponentRecord(component);
    return record != nullptr ? record->placedIndex : uint16{0};
}

ObjectHandle World::FindPlacedComponent(ObjectHandle actor, uint16 placedIndex) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr || placedIndex == 0) {
        return ObjectHandle{};
    }

    // 게임이 앞의 것을 빼지 않았으면 제자리에 있다.
    const Array<ObjectHandle>& components = record->components;
    const usize expected = placedIndex - 1u;
    if (expected < components.Size() && GetPlacedIndex(components[expected]) == placedIndex) {
        return components[expected];
    }

    for (const ObjectHandle component : components) {
        if (GetPlacedIndex(component) == placedIndex) {
            return component;
        }
    }

    return ObjectHandle{};
}

bool World::IsActorGoneOnClients(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr && record->goneOnClients;
}

bool World::TellsClientsOfDestroy(ObjectHandle actor) noexcept {
    return IsActorGoneOnClients(actor) || WantsActorReplication(actor);
}

void World::DropPlacedNetActor(const ActorRecord& record) noexcept {
    const LevelRecord* level = FindLevelRecord(record.level);
    // Level을 통째로 내리는 동안에는 명단을 읽는 쪽이 없다.
    if (!record.netPlaced || level == nullptr || level->pendingDestroy) {
        return;
    }

    if (PlacedNetActor* placed = FindPlacedEntry(record.level, record.entityId);
        placed != nullptr && placed->actor == record.handle) {
        placed->actor = ObjectHandle{};
    }
}

void World::NoteSavedNetActor(const ActorRecord& record, bool removed) noexcept {
    LevelRecord* level = FindLevelRecord(record.level);
    if (level == nullptr || !level->roster) {
        return;
    }

    if (record.netPlaced) {
        // 없어진 것은 명단에서 빈 자리로 보인다.
        if (PlacedNetActor* placed = FindPlacedEntry(record.level, record.entityId);
            placed != nullptr && !removed) {
            placed->restored = true;
        }

        return;
    }

    if (!removed) {
        return;
    }

    if (auto pushed = level->roster->removed.TryPushBack(record.entityId);
        !pushed && level->roster->state.error == ErrorCode::None) {
        level->roster->state.error = pushed.Error();
    }
}

uint32 World::RosterBatchCount(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    return record != nullptr && record->roster ? record->roster->batches : 0;
}

void World::NoteRosterPlacements(ObjectHandle level, uint32 batchesBefore, usize placements,
                                 ErrorCode error) noexcept {
    LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr || !record->roster) {
        return;
    }

    // Actor를 World에 넣은 뒤 hook이 실패한 배치는 명단에 있다. 배치마다 묶음 하나다.
    const usize added = record->roster->batches - batchesBefore;
    if (added >= placements) {
        return;
    }

    LevelRosterState& state = record->roster->state;
    state.failedPlacements += static_cast<uint32>(placements - added);
    if (state.error == ErrorCode::None) {
        state.error = error;
    }
}

// --- 재생성 ---

usize World::CountPlacedForRegeneration(Span<const ObjectHandle> actors,
                                        Span<const ObjectHandle> components) const noexcept {
    usize count = components.Size();
    for (const ObjectHandle actor : actors) {
        count += FindActorRecord(actor)->components.Size();
    }

    return count;
}

void World::KeepPlacedForRegeneration(ObjectHandle component) noexcept {
    // 자리는 끝내기 전에 잡았다.
    if (const uint16 placedIndex = GetPlacedIndex(component); placedIndex != 0) {
        (void)regenerationPlaced_.TryPushBack(RegeneratedPlacement{component, placedIndex});
    }
}

void World::RemapPlacedComponents(ActorRegenerationRemap remap, void* user) noexcept {
    for (const RegeneratedPlacement& entry : regenerationPlaced_) {
        ObjectHandle moved = entry.component;
        (void)RemapRegenerationHandle(moved, remap, user);
        if (ComponentRecord* record = FindComponentRecord(moved); record != nullptr) {
            record->placedIndex = entry.placedIndex;
        }
    }

    for (LevelRecord& level : levels_) {
        if (!level.roster || regenerationPlaced_.IsEmpty()) {
            continue;
        }

        for (PlacedNetPart& part : level.roster->parts) {
            const ObjectHandle old = part.component;
            (void)RemapRegenerationHandle(part.component, remap, user);
            if (part.component == old && IsEndedForRegeneration(old)) {
                part.component = ObjectHandle{};
            }
        }
    }

    regenerationPlaced_.Clear();
}

// --- 레벨 다시 올리기 ---

Result<void> World::AddLevelReloader(LevelReloader reloader, void* owner) noexcept {
    if (reloader == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (askingReloaders_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (const LevelReloaderEntry& entry : levelReloaders_) {
        if (entry.reloader == reloader && entry.owner == owner) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return levelReloaders_.TryPushBack(LevelReloaderEntry{reloader, owner});
}

Result<void> World::RemoveLevelReloader(LevelReloader reloader, void* owner) noexcept {
    if (askingReloaders_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (usize index = 0; index < levelReloaders_.Size(); ++index) {
        const LevelReloaderEntry& entry = levelReloaders_[index];
        if (reloader != nullptr && entry.reloader == reloader && entry.owner == owner) {
            return levelReloaders_.TryRemoveAt(index);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> World::RequestLevelReload(ObjectHandle level) noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (record->pendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    if (askingReloaders_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    askingReloaders_ = true;
    bool taken = false;
    for (usize index = 0; index < levelReloaders_.Size() && !taken; ++index) {
        const LevelReloaderEntry& entry = levelReloaders_[index];
        taken = entry.reloader(entry.owner, *this, level);
    }

    askingReloaders_ = false;
    return taken ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
