#include "WorldInternal.h"

#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <World/WorldSaveSource.h>

// 레벨에 놓인 Actor의 명단이다(Docs/Design/EngineRuntime 44.16절, 게임 네트워킹 6.50절).
namespace rocks {

namespace world_placed_net_actors {

constexpr StringView LevelNetKeyDomain = "Rocks.World.LevelNetKey.v1";

// 0은 값이 없다는 뜻이다.
uint32 FoldLayout(uint64 types) noexcept {
    const auto folded = static_cast<uint32>(types ^ types >> 32);
    return folded != 0 ? folded : 1;
}

} // namespace world_placed_net_actors

void World::SetKeepsPlacedNetActors(bool keeps) noexcept {
    keepsPlacedNetActors_ = keeps;
}

Guid World::GetLevelNetKey(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr || !record->hasNetKey ||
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
    const LevelRecord* level = FindLevelRecord(batch.level);
    if (!batch.fromLevel || batch.received || level == nullptr || level->adoptionFinished) {
        return false;
    }

    // 배치를 펼친 묶음은 본문을 따른다. 편입 도중에 설정이 바뀌어도 일부만 든 명단이 생기지 않는다.
    if (!batch.levelBody) {
        return static_cast<bool>(level->roster);
    }

    return RunsGameplayHooks() && (!hasAuthority_ || keepsPlacedNetActors_) &&
           GetLevelNetKey(batch.level) != Guid{};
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
    ++placedRevision_;
    batch.inRoster = true;
    batch.firstRosterActor = roster.actors.Size();
    batch.firstRosterPart = roster.parts.Size();
    batch.firstDormantActor = roster.dormant.Size();
    batch.firstDormantPart = roster.dormantParts.Size();
    ++roster.batches;
    roster.state.skippedObjects += batch.skippedObjects;
    for (const detail::BatchActor& actor : batch.actors) {
        ActorReplication settings;
        auto read = With<Actor>(actor.handle,
                                [&](Actor& value) noexcept { settings = value.replication_; });
        auto type = objects_.AcquireType(Access(), actor.handle);
        if (!read || !type) {
            return Result<void>::Failure(read ? type.Error() : read.Error());
        }

        if (auto noted = NotePlacedLayouts(batch, actor); !noted) {
            return noted;
        }

        const bool listed = settings.enabled;
        // 끈 채 놓인 것은 대부분 복제할 것이 없다. 건너뛴 것이 있으면 배치 번호가 상대와 어긋날 수
        // 있으므로 켤 때 견줄 수 있게 남긴다.
        bool keeps = listed || actor.hasNull;
        for (usize index = 0; !keeps && index < actor.componentCount; ++index) {
            const ObjectHandle component = batch.components[actor.firstComponent + index].handle;
            keeps = FindComponentRecord(component)->netClass;
        }

        if (!keeps) {
            continue;
        }

        Array<PlacedNetActor>& entries = listed ? roster.actors : roster.dormant;
        Array<PlacedNetPart>& parts = listed ? roster.parts : roster.dormantParts;
        PlacedNetActor placed;
        placed.actor = actor.handle;
        placed.entity = actor.entityId;
        placed.type = type.Value().Id();
        placed.firstPart = static_cast<uint32>(parts.Size());
        placed.componentCount = static_cast<uint32>(actor.componentCount);
        placed.replicateTransform = settings.replicateTransform;
        for (usize index = 0; index < actor.componentCount; ++index) {
            const ObjectHandle component = batch.components[actor.firstComponent + index].handle;
            if (auto added =
                    RecordPlacedNetPart(parts, placed, component, component == actor.root, listed);
                !added) {
                return added;
            }
        }

        if (auto pushed = entries.TryPushBack(placed); !pushed) {
            return pushed;
        }

        if (!listed) {
            continue;
        }

        ActorRecord& record = *FindActorRecord(actor.handle);
        record.netPlaced = true;
        record.rosterIndex = static_cast<uint32>(roster.actors.Size() - 1);
        // 서버가 정한 것이다. hook이 권한을 물으면 처음부터 없다.
        record.netReceived = !hasAuthority_;
    }

    return Result<void>::Success();
}

Result<void> World::NotePlacedLayouts(const detail::ActorBatch& batch,
                                      const detail::BatchActor& actor) noexcept {
    uint64 types = 0;
    for (usize index = 0; index < actor.componentCount; ++index) {
        const ObjectHandle component = batch.components[actor.firstComponent + index].handle;
        auto type = objects_.AcquireType(Access(), component);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        types = HashCombine(types, Hash<TypeId>{}(type.Value().Id()));
        FindComponentRecord(component)->placedLayout = world_placed_net_actors::FoldLayout(types);
    }

    return Result<void>::Success();
}

Result<void> World::RecordPlacedNetPart(Array<PlacedNetPart>& parts, PlacedNetActor& owner,
                                        ObjectHandle component, bool root, bool listed) noexcept {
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

    if (!root) {
        // 자기 필드만 있는 것도 배치를 보낸다. SceneComponent가 아니면 배치가 없다.
        (void)With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
            part.replicateTransform = value.replicateTransform_;
        });
    }

    if (auto pushed = parts.TryPushBack(part); !pushed) {
        return pushed;
    }

    ++owner.partCount;
    record.netReceived = record.netReceived || (listed && !hasAuthority_);
    return Result<void>::Success();
}

void World::ForgetPlacedNetActors(detail::ActorBatch& batch) noexcept {
    LevelRecord* level = FindLevelRecord(batch.level);
    if (!batch.inRoster || level == nullptr || !level->roster) {
        return;
    }

    ++placedRevision_;
    // 줄이기만 하므로 실패하지 않는다.
    LevelNetRoster& roster = *level->roster;
    (void)roster.actors.TryRemoveAt(batch.firstRosterActor,
                                    roster.actors.Size() - batch.firstRosterActor);
    (void)roster.parts.TryRemoveAt(batch.firstRosterPart,
                                   roster.parts.Size() - batch.firstRosterPart);
    (void)roster.dormant.TryRemoveAt(batch.firstDormantActor,
                                     roster.dormant.Size() - batch.firstDormantActor);
    (void)roster.dormantParts.TryRemoveAt(batch.firstDormantPart,
                                          roster.dormantParts.Size() - batch.firstDormantPart);
    --roster.batches;
    roster.state.skippedObjects -= batch.skippedObjects;
    batch.inRoster = false;
}

void World::AnnouncePlacedNetActors(const detail::ActorBatch& batch) noexcept {
    const LevelRecord* level = FindLevelRecord(batch.level);
    if (!batch.inRoster || level == nullptr || level->pendingDestroy) {
        return;
    }

    // 레벨 listener에 아직 알리지 않은 Level이다. 받은 쪽이 여기서 없애면 listener는 온 적도 간
    // 적도 모른다. 레벨 listener 안과 같이 Level을 넣고 없애지 못한다(Busy).
    const bool outer = notifyingLevels_;
    notifyingLevels_ = true;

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

    notifyingLevels_ = outer;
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

    const auto before = [](const PlacedNetActor& left, const PlacedNetActor& right) noexcept {
        return left.entity.high != right.entity.high ? left.entity.high < right.entity.high
                                                     : left.entity.low < right.entity.low;
    };
    algo::Sort(level.roster->actors.View(), before);
    algo::Sort(level.roster->dormant.View(), before);
    const Array<PlacedNetActor>& actors = level.roster->actors;
    for (usize index = 0; index < actors.Size(); ++index) {
        if (ActorRecord* record = FindActorRecord(actors[index].actor); record != nullptr) {
            record->rosterIndex = static_cast<uint32>(index);
        }
    }
}

PlacedNetActor* World::PlacedEntryOf(const ActorRecord& record) noexcept {
    LevelRecord* level = record.netPlaced ? FindLevelRecord(record.level) : nullptr;
    if (level == nullptr || !level->roster || record.rosterIndex >= level->roster->actors.Size()) {
        return nullptr;
    }

    PlacedNetActor& placed = level->roster->actors[record.rosterIndex];
    return placed.actor == record.handle ? &placed : nullptr;
}

void World::TakePlacedNetActor(ActorRecord& record, const Guid& entity) noexcept {
    record.netPlaced = true;
    PlacedNetActor* placed = FindPlacedEntry(record.level, entity);
    if (placed == nullptr) {
        return;
    }

    placed->actor = record.handle;
    placed->keptOnClients = false;
    record.rosterIndex =
        static_cast<uint32>(placed - FindLevelRecord(record.level)->roster->actors.Data());
}

void World::NotePlacedNetActorEnding(const ActorRecord& record) noexcept {
    PlacedNetActor* placed = PlacedEntryOf(record);
    if (placed == nullptr || record.goneOnClients) {
        return;
    }

    // World 밖에서 이미 파괴된 객체는 읽지 못한다. 켜져 있던 것으로 본다.
    auto enabled = With<Actor>(record.handle,
                               [](Actor& value) noexcept { return value.replication_.enabled; });
    if (record.netStopped || record.netRefused || (enabled && !enabled.Value())) {
        placed->keptOnClients = true;
    }
}

PlacedNetActor* World::FindPlacedEntry(ObjectHandle level, const Guid& entity) noexcept {
    LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr || !record->roster) {
        return nullptr;
    }

    return FindNetEntry(record->roster->actors, entity, record->adoptionFinished);
}

PlacedNetActor* World::FindNetEntry(Array<PlacedNetActor>& actors, const Guid& entity,
                                    bool sorted) noexcept {
    if (!sorted) {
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

bool World::IsLevelAdoptionFinished(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    return record != nullptr && record->adoptionFinished && !record->pendingDestroy;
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

bool World::IsActorPlacedInNetLevel(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    const LevelRecord* level =
        record != nullptr && record->fromLevel ? FindLevelRecord(record->level) : nullptr;
    return level != nullptr && level->roster;
}

const PlacedNetActor* World::FindSavedNetActor(ObjectHandle actor) const noexcept {
    if (!IsActorPlacedInNetLevel(actor)) {
        return nullptr;
    }

    // 찾기만 한다. 고칠 수 있는 것을 돌려주지 않는다.
    auto& self = *const_cast<World*>(this);
    const ActorRecord& record = *FindActorRecord(actor);
    if (const PlacedNetActor* placed = self.FindPlacedEntry(record.level, record.entityId)) {
        return placed;
    }

    LevelRecord& level = *self.FindLevelRecord(record.level);
    return FindNetEntry(level.roster->dormant, record.entityId, level.adoptionFinished);
}

Span<const PlacedNetPart> World::SavedNetParts(ObjectHandle actor) const noexcept {
    const PlacedNetActor* saved = FindSavedNetActor(actor);
    if (saved == nullptr) {
        const ActorRecord* record = FindActorRecord(actor);
        return record != nullptr && record->prefab ? record->prefab->parts.View()
                                                   : Span<const PlacedNetPart>();
    }

    const LevelNetRoster& roster = *FindLevelRecord(FindActorRecord(actor)->level)->roster;
    const auto* listed = roster.actors.Data();
    const bool isListed = saved >= listed && saved < listed + roster.actors.Size();
    const Array<PlacedNetPart>& parts = isListed ? roster.parts : roster.dormantParts;
    return parts.View().Slice(saved->firstPart, saved->partCount);
}

uint16 World::GetPlacedIndex(ObjectHandle component) const noexcept {
    const ComponentRecord* record = FindComponentRecord(component);
    return record != nullptr ? record->placedIndex : uint16{0};
}

uint32 World::GetPlacedLayout(ObjectHandle component) const noexcept {
    const ComponentRecord* record = FindComponentRecord(component);
    return record != nullptr ? record->placedLayout : 0;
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
    if (PlacedNetActor* placed = PlacedEntryOf(record); placed != nullptr) {
        placed->actor = ObjectHandle{};
    }
}

void World::NoteSavedNetActor(const ActorRecord& record,
                              const SavedActorArrival& arrival) noexcept {
    LevelRecord* level = FindLevelRecord(record.level);
    if (level == nullptr || !level->roster) {
        return;
    }

    if (PlacedNetActor* placed = PlacedEntryOf(record); placed != nullptr) {
        // 없어진 것은 명단에서 빈 자리로 보인다.
        placed->restored = arrival.restored && !arrival.removed;
        placed->keptOnClients = arrival.removed && !arrival.replicated;
        return;
    }

    if (!arrival.removed || !arrival.replicated) {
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
        RegeneratedPlacement kept;
        kept.component = component;
        kept.placedIndex = placedIndex;
        kept.placedLayout = GetPlacedLayout(component);
        kept.received = IsComponentReceived(component);
        // SceneComponent가 아니면 배치가 없다.
        (void)With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
            kept.movedByServer = value.partMovedByServer_;
        });
        (void)regenerationPlaced_.TryPushBack(kept);
    }
}

void World::RemapPlacedComponents(ActorRegenerationRemap remap, void* user) noexcept {
    ++placedRevision_;
    for (const RegeneratedPlacement& entry : regenerationPlaced_) {
        ObjectHandle moved = entry.component;
        (void)RemapRegenerationHandle(moved, remap, user);
        ComponentRecord* record = FindComponentRecord(moved);
        if (record == nullptr) {
            continue;
        }

        record->placedIndex = entry.placedIndex;
        record->placedLayout = entry.placedLayout;
        record->netReceived = record->netReceived || entry.received;
        if (entry.movedByServer) {
            // 받는 Actor가 아니게 됐거나 SceneComponent가 아니면 받을 배치가 없다.
            (void)SetComponentMovedByServer(moved, true);
        }
    }

    const auto move = [&](Array<PlacedNetPart>& parts) noexcept {
        for (PlacedNetPart& part : parts) {
            const ObjectHandle old = part.component;
            (void)RemapRegenerationHandle(part.component, remap, user);
            if (part.component == old && IsEndedForRegeneration(old)) {
                part.component = ObjectHandle{};
            }
        }
    };
    for (LevelRecord& level : levels_) {
        if (level.roster && !regenerationPlaced_.IsEmpty()) {
            move(level.roster->parts);
            move(level.roster->dormantParts);
        }
    }

    if (!regenerationPlaced_.IsEmpty()) {
        for (ActorRecord& record : actors_) {
            if (record.prefab) {
                move(record.prefab->parts);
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
