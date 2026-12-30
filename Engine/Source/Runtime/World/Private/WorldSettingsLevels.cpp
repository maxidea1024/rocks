#include "WorldInternal.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Text/String.h>
#include <Object/ConstructionContext.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldLog.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <stdio.h>

// Level마다 하나 있는 WorldSettings의 World 규칙이다(Docs/Design/WorldSettings 2장): 유효 것 찾기,
// 주 Level 예약, 편집 수리, 바뀜 알림, persistent·편집 새 Level의 spawn.
namespace rocks {

ObjectHandle World::LiveWorldSettings(ObjectHandle actor) const noexcept {
    if (actor.IsNull()) {
        return {};
    }

    const ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr || record->state == ActorState::PendingDestroy) {
        return {};
    }

    return actor;
}

ObjectHandle World::WorldSettingsActor() const noexcept {
    // 예약한 Level은 장부 밖이라 레코드가 없다 — 그 Level root를 쥔 호출자가 살려 둔다.
    if (!reservedWorldSettings_.IsNull()) {
        return reservedWorldSettings_;
    }

    if (!mainLevel_.IsNull()) {
        if (const LevelRecord* main = FindLevelRecord(mainLevel_); main != nullptr) {
            if (const ObjectHandle live = LiveWorldSettings(main->worldSettings); !live.IsNull()) {
                return live;
            }
        }
    }

    if (const LevelRecord* persistent = FindLevelRecord(persistentLevel_); persistent != nullptr) {
        return LiveWorldSettings(persistent->worldSettings);
    }

    return {};
}

bool World::IsWorldSettingsClass(TypeRegistry& types, TypeId type) noexcept {
    if (type == TypeId{}) {
        return false;
    }

    auto derived = types.IsA(type, ObjectTypeIdOf<WorldSettings>());
    auto lease = types.Acquire(type);
    return derived && derived.Value() && lease &&
           !HasFlag(lease.Value().Schema().flags, TypeFlags::Abstract) &&
           lease.Value().Ops().construct != nullptr;
}

Result<ObjectHandle> World::AddNewLevelWorldSettings(ObjectRegistry& registry,
                                                     const ObjectAccessContext& access,
                                                     ObjectHandle level,
                                                     TypeId worldSettingsType) noexcept {
    using Out = Result<ObjectHandle>;
    const TypeId type =
        worldSettingsType != TypeId{} ? worldSettingsType : ObjectTypeIdOf<WorldSettings>();
    if (!IsWorldSettingsClass(registry.Types(), type)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    ObjectAccessScope scope(access);
    // 편입 전 Level이어야 하고 WorldSettings 형 Actor가 없어야 한다.
    Array<ObjectHandle> listed(registry.ObjectAllocator());
    {
        auto borrowed = registry.Resolve<Level>(access, level);
        if (!borrowed) {
            return Out::Failure(borrowed.Error() == ErrorCode::TypeMismatch
                                    ? ErrorCode::InvalidArgument
                                    : borrowed.Error());
        }

        auto owner = borrowed.Value().Get();
        if (!owner) {
            return Out::Failure(owner.Error());
        }

        if (owner.Value()->world_ != nullptr) {
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        if (auto copied = listed.TryAppend(owner.Value()->Actors()); !copied) {
            return Out::Failure(copied.Error());
        }
    }

    for (const ObjectHandle actor : listed) {
        if (actor.IsNull()) {
            continue;
        }

        auto lease = registry.AcquireType(access, actor);
        if (!lease) {
            return Out::Failure(lease.Error());
        }

        if (lease.Value().IsA(ObjectTypeIdOf<WorldSettings>())) {
            return Out::Failure(ErrorCode::AlreadyExists);
        }
    }

    // Actor와 선언 subobject를 한 생성 문맥으로 만든다(수리·spawn과 같은 꼴).
    RootRef<Object> fresh;
    {
        ConstructionContext transaction(registry, access);
        auto pending = transaction.Create<Actor>(type);
        if (!pending) {
            return Out::Failure(pending.Error());
        }

        ObjectHandle subobjects[MaxClassSubobjects];
        auto made = transaction.CreateDeclaredSubobjects(
            pending.Value(), Span<ObjectHandle>(subobjects, MaxClassSubobjects));
        if (!made) {
            return Out::Failure(made.Error());
        }

        auto committed = transaction.Commit();
        if (!committed) {
            return Out::Failure(committed.Error());
        }

        fresh = Move(committed.Value());
    }

    auto issued = TryNewGuid();
    if (!issued) {
        return Out::Failure(issued.Error());
    }

    {
        auto borrowed = registry.Resolve<Actor>(access, fresh.Handle());
        if (!borrowed) {
            return Out::Failure(borrowed.Error());
        }

        auto actor = borrowed.Value().Get();
        if (!actor) {
            return Out::Failure(actor.Error());
        }

        actor.Value()->entityGuid_ = issued.Value();
#if ROCKS_WITH_EDITOR_DATA
        if (auto labeled = actor.Value()->SetLabel("WorldSettings"); !labeled) {
            return Out::Failure(labeled.Error());
        }
#endif
    }

    auto borrowed = registry.Resolve<Level>(access, level);
    if (!borrowed) {
        return Out::Failure(borrowed.Error());
    }

    auto owner = borrowed.Value().Get();
    if (!owner) {
        return Out::Failure(owner.Error());
    }

    if (auto inserted =
            registry.InsertReferenceAt(access, level, owner.Value()->actors_, 0, fresh.Handle());
        !inserted) {
        return Out::Failure(inserted.Error());
    }

    return Out::Success(fresh.Handle());
}

ObjectHandle World::LevelWorldSettings(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    return record != nullptr ? LiveWorldSettings(record->worldSettings) : ObjectHandle{};
}

bool World::IsProtectedWorldSettings(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    // 생성 중(FinishSpawning 전·중)의 파괴는 생성 되돌리기다 — 막지 않는다.
    if (record == nullptr || record->state == ActorState::Constructed || record->finishing) {
        return false;
    }

    const LevelRecord* level = FindLevelRecord(record->level);
    return level != nullptr && !level->pendingDestroy && level->worldSettings == actor;
}

Result<World::ListedWorldSettings> World::FindListedWorldSettings(ObjectHandle level) noexcept {
    Array<ObjectHandle> listed(allocator_);
    auto copied =
        With<Level>(level, [&](Level& value) noexcept { return listed.TryAppend(value.Actors()); });
    if (!copied) {
        return Result<ListedWorldSettings>::Failure(copied.Error());
    }

    ListedWorldSettings found;
    for (usize index = 0; index < listed.Size(); ++index) {
        const ObjectHandle actor = listed[index];
        if (actor.IsNull()) {
            continue;
        }

        auto typed = With<WorldSettings>(actor, [](WorldSettings&) noexcept {});
        if (!typed) {
            if (typed.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            return Result<ListedWorldSettings>::Failure(typed.Error());
        }

        if (found.count++ == 0) {
            found.first = actor;
            found.firstIndex = static_cast<uint32>(index);
        }
    }

    return Result<ListedWorldSettings>::Success(found);
}

Result<ObjectHandle> World::SpawnLevelWorldSettings(ObjectHandle level, bool front) noexcept {
    SpawnParams params;
    params.level = level;
    ActorPlacement placement;
    placement.spawnedList = false;
    placement.origin = ObjectOrigin::Default;
    placement.insert = true;
    placement.insertAt = 0;
    auto spawned = SpawnActorPlaced(worldSettingsType_, params, front ? &placement : nullptr);
    if (!spawned) {
        return spawned;
    }

#if ROCKS_WITH_EDITOR_DATA
    auto labeled = With<Actor>(
        spawned.Value(), [](Actor& actor) noexcept { return actor.SetLabel("WorldSettings"); });
    if (!labeled) {
        (void)DestroyActorFor(spawned.Value(), EndPlayReason::Destroyed);
        return Result<ObjectHandle>::Failure(labeled.Error());
    }
#endif

    if (auto finished = FinishSpawning(spawned.Value()); !finished) {
        return Result<ObjectHandle>::Failure(finished.Error());
    }

    LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::StaleHandle);
    }

    record->worldSettings = spawned.Value();
    return spawned;
}

Result<void> World::ReserveMainLevel(ObjectHandle committedLevel) noexcept {
    if (!CanMutate()) {
        return Result<void>::Failure(state_ == WorldState::Created ? ErrorCode::InvalidArgument
                                                                   : ErrorCode::ShuttingDown);
    }

    ObjectAccessScope scope(Access());
    auto unadopted =
        With<Level>(committedLevel, [](Level& value) noexcept { return value.world_ == nullptr; });
    if (!unadopted || !unadopted.Value() || FindLevelRecord(committedLevel) != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!mainLevel_.IsNull() || !reservedLevel_.IsNull()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto listed = FindListedWorldSettings(committedLevel);
    if (!listed) {
        return Result<void>::Failure(listed.Error());
    }

    if (listed.Value().count != 1) {
        LogContextScope context("World", Name());
        Log::Error(
            LogWorld,
            "Cannot reserve a main level that has {Count} WorldSettings actors; a main level "
            "needs exactly one",
            listed.Value().count);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    reservedLevel_ = committedLevel;
    reservedWorldSettings_ = listed.Value().first;
    NotifyWorldSettingsIfChanged();
    return Result<void>::Success();
}

void World::ReleaseMainLevelReservation() noexcept {
    if (reservedLevel_.IsNull()) {
        return;
    }

    reservedLevel_ = {};
    reservedWorldSettings_ = {};
    NotifyWorldSettingsIfChanged();
}

Result<void> World::AddWorldSettingsListener(WorldSettingsListener listener, void* owner) noexcept {
    if (listener == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (notifyingWorldSettings_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (const WorldSettingsListenerEntry& entry : worldSettingsListeners_) {
        if (entry.listener == listener && entry.owner == owner) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    WorldSettingsListenerEntry entry;
    entry.listener = listener;
    entry.owner = owner;
    return worldSettingsListeners_.TryPushBack(entry)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::OutOfMemory);
}

Result<void> World::RemoveWorldSettingsListener(WorldSettingsListener listener,
                                                void* owner) noexcept {
    if (notifyingWorldSettings_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (usize index = 0; index < worldSettingsListeners_.Size(); ++index) {
        const WorldSettingsListenerEntry& entry = worldSettingsListeners_[index];
        if (entry.listener == listener && entry.owner == owner) {
            (void)worldSettingsListeners_.TryRemoveAt(index);
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

void World::NotifyWorldSettingsIfChanged() noexcept {
    // 알리는 중에 또 바뀌면 기록하지 않고 돌아간다 — 바깥 알림이 끝난 뒤 마지막으로 알린 것과
    // 다시 비교해 한 번 더 알린다(2.7절).
    if (notifyingWorldSettings_) {
        return;
    }

    const ObjectHandle current = WorldSettingsActor();
    if (current == notifiedWorldSettings_) {
        return;
    }

    const ObjectHandle previous = notifiedWorldSettings_;
    notifiedWorldSettings_ = current;
    // listener가 새 값을 보도록 알리기 전에 다시 읽는다(3.4.2절 1항 — 정리 중에도 읽는다).
    RefreshWorldSettingsValues();
    // 전체 정리 중에는 알리지 않는다(2.7절 — 모든 Actor가 함께 정리된다).
    if (state_ == WorldState::EndingPlay || state_ == WorldState::TearingDown) {
        return;
    }

    // listener는 hook이다 — 그 안의 Shutdown·EndPlay·AdoptLevel·Settle은 Busy다(편입·재생성 도중
    // 불리는 자리를 지킨다).
    notifyingWorldSettings_ = true;
    {
        HookScope hooks(*this);
        for (const WorldSettingsListenerEntry& entry : worldSettingsListeners_) {
            entry.listener(entry.owner, *this, previous, current);
        }
    }

    notifyingWorldSettings_ = false;
    NotifyWorldSettingsIfChanged();
}

Result<LevelWorldSettingsRepair>
World::RepairLevelWorldSettings(ObjectHandle committedLevel,
                                const WorldCreationPermit& permit) noexcept {
    if (kind_ != WorldKind::Editor) {
        return Result<LevelWorldSettingsRepair>::Failure(ErrorCode::InvalidArgument);
    }

    if (permit.world_ != this) {
        return Result<LevelWorldSettingsRepair>::Failure(ErrorCode::WrongContext);
    }

    if (!CanMutate()) {
        return Result<LevelWorldSettingsRepair>::Failure(
            state_ == WorldState::Created ? ErrorCode::InvalidArgument : ErrorCode::ShuttingDown);
    }

    ObjectAccessScope scope(Access());
    String levelName(allocator_);
    auto unadopted = With<Level>(committedLevel, [&](Level& value) noexcept -> Result<bool> {
        if (auto named = levelName.TryAssign(value.Name()); !named) {
            return Result<bool>::Failure(named.Error());
        }

        return Result<bool>::Success(value.world_ == nullptr);
    });
    if (!unadopted && unadopted.Error() == ErrorCode::OutOfMemory) {
        return Result<LevelWorldSettingsRepair>::Failure(ErrorCode::OutOfMemory);
    }

    // Level이 아닌 객체·다른 registry handle·이미 편입한 Level이다.
    if (!unadopted || !unadopted.Value() || FindLevelRecord(committedLevel) != nullptr) {
        return Result<LevelWorldSettingsRepair>::Failure(ErrorCode::InvalidArgument);
    }

    // 지금 actors에서 WorldSettings 형을 모두 모은다(순서대로).
    Array<ObjectHandle> listed(allocator_);
    auto copied = With<Level>(
        committedLevel, [&](Level& value) noexcept { return listed.TryAppend(value.Actors()); });
    if (!copied) {
        return Result<LevelWorldSettingsRepair>::Failure(copied.Error());
    }

    Array<ObjectHandle> found(allocator_);
    for (const ObjectHandle actor : listed) {
        if (actor.IsNull()) {
            continue;
        }

        auto typed = With<WorldSettings>(actor, [](WorldSettings&) noexcept {});
        if (typed) {
            if (auto pushed = found.TryPushBack(actor); !pushed) {
                return Result<LevelWorldSettingsRepair>::Failure(pushed.Error());
            }
        } else if (typed.Error() != ErrorCode::TypeMismatch) {
            return Result<LevelWorldSettingsRepair>::Failure(typed.Error());
        }
    }

    LevelWorldSettingsRepair report;
    const ObjectHandle kept = found.IsEmpty() ? ObjectHandle{} : found[0];
    TypeId keptType{};
    String keptTypeName(allocator_);
    if (!kept.IsNull()) {
        auto lease = objects_.AcquireType(Access(), kept);
        if (!lease) {
            return Result<LevelWorldSettingsRepair>::Failure(lease.Error());
        }

        keptType = lease.Value().Id();
        if (auto named = keptTypeName.TryAssign(lease.Value().Name()); !named) {
            return Result<LevelWorldSettingsRepair>::Failure(named.Error());
        }
    }

    // 새 객체가 필요하면(없음·클래스 다름) 먼저 만든다 — 실패하면 level을 바꾸지 않고 끝난다.
    const bool needsNew = kept.IsNull() || keptType != worldSettingsType_;
    RootRef<Object> fresh;
    uint32 droppedFields = 0;
    if (needsNew) {
        auto context = permit.CreateContext(allocator_);
        if (!context) {
            return Result<LevelWorldSettingsRepair>::Failure(context.Error());
        }

        ConstructionContext& transaction = *context.Value();
        auto pending = transaction.Create<Actor>(worldSettingsType_);
        if (!pending) {
            return Result<LevelWorldSettingsRepair>::Failure(pending.Error());
        }

        ObjectHandle subobjects[MaxClassSubobjects];
        auto made = transaction.CreateDeclaredSubobjects(
            pending.Value(), Span<ObjectHandle>(subobjects, MaxClassSubobjects));
        if (!made) {
            return Result<LevelWorldSettingsRepair>::Failure(made.Error());
        }

        // Level이 클러스터 루트면(편입 전 JoinLevelCluster — LevelPackage 6.9절) 같이 넣는다.
        auto clustered = objects_.InspectClusterMembership(Access(), committedLevel);
        if (clustered && clustered.Value()) {
            if (auto joined = transaction.JoinCluster(pending.Value(), committedLevel); !joined) {
                return Result<LevelWorldSettingsRepair>::Failure(joined.Error());
            }

            for (usize index = 0; index < made.Value(); ++index) {
                if (auto joined = transaction.JoinCluster(subobjects[index], committedLevel);
                    !joined) {
                    return Result<LevelWorldSettingsRepair>::Failure(joined.Error());
                }
            }
        }

        auto committed = transaction.Commit();
        if (!committed) {
            return Result<LevelWorldSettingsRepair>::Failure(committed.Error());
        }

        fresh = Move(committed.Value());
        // 정체성: 없음이면 새 Entity Guid, 교체면 옛 것을 이어받는다(4.1절·2.5절 4).
        Guid entityGuid{};
#if ROCKS_WITH_EDITOR_DATA
        String label(allocator_);
#endif
        if (kept.IsNull()) {
            auto issued = TryNewGuid();
            if (!issued) {
                return Result<LevelWorldSettingsRepair>::Failure(issued.Error());
            }

            entityGuid = issued.Value();
#if ROCKS_WITH_EDITOR_DATA
            if (auto named = label.TryAssign("WorldSettings"); !named) {
                return Result<LevelWorldSettingsRepair>::Failure(named.Error());
            }
#endif
        } else {
            auto old = With<Actor>(kept, [&](Actor& value) noexcept -> Result<Guid> {
#if ROCKS_WITH_EDITOR_DATA
                if (auto named = label.TryAssign(value.Label()); !named) {
                    return Result<Guid>::Failure(named.Error());
                }
#endif
                return Result<Guid>::Success(value.entityGuid_);
            });
            if (!old) {
                return Result<LevelWorldSettingsRepair>::Failure(old.Error());
            }

            entityGuid = old.Value();
        }

        auto identified = With<Actor>(fresh.Handle(), [&](Actor& value) noexcept -> Result<void> {
            value.entityGuid_ = entityGuid;
#if ROCKS_WITH_EDITOR_DATA
            return value.SetLabel(label.View());
#else
            return Result<void>::Success();
#endif
        });
        if (!identified) {
            return Result<LevelWorldSettingsRepair>::Failure(identified.Error());
        }

        if (!kept.IsNull()) {
            // 값 옮기기(2.5절 4): 재생성과 같은 규칙 — 기본값과 다른 엔진 필드를 FieldId·모양이
            // 같은 새 필드에 쓴다. 옮기지 못한 필드 수가 droppedFields다.
#if ROCKS_WITH_EDITOR_DATA
            Array<ActorRegenerationFields> fields(allocator_);
            uint32 unrecorded = 0;
            if (auto captured = detail::CaptureCarriedFields(objects_, Access(), kept, fields,
                                                             unrecorded, Name());
                !captured) {
                return Result<LevelWorldSettingsRepair>::Failure(captured.Error());
            }

            struct Swap {
                ObjectHandle from;
                ObjectHandle to;
            } swap{kept, fresh.Handle()};
            ActorRegenerationFieldOutcome outcome;
            detail::AssignCarriedFields(
                objects_, Access(), fields,
                +[](void* user, ObjectHandle old) noexcept {
                    const Swap& pair = *static_cast<const Swap*>(user);
                    return old == pair.from ? pair.to : old;
                },
                &swap, outcome, Name());
            droppedFields = unrecorded + outcome.dropped + outcome.lost;
#else
            // 편집 데이터 없는 빌드에는 편집 World의 레벨 열기가 없다.
            return Result<LevelWorldSettingsRepair>::Failure(ErrorCode::Unsupported);
#endif
        }
    }

    // 뺄 것의 표시 이름을 미리 모은다(Warning — 편집 데이터가 없으면 slot 번호).
    Array<String> removedNames(allocator_);
    for (usize index = 1; index < found.Size(); ++index) {
        String name(allocator_);
#if ROCKS_WITH_EDITOR_DATA
        auto labeled = With<Actor>(
            found[index], [&](Actor& value) noexcept { return name.TryAssign(value.Label()); });
        if (!labeled) {
            return Result<LevelWorldSettingsRepair>::Failure(labeled.Error());
        }
#endif
        if (name.IsEmpty()) {
            char slot[24] = {};
            (void)snprintf(slot, sizeof(slot), "#%u", static_cast<unsigned>(found[index].slot));
            if (auto named = name.TryAssign(StringView(slot)); !named) {
                return Result<LevelWorldSettingsRepair>::Failure(named.Error());
            }
        }

        if (auto pushed = removedNames.TryPushBack(Move(name)); !pushed) {
            return Result<LevelWorldSettingsRepair>::Failure(pushed.Error());
        }
    }

    String freshTypeName(allocator_);
    if (needsNew && !kept.IsNull()) {
        auto lease = objects_.AcquireType(Access(), fresh.Handle());
        if (!lease) {
            return Result<LevelWorldSettingsRepair>::Failure(lease.Error());
        }

        if (auto named = freshTypeName.TryAssign(lease.Value().Name()); !named) {
            return Result<LevelWorldSettingsRepair>::Failure(named.Error());
        }
    }

    usize keptIndex = 0;
    for (usize index = 0; index < listed.Size(); ++index) {
        if (listed[index] == kept) {
            keptIndex = index;
            break;
        }
    }

    // 새 객체는 먼저 0번에 끼운다 — 배열을 늘리는 유일한 변경이라 할당이 실패할 수 있고, 실패하면
    // level은 그대로다(새 객체는 root를 놓아 회수된다).
    if (needsNew) {
        auto inserted = With<Level>(committedLevel, [&](Level& value) noexcept {
            return objects_.InsertReferenceAt(Access(), committedLevel, value.actors_, 0,
                                              fresh.Handle());
        });
        if (!inserted) {
            return Result<LevelWorldSettingsRepair>::Failure(inserted.Error());
        }
    }

    // 여기부터는 줄이기만 한다(제거는 용량을 줄이지 않으므로 앞으로 옮기기의 다시 끼우기도 할당하지
    // 않는다). 관찰자 없는 World registry에서 실패하면 장부 밖 그래프가 어긋난 것이다 — Fatal로
    // 막는다.
    auto rewritten = With<Level>(committedLevel, [&](Level& value) noexcept -> Result<void> {
        for (usize index = 1; index < found.Size(); ++index) {
            if (auto removed =
                    objects_.RemoveReference(Access(), committedLevel, value.actors_, found[index]);
                !removed) {
                return removed;
            }
        }

        if (kept.IsNull()) {
            return Result<void>::Success();
        }

        if (needsNew) {
            return objects_.RemoveReference(Access(), committedLevel, value.actors_, kept);
        }

        if (value.actors_[0] == kept) {
            return Result<void>::Success();
        }

        if (auto removed = objects_.RemoveReference(Access(), committedLevel, value.actors_, kept);
            !removed) {
            return removed;
        }

        return objects_.InsertReferenceAt(Access(), committedLevel, value.actors_, 0, kept);
    });
    if (!rewritten) {
        platform::Fatal("World could not rewrite the actor list of a level it was repairing");
    }

    fresh.Reset();
    report.removed = found.Size() > 1 ? static_cast<uint32>(found.Size() - 1) : 0;
    report.created = kept.IsNull();
    report.replacedClass = !kept.IsNull() && needsNew;
    report.movedToFront = !kept.IsNull() && !needsNew && keptIndex != 0;
    report.droppedFields = droppedFields;

    LogContextScope context("World", Name());
    if (report.created) {
        Log::Warning(
            LogWorld,
            "Level '{Level}' has no WorldSettings; created a default one. Resave the level.",
            levelName.View());
    }

    for (const String& name : removedNames) {
        Log::Warning(
            LogWorld,
            "Extra WorldSettings '{Actor}' removed from level '{Level}'. Resave the level.",
            name.View(), levelName.View());
    }

    if (report.replacedClass) {
        Log::Warning(
            LogWorld,
            "Level '{Level}': replaced WorldSettings class '{Old}' with '{New}'; {Dropped} "
            "fields not carried over. Resave the level.",
            levelName.View(), keptTypeName.View(), freshTypeName.View(), report.droppedFields);
    }

    return Result<LevelWorldSettingsRepair>::Success(report);
}

} // namespace rocks
