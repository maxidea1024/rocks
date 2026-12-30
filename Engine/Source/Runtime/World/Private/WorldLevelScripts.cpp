#include "WorldInternal.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Object/ConstructionContext.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelScript.generated.h>
#include <World/LevelScript.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <Object/RefusedRequestCapture.h>
#include <World/World.h>
#include <World/WorldLog.h>

// Level마다 0 또는 1개 있는 레벨 스크립트의 World 규칙이다(Docs/Design/LevelScript 11장): 조회,
// 편집 World의 교체, 미룬 깨우기, 파괴 거부·간선 끊기, PrimitiveComponent 거부.
namespace rocks {

ObjectHandle World::GetLevelScript(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr || record->pendingDestroy || record->levelScript.IsNull()) {
        return {};
    }

    const ActorRecord* script = FindActorRecord(record->levelScript);
    if (script == nullptr || script->state == ActorState::PendingDestroy) {
        return {};
    }

    return record->levelScript;
}

bool World::IsProtectedLevelScript(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    // FinishSpawning 중의 파괴는 생성 되돌리기다 — 막지 않는다(WorldSettings와 같다). Level
    // 레코드가 이미 가리키는 Constructed 것(deferLevelScript 편입·재생성 채우기 뒤 FinishSpawning
    // 전)은 보호한다 — 배치 펼치기 hook이 지워도 조용히 레벨 스크립트를 잃지 않는다. 레코드에 잇기
    // 전 (SetLevelScript가 만드는 중)은 아래 대조에서 빠진다.
    if (record == nullptr || record->finishing) {
        return false;
    }

    const LevelRecord* level = FindLevelRecord(record->level);
    return level != nullptr && !level->pendingDestroy && level->levelScript == actor;
}

Result<void> World::RejectLevelScriptDestroy(ObjectHandle actor) noexcept {
    // 위치를 아는 호출자(Sparks host)가 창을 열었으면 그쪽이 위치마다 알린다(ScriptRuntime 42장
    // 34.3절 ls3-D2). 이 instance당 Warning은 창 없는 호출자(C++)의 것이다.
    if (RefusedRequestCapture* capture = RefusedRequestCapture::Current(); capture != nullptr) {
        capture->Note(actor, DiagLevelScriptDestroyRejected);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ActorRecord* record = FindActorRecord(actor);
    if (record != nullptr && !record->destroyRejectReported) {
        record->destroyRejectReported = true;
        LogContextScope context("World", Name());
        Log::Warning(LogWorld,
                     "Level script #{Actor} cannot be destroyed; it is removed with its level "
                     "({Code})",
                     actor.slot, DiagLevelScriptDestroyRejected);
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

void World::CutLevelScriptEdge(ObjectHandle actor) noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return;
    }

    const ObjectHandle level = record->level;
    LevelRecord* levelRecord = FindLevelRecord(level);
    if (levelRecord == nullptr || levelRecord->levelScript != actor) {
        return;
    }

    levelRecord->levelScript = {};
    // null 대입은 대상 검증이 없다. Level 객체가 World API 밖에서 파괴됐으면(Destroyed) Level째
    // 회수되므로 끊을 간선이 남지 않는다.
    auto cleared = With<Level>(level, [&](Level& owner) noexcept {
        return objects_.SetReference(Access(), level, owner.levelScript_, ObjectHandle{});
    });
    if (!cleared && cleared.Error() != ErrorCode::Destroyed) {
        LogContextScope context("World", Name());
        Log::Warning(LogWorld,
                     "Could not clear the level script edge of level slot {Level} (level script "
                     "#{Actor}): {Error}; the level keeps the destroyed actor until it is unloaded",
                     level.slot, actor.slot, ErrorCodeName(cleared.Error()));
    }
}

bool World::IsLevelScriptClass(TypeId type) noexcept {
    if (type == TypeId{}) {
        return false;
    }

    auto derived = objects_.Types().IsA(type, ObjectTypeIdOf<LevelScript>());
    return derived && derived.Value();
}

Result<void> World::CheckLevelScriptComponents(ObjectHandle actor) noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    for (const ObjectHandle component : record->components) {
        if (!With<PrimitiveComponent>(component, [](PrimitiveComponent&) noexcept {})) {
            continue;
        }

        LogContextScope context("World", Name());
        Log::Error(LogWorld,
                   "Level script #{Actor} has primitive component #{Component}; a level script "
                   "has no colliders, place a trigger actor and handle its events instead "
                   "({Code})",
                   actor.slot, component.slot, DiagLevelScriptCollider);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> World::CheckLevelScriptComponentType(ObjectHandle actor, TypeId type) noexcept {
    auto script = With<Actor>(actor, [](Actor& value) noexcept { return value.IsLevelScript(); });
    if (!script || !script.Value()) {
        return Result<void>::Success();
    }

    auto primitive = objects_.Types().IsA(type, ObjectTypeIdOf<PrimitiveComponent>());
    if (!primitive || !primitive.Value()) {
        return Result<void>::Success();
    }

    LogContextScope context("World", Name());
    Log::Error(LogWorld,
               "Cannot add a primitive component to level script #{Actor}; a level script has no "
               "colliders, place a trigger actor and handle its events instead ({Code})",
               actor.slot, DiagLevelScriptCollider);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<ObjectHandle> World::CheckAdoptedLevelScript(const detail::ActorBatch& batch) noexcept {
    using Out = Result<ObjectHandle>;
    auto field =
        With<Level>(batch.level, [](Level& value) noexcept { return value.LevelScriptActor(); });
    if (!field) {
        return Out::Failure(field.Error());
    }

    usize count = 0;
    const detail::BatchActor* found = nullptr;
    for (const detail::BatchActor& actor : batch.actors) {
        if (actor.levelScript) {
            ++count;
            found = found == nullptr ? &actor : found;
        }
    }

    LogContextScope context("World", Name());
    // 필드가 null인데 하나 있어도 중복이다(어느 것이 Level의 것인지 정할 수 없다 — 4.9절 테이블).
    if (count > 1 || (count == 1 && field.Value().IsNull())) {
        Log::Error(LogWorld,
                   "Cannot adopt a level with {Count} level script actors that its levelScript "
                   "field does not name; a level has at most one ({Code})",
                   static_cast<uint64>(count), DiagDuplicateLevelScript);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    if (!field.Value().IsNull() && (found == nullptr || found->handle != field.Value())) {
        Log::Error(LogWorld,
                   "Cannot adopt a level whose levelScript is not one of its actors ({Code})",
                   DiagLevelScriptNotInLevel);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    if (found == nullptr) {
        return Out::Success(ObjectHandle{});
    }

    if (auto checked = CheckLevelScriptBatchComponents(batch, *found); !checked) {
        return Out::Failure(checked.Error());
    }

    return Out::Success(found->handle);
}

Result<void> World::CheckLevelScriptBatchComponents(const detail::ActorBatch& batch,
                                                    const detail::BatchActor& script) noexcept {
    for (usize index = 0; index < script.componentCount; ++index) {
        const ObjectHandle component = batch.components[script.firstComponent + index].handle;
        if (!With<PrimitiveComponent>(component, [](PrimitiveComponent&) noexcept {})) {
            continue;
        }

        LogContextScope context("World", Name());
        Log::Error(LogWorld,
                   "Cannot adopt a level script that has primitive component #{Component}; a level "
                   "script has no colliders ({Code})",
                   component.slot, DiagLevelScriptCollider);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> World::CheckRestoredLevelScript(const detail::ActorBatch& batch) noexcept {
    if (batch.actors.Size() != 1 || !batch.actors[0].levelScript) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return CheckLevelScriptBatchComponents(batch, batch.actors[0]);
}

Result<void> World::RejectLevelScriptBatch(const detail::ActorBatch& batch) noexcept {
    for (const detail::BatchActor& actor : batch.actors) {
        if (!actor.levelScript) {
            continue;
        }

        LogContextScope context("World", Name());
        Log::Error(LogWorld,
                   "Cannot add level script actor #{Actor} to a level as a spawned, pasted or "
                   "restored actor; use SetLevelScript on the level ({Code})",
                   actor.handle.slot, DiagLevelScriptSpawnRejected);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> World::LinkLevelScript(ObjectHandle level, ObjectHandle actor) noexcept {
    LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    auto linked = With<Level>(level, [&](Level& owner) noexcept {
        return objects_.SetReference(Access(), level, owner.levelScript_, actor);
    });
    if (!linked) {
        return linked;
    }

    record->levelScript = actor;
    return Result<void>::Success();
}

Result<void> World::CheckSetLevelScript(ObjectHandle level,
                                        const ClassRef<LevelScript>& scriptClass) noexcept {
    using Out = Result<void>;
    if (!CanMutate()) {
        return Out::Failure(state_ == WorldState::Created ? ErrorCode::InvalidArgument
                                                          : ErrorCode::ShuttingDown);
    }

    // 레벨 스크립트는 레벨 데이터다 — 게임 실행 중에는 바꾸지 않는다(LevelScript 4.1절).
    if (Kind() != WorldKind::Editor) {
        return Out::Failure(ErrorCode::Unsupported);
    }

    if (hookDepth_ != 0 || scriptEntryDepth_ != 0) {
        return Out::Failure(ErrorCode::Busy);
    }

    const LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Out::Failure(ErrorCode::StaleHandle);
    }

    if (record->pendingDestroy) {
        return Out::Failure(ErrorCode::Destroyed);
    }

    if (auto allowed = CheckEditorButtonChange("Setting the level script"); !allowed) {
        return Out::Failure(allowed.Error());
    }

    const TypeId type = scriptClass.Id();
    if (type == TypeId{}) {
        return Out::Success();
    }

    // 등록된 만들 수 있는 LevelScript 파생이어야 한다.
    ObjectAccessScope scope(Access());
    auto lease = objects_.Types().Acquire(type);
    if (!IsLevelScriptClass(type) || !lease ||
        HasFlag(lease.Value().Schema().flags, TypeFlags::Abstract) ||
        lease.Value().Ops().construct == nullptr) {
        LogContextScope context("World", Name());
        Log::Error(LogWorld,
                   "Cannot set the level script of level slot {Level}: the class is not a "
                   "registered concrete class derived from LevelScript",
                   level.slot);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    return Out::Success();
}

Result<ObjectHandle> World::SetLevelScript(ObjectHandle level,
                                           const ClassRef<LevelScript>& scriptClass) noexcept {
    using Out = Result<ObjectHandle>;
    if (auto allowed = CheckSetLevelScript(level, scriptClass); !allowed) {
        return Out::Failure(allowed.Error());
    }

    ObjectAccessScope scope(Access());
    LogContextScope context("World", Name());
    const TypeId type = scriptClass.Id();
    ObjectHandle fresh;
    if (type != TypeId{}) {
        // 영속 목록 끝에 만든다(UE RegenerateLevelScriptActor도 SpawnActor로 새로 만든다).
        SpawnParams params;
        params.level = level;
        ActorPlacement placement;
        placement.spawnedList = false;
        placement.origin = ObjectOrigin::Default;
        auto spawned = SpawnActorPlaced(type, params, &placement);
        if (!spawned) {
            return spawned;
        }

        fresh = spawned.Value();
        if (auto checked = CheckLevelScriptComponents(fresh); !checked) {
            (void)DestroyActorFor(fresh, EndPlayReason::Destroyed);
            return Out::Failure(checked.Error());
        }

#if ROCKS_WITH_EDITOR_DATA
        auto labeled =
            With<Actor>(fresh, [](Actor& actor) noexcept { return actor.SetLabel("LevelScript"); });
        if (!labeled) {
            (void)DestroyActorFor(fresh, EndPlayReason::Destroyed);
            return Out::Failure(labeled.Error());
        }
#endif

        // 실패하면 FinishSpawning이 Spawn 실패처럼 정리한다(있던 것은 그대로다).
        if (auto finished = FinishSpawning(fresh); !finished) {
            return Out::Failure(finished.Error());
        }

        // 깨우는 hook이 파괴를 요청했으면 잇지 않는다(간선 끊기는 이미 지나갔다 — 대기 Actor에
        // 간선이 남는다).
        const ActorRecord* made = FindActorRecord(fresh);
        if (made == nullptr || made->state == ActorState::PendingDestroy) {
            return Out::Failure(ErrorCode::Destroyed);
        }
    }

    const LevelRecord* current = FindLevelRecord(level);
    if (current == nullptr) {
        return Out::Failure(ErrorCode::StaleHandle);
    }

    const ObjectHandle previous = current->levelScript;
    if (auto linked = LinkLevelScript(level, fresh); !linked) {
        if (!fresh.IsNull()) {
            (void)DestroyActorFor(fresh, EndPlayReason::Destroyed);
        }

        return Out::Failure(linked.Error());
    }

    // 있던 것은 이제 레코드의 레벨 스크립트가 아니라 보호되지 않는다(간선은 위 대입이 끊었다).
    if (!previous.IsNull()) {
        const ActorRecord* old = FindActorRecord(previous);
        if (old != nullptr && old->state != ActorState::PendingDestroy) {
            (void)DestroyActorFor(previous, EndPlayReason::Destroyed);
        }
    }

    return Out::Success(fresh);
}

Result<void> World::DestroyLevelScript(ObjectHandle actor, ObjectSlotHold& hold) noexcept {
    if (auto allowed = CheckEditorButtonChange("Destroying a level script"); !allowed) {
        return allowed;
    }

    if (!CanMutate()) {
        return Result<void>::Failure(state_ == WorldState::Created ? ErrorCode::InvalidArgument
                                                                   : ErrorCode::ShuttingDown);
    }

    if (Kind() != WorldKind::Editor) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (hookDepth_ != 0 || scriptEntryDepth_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 파괴 대기인 것은 간선이 이미 끊겨 여기서 걸린다.
    if (!hold.IsEmpty() || !IsProtectedLevelScript(actor)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return DestroyActorIntoHold(actor, hold);
}

Result<ObjectHandle> World::RestoreLevelScript(ObjectHandle level, Span<const uint8> snapshot,
                                               Span<const ObjectHandle> imports,
                                               const ObjectSlotHold& hold, uint32 position,
                                               WorldRestoreLoaded onLoaded) noexcept {
    using Out = Result<ObjectHandle>;
    auto restored =
        RestoreActorOrLevelScript(level, snapshot, imports, hold, position, onLoaded, true);
    if (!restored) {
        return restored;
    }

    // 묶음 편입은 레벨 스크립트를 깨우지 않는다(레벨에서 마지막 — FinishLevelScript의 몫). 여기서는
    // SetLevelScript처럼 등록까지 끝낸 뒤 잇는다. 실패하면 FinishSpawning이 정리한다. 등록 hook이
    // 파괴를 요청했으면 잇지 않는다.
    ObjectAccessScope scope(Access());
    const ObjectHandle actor = restored.Value();
    if (auto finished = FinishSpawning(actor); !finished) {
        return Out::Failure(finished.Error());
    }

    const ActorRecord* made = FindActorRecord(actor);
    if (made == nullptr || made->state == ActorState::PendingDestroy) {
        return Out::Failure(ErrorCode::Destroyed);
    }

    if (auto linked = LinkLevelScript(level, actor); !linked) {
        // hold의 등록이 남아 있어 회수되면 슬롯이 다시 붙잡힌다.
        if (DestroyActorFor(actor, EndPlayReason::Destroyed)) {
            FindActorRecord(actor)->discardOnDestroy = true;
        }

        return Out::Failure(linked.Error());
    }

    return restored;
}

Result<void> World::FinishLevelScript(ObjectHandle level) noexcept {
    if (!CanMutate()) {
        return Result<void>::Failure(state_ == WorldState::Created ? ErrorCode::InvalidArgument
                                                                   : ErrorCode::ShuttingDown);
    }

    // 편입할 수 있는 자리면 그 편입을 끝낼 수도 있어야 한다(Tick 안 LevelStreaming 단계).
    if (!CanAdoptLevelNow()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (record->pendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    const ObjectHandle script = record->levelScript;
    const ActorRecord* scriptRecord = script.IsNull() ? nullptr : FindActorRecord(script);
    if (scriptRecord == nullptr || scriptRecord->state != ActorState::Constructed) {
        return Result<void>::Success();
    }

    ObjectAccessScope scope(Access());
    return FinishSpawning(script);
}

} // namespace rocks
