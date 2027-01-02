#include <Object/ConstructionContext.h>

#include <Base/Compiler.h>
#include <Object/ObjectSlotHold.h>
#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Guid.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/ScriptCreationScope.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <World/WorldSaveSource.h>

namespace rocks {

// --- Spawn ---

Result<ObjectHandle> World::SpawnActorDeferred(TypeId type, const SpawnParams& params) noexcept {
    return SpawnActorPlaced(type, params, nullptr);
}

Result<ObjectHandle> World::SpawnActorPlaced(TypeId type, const SpawnParams& params,
                                             const ActorPlacement* placement,
                                             const ChildActorPlace* child) noexcept {
    // 레벨 스크립트는 Level마다 SetLevelScript·편입만 만든다(Docs/Design/LevelScript 11.4절 —
    // 만들기 전에 거부한다).
    if (placement == nullptr && IsLevelScriptClass(type)) {
        LogContextScope context("World", Name());
        Log::Error(LogWorld,
                   "Cannot spawn a level script actor; use SetLevelScript on the level ({Code})",
                   DiagLevelScriptSpawnRejected);
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    if (!CanMutate()) {
        return Result<ObjectHandle>::Failure(
            state_ == WorldState::Created ? ErrorCode::InvalidArgument : ErrorCode::ShuttingDown);
    }

    if (auto allowed = CheckEditorButtonChange("Spawning an actor"); !allowed) {
        return Result<ObjectHandle>::Failure(allowed.Error());
    }

    // 스크립트 안에서 부른 생성이면 새 객체의 생성 hook이 그 조각 안에서 돈다(17.11절).
    const ScriptCreationScope creation(*this);
    if (creation.Refusal() != ErrorCode::None) {
        return Result<ObjectHandle>::Failure(creation.Refusal());
    }

    const ObjectHandle level = params.level.IsNull() ? persistentLevel_ : params.level;
    LevelRecord* levelRecord = FindLevelRecord(level);
    if (levelRecord == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::StaleHandle);
    }

    if (levelRecord->pendingDestroy) {
        return Result<ObjectHandle>::Failure(ErrorCode::Destroyed);
    }

    // Spawn 인자 검사(Actor를 만들기 전 — 실패해도 되돌릴 것이 없다). 소유자·원인은 이 World의 살아
    // 있는 Actor여야 한다(파괴 대기면 Destroyed — Level과 같다).
    if (params.hasTransform && !params.transform.IsValid()) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    // 저장하지 않는 Actor는 이어받을 영속 ID가 없다(17.3절 ERD236).
    if (params.transient && params.entityGuid != Guid{}) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

#if ROCKS_WITH_EDITOR_DATA
    if (params.editorPreview && Kind() != WorldKind::Editor) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    const bool editorPreview = params.editorPreview;
#else
    constexpr bool editorPreview = false;
#endif

    for (const ObjectHandle target : {params.owner, params.instigator}) {
        if (target.IsNull()) {
            continue;
        }

        const ActorRecord* linked = FindActorRecord(target);
        if (linked == nullptr) {
            return Result<ObjectHandle>::Failure(ErrorCode::StaleHandle);
        }

        if (linked->state == ActorState::PendingDestroy) {
            return Result<ObjectHandle>::Failure(ErrorCode::Destroyed);
        }
    }

    // 영속 Entity ID(Docs/Design/WorldEditing.ko.md 2.2절). 이어받기 값이 살아 있는 Actor와 겹치면
    // 덮어쓰지 않는다. 무작위 값이 겹칠 확률(2^-122)은 따로 다루지 않는다.
    Guid entityGuid = child != nullptr ? child->entity : params.entityGuid;
    if (entityGuid == Guid{}) {
        auto issued = TryNewGuid();
        if (!issued) {
            return Result<ObjectHandle>::Failure(issued.Error());
        }

        entityGuid = issued.Value();
    } else if (entityIndex_.Contains(entityGuid)) {
        return Result<ObjectHandle>::Failure(ErrorCode::AlreadyExists);
    }

    // 정리·시작 단계에서 할당 실패로 큐에 넣지 못하는 일이 없도록 여유를 먼저 확보한다. Actor
    // 하나는 각 큐에 많아야 한 번 들어간다. Entity 색인도 넣기가 실패하지 않게 미리 늘린다.
    if (!pendingStart_.TryEnsureCapacity(actors_.Size() + 1) ||
        !destroyActors_.TryEnsureCapacity(actors_.Size() + 1) || !ReserveDeferredChanges(1) ||
        !entityIndex_.Reserve(entityIndex_.Count() + 1)) {
        return Result<ObjectHandle>::Failure(ErrorCode::OutOfMemory);
    }

    ObjectAccessScope scope(Access());
    // Actor는 Level 클러스터에 가입한다(13.3절 — 완전한 필드 배치 타입만, native 파생은 밖에
    // 남는다).
    const bool levelClustered = levelRecord->clustered;
    bool clustered = false;
    // 선언 subobject(Docs/Design/Prefab 10.7절)는 Actor와 같은 트랜잭션에서 만든다 — 하나라도
    // 실패하면 Actor째 만들지 않는다.
    ObjectHandle subobjects[MaxClassSubobjects];
    usize subobjectCount = 0;
    // 게임 실행 중 생성은 Runtime 출처이고(선언 subobject는 ClassSubobject 그대로) Level의 실행 중
    // 생성 목록(spawnedActors — Transient, 레벨 저장 밖)에 넣는다(Docs/Design/Prefab 14.4절·D15).
    // 재생성은 옛 Actor의 목록·출처를 잇는다(placement — ScriptRuntime 32장 32.75절 c6a-D1).
    const bool runtime = placement != nullptr
                             ? placement->spawnedList
                             : params.transient || editorPreview || CreatesRuntimeObjects() ||
                                   (params.spawnedDuringPlay && RunsGameplayHooks());
    const ObjectOrigin origin = placement != nullptr ? placement->origin
                                : runtime            ? ObjectOrigin::Runtime
                                                     : ObjectOrigin::Default;
    Result<RootRef<Object>> created = Result<RootRef<Object>>::Failure(ErrorCode::InvalidArgument);
    {
        ConstructionContext transaction(objects_, Access(), CreationKey());
        if (origin != ObjectOrigin::Default) {
            if (auto set = transaction.SetCreationOrigin(origin); !set) {
                return Result<ObjectHandle>::Failure(set.Error());
            }
        }

        auto pending = transaction.Create<Actor>(type);
        if (!pending) {
            return Result<ObjectHandle>::Failure(pending.Error());
        }

        auto made = transaction.CreateDeclaredSubobjects(
            pending.Value(), Span<ObjectHandle>(subobjects, MaxClassSubobjects));
        if (!made) {
            return Result<ObjectHandle>::Failure(made.Error());
        }

        subobjectCount = made.Value();
        if (levelClustered) {
            auto joined = transaction.JoinCluster(pending.Value(), level);
            if (!joined) {
                return Result<ObjectHandle>::Failure(joined.Error());
            }

            clustered = JoinsCluster(transaction, pending.Value());
            // Actor가 클러스터 소속일 때만 Component도 가입한다(AddComponent와 같다).
            for (usize index = 0; clustered && index < subobjectCount; ++index) {
                auto member = transaction.JoinCluster(subobjects[index], level);
                if (!member) {
                    return Result<ObjectHandle>::Failure(member.Error());
                }
            }
        }

        if (params.prepare != nullptr) {
            auto prepared =
                params.prepare(transaction, pending.Value(),
                               Span<const ObjectHandle>(subobjects, subobjectCount), params.user);
            if (!prepared) {
                return Result<ObjectHandle>::Failure(prepared.Error());
            }
        }

        // 저장된 Actor를 다시 만드는 중이면 공개 전에 값을 쓴다(Docs/Design/SaveGame.ko.md 7.1절
        // SV-D27).
        // 자식 Actor는 부모가 다시 만들 때마다 이 길로 온다(EngineRuntime 47.14절).
        if (child != nullptr) {
            if (child->entity != Guid{} && !child->received && saveSource_ != nullptr) {
                auto restored = saveSource_->ApplySavedChildValues(
                    transaction, DescribeSavedChild(pending.Value(), type, *child));
                if (!restored) {
                    return Result<ObjectHandle>::Failure(restored.Error());
                }
            }
        } else if (RestoresSavedValues(false)) {
            const ObjectHandle staged = pending.Value();
            if (auto restored =
                    ApplySavedActorValues(transaction, Guid{}, Span<const ObjectHandle>(&staged, 1),
                                          Span<const Guid>(&entityGuid, 1));
                !restored) {
                return Result<ObjectHandle>::Failure(restored.Error());
            }
        }

        created = transaction.Commit();
        if (!created) {
            return Result<ObjectHandle>::Failure(created.Error());
        }
    }

    const ObjectHandle handle = created.Value().Handle();
    // 선언 subobject도 하나씩 파괴 요청한다 — 클러스터 소속은 루트가 살아 있으면 함께 살아 남으므로
    // 요청 없이 두면 Level이 끝날 때까지 고아 소속으로 남는다(GarbageCollectionScale 13.3절).
    auto rollback = [&](ErrorCode error) noexcept {
        for (usize index = subobjectCount; index > 0; --index) {
            RequestDestroyOwned(subobjects[index - 1]);
        }

        RequestDestroyOwned(handle);
        created.Value().Reset();
        return Result<ObjectHandle>::Failure(error);
    };

    // 클래스 Tick 기본값(EI3b1d)은 공개 직후, 호출자와 hook 앞에 쓴다 — 지연 Spawn 중 호출자 변경과
    // OnAwake가 이긴다. 공개 전 콜백이 준 값도 이긴다.
    const auto keepsTick = [&params](ObjectHandle object) noexcept {
        return params.setsTickSettings != nullptr && params.setsTickSettings(object, params.user);
    };
    auto attached = With<Actor>(handle, [&](Actor& actor) noexcept {
        actor.world_ = this;
        actor.level_ = level;
        actor.entityGuid_ = entityGuid;
        actor.editorPreview_ = editorPreview;
        if (!keepsTick(handle)) {
            ApplyExternalTickDefaults(actor, handle, actor.tickSettings_);
        }
    });
    if (!attached) {
        return rollback(attached.Error());
    }

    for (usize index = 0; index < subobjectCount; ++index) {
        const ObjectHandle part = subobjects[index];
        if (keepsTick(part)) {
            continue;
        }

        auto defaulted = With<Component>(part, [this, part](Component& component) noexcept {
            ApplyExternalTickDefaults(component, part, component.tickSettings_);
        });
        if (!defaulted) {
            return rollback(defaulted.Error());
        }
    }

    auto slot = actors_.TryEmplace(allocator_);
    if (!slot) {
        return rollback(slot.Error());
    }

    auto indexed = actorIndex_.Insert(handle.slot, slot.Value());
    if (!indexed) {
        auto removed = actors_.TryRemove(slot.Value());
        (void)removed;
        return rollback(indexed.Error());
    }

    // 선언 subobject 장부·타입 규칙·부착 검사(모두 장부에 넣은 뒤 규칙을 본다 — 편입과 같다).
    const Span<const ObjectHandle> declared(subobjects, subobjectCount);
    actors_.Find(slot.Value())->handle = handle;
    if (auto recorded = RecordDeclaredSubobjects(handle, declared); !recorded) {
        actorIndex_.Erase(handle.slot);
        auto removed = actors_.TryRemove(slot.Value());
        (void)removed;
        return rollback(recorded.Error());
    }

    // Level의 강한 간선으로 소유를 넘긴다. 이후 임시 루트를 놓아도 Level이 살아 있는 동안 보존된다.
    uint32 levelPosition = 0;
    bool inserted = false;
    auto owned = With<Level>(level, [&](Level& owner) noexcept {
        ObjectRefArray<Actor>& list = runtime ? owner.spawnedActors_ : owner.actors_;
        if (placement != nullptr && placement->insert && placement->insertAt < list.Size()) {
            levelPosition = placement->insertAt;
            inserted = true;
            return objects_.InsertReferenceAt(Access(), level, list, placement->insertAt, handle);
        }

        levelPosition = static_cast<uint32>(list.Size());
        return objects_.AddReference(Access(), level, list, handle);
    });
    if (!owned) {
        for (usize index = subobjectCount; index > 0; --index) {
            ForgetRecordedComponent(handle, subobjects[index - 1]);
        }

        actorIndex_.Erase(handle.slot);
        auto removed = actors_.TryRemove(slot.Value());
        (void)removed;
        return rollback(owned.Error());
    }

    ActorRecord& record = *actors_.Find(slot.Value());
    record.handle = handle;
    record.level = level;
    record.clustered = clustered;
    record.levelPosition = levelPosition;
    record.spawnedList = runtime;
#if ROCKS_WITH_EDITOR_DATA
    record.editorPreview = editorPreview;
#endif
    record.hasSpawnTransform = params.hasTransform;
    record.spawnTransform = params.transform;
    record.spawnReplacesRoot = params.replacesRootTransform;
    if (placement == nullptr) {
        record.spawnCollision = params.spawnCollision;
    }

    record.entityId = entityGuid;
    record.transient = placement != nullptr ? placement->transient : params.transient;
    if (params.transient) {
        // 순번 없이 entityId로 seed를 정한다(다른 Actor의 순번을 밀지 않는다 — 17.3절 ERD236).
        record.runtimeSpawn = 0;
    } else if (params.entityGuid == Guid{}) {
        record.runtimeSpawn = ++runtimeSpawns_;
    } else if (params.spawnedDuringPlay) {
        record.runtimeSpawn = ++respawns_;
        record.respawned = true;
    }

    // 용량을 위에서 확보했으므로 실패하지 않는다.
    (void)entityIndex_.Insert(entityGuid, handle);
    created.Value().Reset();
    FindLevelRecord(level)->actorCount += 1;
    record.spawnOrder = ++spawnedTotal_;
    // 숨김·충돌·initialLifeSpan 사본(클래스 기본값·템플릿 값)이다.
    SyncActorFlags(handle);
    NoteActorNetClass(handle);
    // 끼웠으면 뒤로 밀린 Actor들의 위치를 고친다(편집 World 재생성 — c6a-D2).
    if (inserted) {
        auto shifted = With<Level>(level, [&](Level& owner) noexcept {
            const ObjectRefArray<Actor>& list = runtime ? owner.spawnedActors_ : owner.actors_;
            for (usize index = levelPosition + 1; index < list.Size(); ++index) {
                ActorRecord* moved = FindActorRecord(list[index]);
                if (moved == nullptr) {
                    platform::Fatal("Level array holds an actor without a record");
                }

                moved->levelPosition = static_cast<uint32>(index);
            }
        });
        if (!shifted) {
            platform::Fatal("World could not borrow the Level it just inserted an actor into");
        }
    }

    // 부착 실행 상태는 레코드가 다 찬 뒤 만든다(용량은 RecordDeclaredSubobjects가 확보했다).
    LinkDeclaredSubobjects(declared);

    // 소유자·원인은 위에서 검사했다(새 Actor는 아무도 소유하지 않아 고리가 생길 수 없다).
    if (!params.owner.IsNull() || !params.instigator.IsNull()) {
        auto linked = With<Actor>(handle, [&params](Actor& value) noexcept {
            value.LinkOwnership(params.owner, params.instigator);
        });
        (void)linked;
    }

    // 되돌린 값을 깨우기 전에 저장 상태 접점이 본다(범위 보정 — SaveGame.ko.md 7.1절 SV-D37).
    // 위치는 SpawnParams가 이미 줬다. 자식 Actor는 부모에 이은 뒤에 알린다.
    if (child == nullptr && RestoresSavedValues(false)) {
        (void)saveSource_->OnActorArriving(*this, handle, entityGuid);
    }

    return Result<ObjectHandle>::Success(handle);
}

namespace {

// root 상대 × spawn이다(UE RootRelative * UserSpawnTransform). 0인 크기가 있으면 곱한 행렬에서
// 회전을 되찾을 수 없으므로 성분별로 곱한다.
Result<Transform> PlaceRoot(const Transform& relative, const Transform& spawn) noexcept {
    const Vec3d scale = relative.scale * spawn.scale;
    if (scale.x != 0.0 && scale.y != 0.0 && scale.z != 0.0) {
        return Transform::TryMultiply(relative, spawn);
    }

    return Result<Transform>::Success(Transform(spawn.rotation * relative.rotation,
                                                spawn.TransformPoint(relative.translation), scale));
}

} // namespace

Result<Transform> World::GetPendingRootWorld(ObjectHandle actor) noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr || !record->hasSpawnTransform) {
        return Result<Transform>::Failure(ErrorCode::NotFound);
    }

    auto root = With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root || root.Value().IsNull()) {
        return Result<Transform>::Failure(ErrorCode::NotFound);
    }

    if (record->spawnReplacesRoot) {
        return Result<Transform>::Success(record->spawnTransform);
    }

    auto relative = With<SceneComponent>(
        root.Value(), [](SceneComponent& scene) noexcept { return scene.RelativeTransform(); });
    return relative ? PlaceRoot(relative.Value(), record->spawnTransform)
                    : Result<Transform>::Failure(relative.Error());
}

Result<void> World::ApplySpawnTransform(ObjectHandle actor) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr || !record->hasSpawnTransform) {
        return Result<void>::Success();
    }

    // root가 아직 없으면 남겨 둔다. OnRegister나 OnAwake가 만들면 그 뒤의 호출이 쓴다.
    auto root = With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root || root.Value().IsNull()) {
        return Result<void>::Success();
    }

    auto world = GetPendingRootWorld(actor);
    record->hasSpawnTransform = false;
    if (!world) {
        return Result<void>::Failure(world.Error());
    }

    auto parent = With<SceneComponent>(
        root.Value(), [](SceneComponent& scene) noexcept { return scene.Parent(); });
    if (!parent) {
        return Result<void>::Failure(parent.Error());
    }

    // root에 부모가 있으면 상대 = world × 부모 월드의 역(SetWorldTransform과 같다 — 부모·자식은
    // TryMultiply(local, parentToWorld)).
    Transform relative = world.Value();
    if (!parent.Value().IsNull()) {
        auto parentWorld = With<SceneComponent>(parent.Value(), [](SceneComponent& scene) noexcept {
            return scene.TryWorldTransform();
        });
        if (!parentWorld) {
            return Result<void>::Failure(parentWorld.Error());
        }

        auto inverse = parentWorld.Value().TryInverse();
        if (!inverse) {
            return Result<void>::Failure(inverse.Error());
        }

        auto local = Transform::TryMultiply(world.Value(), inverse.Value());
        if (!local) {
            return Result<void>::Failure(local.Error());
        }

        relative = local.Value();
    }

    return With<SceneComponent>(root.Value(), [&relative](SceneComponent& scene) noexcept {
        return scene.SetRelativeTransform(relative);
    });
}

// --- Owner·Instigator·LifeSpan(17.3·17.5절) ---

namespace {

// LifeSpan 만료 판정의 상대 허용오차다(TickScheduler interval·GameClock과 같은 값).
constexpr double LifeSpanTolerance = 1.0e-9;

} // namespace

bool World::IsActorOwnedBy(ObjectHandle actor, ObjectHandle owner) noexcept {
    if (owner.IsNull()) {
        return false;
    }

    // 복제로 받은 소유자는 SetActorOwner의 고리 검사를 거치지 않아 사슬이 고리일 수 있다. 지나온
    // 자리 하나를 간격을 두 배씩 늘려 옮겨 적으므로(Brent) 고리에 들면 곧 그 자리를 다시 만난다.
    ObjectHandle current = actor;
    ObjectHandle seen;
    usize steps = 0;
    usize limit = 1;
    while (!current.IsNull()) {
        if (current == owner) {
            return true;
        }

        if (current == seen) {
            return false;
        }

        if (++steps == limit) {
            seen = current;
            steps = 0;
            limit *= 2;
        }

        auto next = With<Actor>(current, [](Actor& value) noexcept { return value.Owner(); });
        current = next ? next.Value() : ObjectHandle{};
    }

    return false;
}

Result<void> World::SetActorOwner(ObjectHandle actor, ObjectHandle owner) noexcept {
    if (FindActorRecord(actor) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (!owner.IsNull()) {
        const ActorRecord* target = FindActorRecord(owner);
        if (target == nullptr) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        if (target->state == ActorState::PendingDestroy) {
            return Result<void>::Failure(ErrorCode::Destroyed);
        }

        // 새 소유자의 소유 사슬에 자신이 있으면 고리다(UE SetOwner — Error 로그 후 거부).
        if (IsActorOwnedBy(owner, actor)) {
            LogContextScope context("World", Name());
            Log::Error(LogWorld,
                       "Rejected actor owner: ownership would form a cycle (slot {Owner} -> "
                       "slot {Actor})",
                       owner.slot, actor.slot);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return With<Actor>(actor, [owner](Actor& value) noexcept {
        return value.AssignOwner(WeakObjectRef<Actor>(owner));
    });
}

Result<void> World::SetActorInstigator(ObjectHandle actor, ObjectHandle instigator) noexcept {
    const ActorRecord* target = instigator.IsNull() ? nullptr : FindActorRecord(instigator);
    if (FindActorRecord(actor) == nullptr || (!instigator.IsNull() && target == nullptr)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (target != nullptr && target->state == ActorState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    return With<Actor>(actor, [instigator](Actor& value) noexcept {
        return value.AssignInstigator(WeakObjectRef<Actor>(instigator));
    });
}

Result<void> World::SetActorLifeSpan(ObjectHandle actor, double seconds) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (!math::IsFinite(seconds)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 받은 값을 initialLifeSpan에 쓴다(UE SetLifeSpan — 0 이하도 쓴다). Apply가 장부 사본을
    // 맞춘다. 통지가 실패해도 값이 쓰였으면 타이머를 맞추고 오류를 돌려준다(SetActorHiddenInGame과
    // 같은 규칙).
    auto written = With<Actor>(
        actor, [seconds](Actor& value) noexcept { return value.AssignInitialLifeSpan(seconds); });
    auto stored = With<Actor>(
        actor, [seconds](Actor& value) noexcept { return value.InitialLifeSpan() == seconds; });
    if (!stored || !stored.Value()) {
        if (!written) {
            return written;
        }

        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    record->initialLifeSpan = seconds;
    if (auto armed = ArmActorLifeSpan(actor, seconds); !armed) {
        return armed;
    }

    return written;
}

Result<void> World::ArmActorLifeSpan(ObjectHandle actor, double seconds) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 0 이하는 해제이고, 시작 전이면 시작이 initialLifeSpan으로 건다(힙의 옛 항목은 번호가 달라
    // 무시된다). 서버가 정하는 Actor의 수명은 이쪽에서 세지 않는다(UE SetLifeSpan의 권한 검사).
    // 서버가 놓을 때 건다(ReleaseReceivedActor).
    if (seconds <= 0.0 || IsActorHeldByServer(actor) || record->state != ActorState::Playing) {
        record->lifeSpanSequence = 0;
        return Result<void>::Success();
    }

    LifeSpanEntry entry{clock_.GameTimeSeconds() + seconds, ++lifeSpanCounter_, actor};
    auto pushed = lifeSpans_.TryPushBack(entry);
    if (!pushed) {
        return pushed;
    }

    record = FindActorRecord(actor);
    record->lifeSpanSequence = entry.sequence;
    // 최소 힙 위로 올리기((만료, 번호) 순).
    auto before = [](const LifeSpanEntry& left, const LifeSpanEntry& right) noexcept {
        return left.expiry != right.expiry ? left.expiry < right.expiry
                                           : left.sequence < right.sequence;
    };
    usize child = lifeSpans_.Size() - 1;
    while (child > 0) {
        const usize parent = (child - 1) / 2;
        if (!before(lifeSpans_[child], lifeSpans_[parent])) {
            break;
        }
        const LifeSpanEntry swap = lifeSpans_[child];
        lifeSpans_[child] = lifeSpans_[parent];
        lifeSpans_[parent] = swap;
        child = parent;
    }

    return Result<void>::Success();
}

void World::ExpireLifeSpans() noexcept {
    auto before = [](const LifeSpanEntry& left, const LifeSpanEntry& right) noexcept {
        return left.expiry != right.expiry ? left.expiry < right.expiry
                                           : left.sequence < right.sequence;
    };
    // 게임 시간은 프레임 delta를 더해 가므로 같은 길이를 다른 경로로 더한 값이 아주 조금 다를 수
    // 있다(GameClock 고정 스텝 판정과 같은 상대 허용오차로 흡수한다).
    const double now = clock_.GameTimeSeconds();
    const double limit = now + LifeSpanTolerance * (now > 1.0 ? now : 1.0);
    while (!lifeSpans_.IsEmpty() && lifeSpans_[0].expiry <= limit) {
        const LifeSpanEntry top = lifeSpans_[0];
        const LifeSpanEntry last = lifeSpans_.TryPopBack().Value();
        if (!lifeSpans_.IsEmpty()) {
            lifeSpans_[0] = last;
            usize parent = 0;
            for (;;) {
                const usize left = parent * 2 + 1;
                const usize right = left + 1;
                usize smallest = parent;
                if (left < lifeSpans_.Size() && before(lifeSpans_[left], lifeSpans_[smallest])) {
                    smallest = left;
                }
                if (right < lifeSpans_.Size() && before(lifeSpans_[right], lifeSpans_[smallest])) {
                    smallest = right;
                }
                if (smallest == parent) {
                    break;
                }
                const LifeSpanEntry swap = lifeSpans_[parent];
                lifeSpans_[parent] = lifeSpans_[smallest];
                lifeSpans_[smallest] = swap;
                parent = smallest;
            }
        }

        // 다시 설정·해제된 Actor의 옛 항목, 이미 파괴된 Actor는 무시한다.
        ActorRecord* record = FindActorRecord(top.actor);
        if (record != nullptr && record->lifeSpanSequence == top.sequence &&
            record->state != ActorState::PendingDestroy) {
            record->lifeSpanSequence = 0;
            auto destroyed = DestroyActorByGame(top.actor);
            (void)destroyed;
        }
    }
}

Result<ObjectHandle> World::SpawnActor(TypeId type, const SpawnParams& params) noexcept {
    // 스크립트 안에서 부른 생성이면 새 객체의 생성 hook이 그 조각 안에서 돈다(17.11절).
    const ScriptCreationScope creation(*this);
    if (creation.Refusal() != ErrorCode::None) {
        return Result<ObjectHandle>::Failure(creation.Refusal());
    }

    auto spawned = SpawnActorDeferred(type, params);
    if (!spawned) {
        return spawned;
    }

    auto finished = FinishSpawning(spawned.Value());
    if (!finished) {
        return Result<ObjectHandle>::Failure(finished.Error());
    }

    return spawned;
}

Result<void> World::FinishSpawning(ObjectHandle actor) noexcept {
    auto started = StartSpawnedActor(actor);
    if (started) {
        FillEntityLinksToActor(actor);
    }

    return started;
}

Result<void> World::StartSpawnedActor(ObjectHandle actor) noexcept {
    const ScriptCreationScope creation(*this);
    if (creation.Refusal() != ErrorCode::None) {
        // 깨우기 실패와 같이 만들던 Actor를 없앤다.
        (void)DestroyActor(actor);
        return Result<void>::Failure(creation.Refusal());
    }

    // 깨우기·켜기가 한 활성 전환 범위다(hook이 낸 지연 변경은 Spawn이 끝난 뒤 적용 — b2d).
    ActivationScope activation(*this);
    auto awoke = AwakenActor(actor);
    if (!awoke) {
        return Result<void>::Failure(awoke.Error());
    }

    if (awoke.Value()) {
        return ActivateActor(actor);
    }

    return Result<void>::Success();
}

void World::FailActor(ObjectHandle actor) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    // hook 안에서 게임이 먼저 없앴으면 실패로 치지 않는다.
    if (record == nullptr || record->state == ActorState::PendingDestroy) {
        return;
    }

    record->failed = true;
    (void)DestroyActorFor(actor, EndPlayReason::Destroyed);
}

bool World::DidActorFail(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr && record->failed;
}

Result<bool> World::AwakenActor(ObjectHandle actor) noexcept {
    if (!CanMutate()) {
        return Result<bool>::Failure(ErrorCode::ShuttingDown);
    }

    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    if (record->state == ActorState::PendingDestroy) {
        return Result<bool>::Failure(ErrorCode::Destroyed);
    }

    if (record->finishing) {
        return Result<bool>::Failure(ErrorCode::Busy);
    }

    if (record->state != ActorState::Constructed) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectAccessScope scope(Access());
    HookScope hooks(*this);
    record->finishing = true;
    // SpawnActorDeferred 뒤에 필드로 바로 쓴 값(복제의 첫 값)은 장부 사본에 아직 없다.
    SyncActorFlags(actor);

    auto finish = [this, actor](Result<bool> outcome) noexcept {
        ActorRecord* current = FindActorRecord(actor);
        if (current != nullptr) {
            current->finishing = false;
        }

        return outcome;
    };

    // Spawn 인자의 Transform을 지금 있는 root에 쓴다(17.3절 ERD196). UE 기본(MultiplyWithRoot)처럼
    // root 상대 Transform × Spawn Transform을 root의 월드 Transform으로 둔다. 표현할 수 없는
    // 합성(shear)이면 Actor를 정리하고 Spawn이 실패한다.
    auto place = [this, actor]() noexcept {
        auto placed = ApplySpawnTransform(actor);
        if (FindActorRecord(actor) == nullptr) {
            return Result<void>::Failure(ErrorCode::Destroyed);
        }

        if (!placed) {
            FailActor(actor);
        }

        return placed;
    };

    // 0) root가 이미 있으면 등록 전에 옮긴다. 물리 body·navigation이 원점에 생겼다가 옮겨지지 않게
    //    하려는 것이다(UE PostSpawnInitialize도 root를 옮긴 뒤 RegisterAllComponents를 부른다 —
    //    Actor.cpp:4303–4336).
    if (auto placed = place(); !placed) {
        return finish(Result<bool>::Failure(placed.Error()));
    }

    // 1) 이미 추가된 Component의 엔진 등록(OnRegister). 실패한 Component만 정리한다. hook이 목록을
    //    바꿀 수 있으므로 원소마다 개수를 다시 읽고 null 원소는 건너뛴다.
    for (usize index = 0;; ++index) {
        const ComponentSlot slot = ComponentSlotAt(actor, index);
        if (index >= slot.count) {
            break;
        }

        const ObjectHandle component = slot.component;
        if (component.IsNull() || IsComponentStartHeld(component)) {
            continue;
        }

        auto pending = With<Component>(component, [](Component& value) noexcept {
            return !value.registered_ && value.state_ == ComponentState::Constructed;
        });
        if (!pending || !pending.Value()) {
            continue;
        }

        if (!RegisterComponentNow(component)) {
            FailComponent(component);
        }
    }

    record = FindActorRecord(actor);
    if (record == nullptr || record->state == ActorState::PendingDestroy) {
        // 0)의 이동 통지나 OnRegister 안에서 Actor 파괴가 요청됐다. OnAwake 전이므로 OnDestroy
        // 없이 정리된다.
        return finish(Result<bool>::Failure(ErrorCode::Destroyed));
    }

    // 편집 World는 여기서부터 등록을 마친 Actor다. 아래 배치의 이동 통지가 붙인 Component도 바로
    // 등록되도록 배치 전에 적는다.
    if (!RunsGameplayHooks()) {
        record->registeredOnly = true;
    }

    // 1.5) root가 없었고 Component OnRegister가 만들었으면 지금 쓴다. 등록 hook부터 옮긴 위치를
    //      본다(두 World 같다).
    if (auto placed = place(); !placed) {
        return finish(Result<bool>::Failure(placed.Error()));
    }

    record = FindActorRecord(actor);
    if (record->state == ActorState::PendingDestroy) {
        return finish(Result<bool>::Failure(ErrorCode::Destroyed));
    }

    // Component 등록 hook(17.8절 — UE PostRegisterAllComponents). 편집 World도 부른다. 게임 World는
    // PreAwake 전이다. 마커를 먼저 두어 hook 안에서 파괴가 요청돼도 정리 때 해제 hook을 받는다.
    // 거짓이면 hook 안에서 Actor 파괴가 요청됐다(OnRegister 안 파괴와 같다 — OnDestroy 없이 정리).
    auto notifyComponentsRegistered = [this, actor]() noexcept {
        ActorRecord* current = FindActorRecord(actor);
        if (current == nullptr) {
            return false;
        }

        current->componentsRegistered = true;
        auto registeredHook = With<Actor>(
            actor, [](Actor& value) noexcept { value.OnFrameworkComponentsRegistered(); });
        (void)registeredHook;
        current = FindActorRecord(actor);
        return current != nullptr && current->state != ActorState::PendingDestroy;
    };

    // 편집 World 모드(LevelPackage 6.6절 LP-W9): 등록과 시스템 상태(렌더·물리·오디오 — OnRegister
    // 단계)까지만 하고 게임 hook(PreAwake·OnAwake·PostAwake·OnEnable)은 부르지 않는다. 깨어나지
    // 않았으므로 정리 때 OnDestroy도 받지 않는다(OnUnregister만).
    if (!RunsGameplayHooks()) {
        if (!notifyComponentsRegistered()) {
            return finish(Result<bool>::Failure(ErrorCode::Destroyed));
        }

        // Tick 설정 검증은 데이터 검증이라 편집 World도 한다(게임 경로와 같은 거부).
        auto editorSettings =
            With<Actor>(actor, [](Actor& value) noexcept { return value.tickSettings_; });
        if (!editorSettings || !IsValidTickSettings(editorSettings.Value())) {
            FailActor(actor);
            return finish(Result<bool>::Failure(ErrorCode::InvalidArgument));
        }

        // 새 객체의 생성 초기화(통로 Construct — ScriptRuntime 35장 32.110절 f3c-D2): 게임 hook은
        // 없어도 UE 생성자·construction script처럼 돈다. Faulted면 만들기 실패다.
        const bool constructed = ConstructExternalActor(actor);
        record = FindActorRecord(actor);
        if (record == nullptr) {
            return finish(Result<bool>::Failure(ErrorCode::Destroyed));
        }

        if (!constructed) {
            FailActor(actor);
            return finish(Result<bool>::Failure(ErrorCode::DependencyFailed));
        }

        if (record->state == ActorState::PendingDestroy) {
            return finish(Result<bool>::Failure(ErrorCode::Destroyed));
        }

        record->state = ActorState::Initialized;
        return finish(Result<bool>::Success(false));
    }

    if (!notifyComponentsRegistered()) {
        return finish(Result<bool>::Failure(ErrorCode::Destroyed));
    }

    // 외부 수명 통로 hook 비트를 담는다(C++ OnAwake 앞 — 그 안의 Tick 의존 선언도 실효 설정으로
    // 판정한다. Tick 실행·등록·의존 판정이 이 값 하나를 쓴다 — ScriptRuntime 11장 14절 EI3b1a).
    auto externalHooks =
        With<Actor>(actor, [](Actor& value) noexcept { return ExternalHooksOf(value); });
    record = FindActorRecord(actor);
    if (record == nullptr) {
        return finish(Result<bool>::Failure(ErrorCode::Destroyed));
    }

    record->externalHooks = externalHooks ? externalHooks.Value() : uint16{0};

    // 2) 프레임워크 PreAwake(UE PreInitializeComponents) → Actor OnAwake. PreAwake 실패는 OnAwake
    //    실패와 같다.
    auto prepared =
        With<Actor>(actor, [](Actor& value) noexcept { return value.OnFrameworkPreAwake(); });
    record = FindActorRecord(actor);
    if (record == nullptr) {
        return finish(Result<bool>::Failure(ErrorCode::Destroyed));
    }

    // PreAwake가 성공했으면 OnAwake가 실패해도 OnFrameworkEndPlay로 되돌릴 기회를 준다(PreAwake에서
    // 만든 것 — GameDirector의 GameState 등).
    record->frameworkAwake = prepared.IsOk();
    Result<void> awoke =
        prepared ? Result<void>::Success() : Result<void>::Failure(prepared.Error());
    if (prepared) {
        awoke = With<Actor>(actor, [](Actor& value) noexcept { return value.OnAwake(); });
        record = FindActorRecord(actor);
        if (record == nullptr) {
            return finish(Result<bool>::Failure(ErrorCode::Destroyed));
        }
    }

    if (!awoke) {
        // OnDestroy 없이 정리한다(awake = false). 등록된 Component는 OnUnregister를 받는다.
        FailActor(actor);
        return finish(Result<bool>::Failure(awoke.Error()));
    }

    record->awake = true;
    if (record->state == ActorState::PendingDestroy) {
        // OnAwake 안에서 스스로 파괴를 요청했다. Spawn은 성공이며 정리 단계에서 OnDestroy를 받는다.
        return finish(Result<bool>::Success(false));
    }

    // 외부 instance 수명 통로 Awake(C++ OnAwake 뒤 — ScriptRuntime 11장 14절 EI3b1a). Faulted면
    // Spawn 실패다(C++ OnAwake는 성공했으므로 정리에서 C++ OnDestroy만 받는다).
    const RuntimeExternalInstanceOps* awakeOps = nullptr;
    auto read = With<Actor>(actor, [&](Actor& value) noexcept {
        awakeOps = ExternalLifecycleOf(value, ExternalLifecycleHook::Awake);
    });
    record = FindActorRecord(actor);
    if (record == nullptr) {
        return finish(Result<bool>::Failure(ErrorCode::Destroyed));
    }

    if (read && record->externalHooks != 0) {
        ExternalLifecycleOutcome outcome = ExternalLifecycleOutcome::Done;
        if (awakeOps != nullptr) {
            ExternalLifecycleCall call = ExternalCall(ExternalLifecycleHook::Awake);
            call.fresh = !record->decoded;
            call.spawning = true;
            outcome = RunExternalLifecycle(actor, *awakeOps, call);
        }

        record = FindActorRecord(actor);
        if (record == nullptr) {
            return finish(Result<bool>::Failure(ErrorCode::Destroyed));
        }

        if (outcome == ExternalLifecycleOutcome::Faulted) {
            FailActor(actor);
            return finish(Result<bool>::Failure(ErrorCode::DependencyFailed));
        }

        record->externalAwake = true;
        if (record->state == ActorState::PendingDestroy) {
            return finish(Result<bool>::Success(false));
        }
    }

    auto settings = With<Actor>(actor, [](Actor& value) noexcept { return value.tickSettings_; });
    if (!settings || !IsValidTickSettings(settings.Value())) {
        FailActor(actor);
        return finish(Result<bool>::Failure(ErrorCode::InvalidArgument));
    }

    // 3) 등록할 때 root가 없었으면 Actor OnAwake가 만든 root에 지금 쓴다. Component OnAwake 전이다
    //    (constraint frame처럼 OnAwake가 월드 위치를 읽는다).
    if (auto placed = place(); !placed) {
        return finish(Result<bool>::Failure(placed.Error()));
    }

    // 4) Component를 Actor 단계까지 진행한다(OnAwake 중 추가된 Component의 OnRegister 포함). spawn
    //    묶음 안 Component의 외부 통로 fault는 Spawn 실패다(SL 5.1절 SD43 — 레벨 배치 객체는 그
    //    Component만 제거).
    const bool componentFault = AdvanceComponents(actor);

    record = FindActorRecord(actor);
    if (record != nullptr && componentFault && InSpawnBundle(*record)) {
        FailActor(actor);
        return finish(Result<bool>::Failure(ErrorCode::DependencyFailed));
    }

    if (record == nullptr || record->state == ActorState::PendingDestroy) {
        return finish(Result<bool>::Success(false));
    }

    // 4.5) 막힌 자리면 옮기거나 만들지 않는다(UE PostActorConstruction — InitializeComponents와
    //      PostInitializeComponents 사이). 모든 body가 있고, 자리를 읽는 Possess는 아직이다.
    if (auto settled = SettleSpawnedActor(actor, record->spawnCollision); !settled) {
        FailActor(actor);
        return finish(Result<bool>::Failure(settled.Error()));
    }

    record = FindActorRecord(actor);
    if (record == nullptr || record->state == ActorState::PendingDestroy) {
        return finish(Result<bool>::Success(false));
    }

    // 5) 프레임워크 PostAwake(UE PostInitializeComponents — 모든 Component OnAwake 뒤). 실패하면
    //    Spawn이 실패하고, OnAwake가 성공했으므로 정리에서 OnDestroy를 받는다.
    auto posted =
        With<Actor>(actor, [](Actor& value) noexcept { return value.OnFrameworkPostAwake(); });
    record = FindActorRecord(actor);
    if (record == nullptr) {
        return finish(Result<bool>::Failure(ErrorCode::Destroyed));
    }

    if (!posted) {
        FailActor(actor);
        return finish(Result<bool>::Failure(posted.Error()));
    }

    if (record->state == ActorState::PendingDestroy) {
        return finish(Result<bool>::Success(false));
    }

    // 켜기 단계가 남았다(finishing은 ActivateActor가 끈다 — Actor 묶음 편입은 구간의 모든 Actor를
    // 깨운 뒤 켠다, Docs/Design/Prefab 12.2.2절).
    return Result<bool>::Success(true);
}

Result<void> World::ActivateActor(ObjectHandle actor) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    ObjectAccessScope scope(Access());
    HookScope hooks(*this);
    record->state = ActorState::Initialized;

    // 4) 활성이면 OnEnable(Actor -> Component). 생성 중 Enable이므로 외부 통로 Faulted는 Spawn
    //    실패다(EI3b1a).
    auto enabled = With<Actor>(actor, [](Actor& value) noexcept { return value.enabled_; });
    if (enabled && enabled.Value()) {
        EnableActor(actor, true, true);
    }

    record = FindActorRecord(actor);
    if (record != nullptr && record->spawnFaulted) {
        record->spawnFaulted = false;
        record->finishing = false;
        // 생성 되돌리기다 — 편입·재생성이 Level에 먼저 기록한 WorldSettings도 정리한다(유효 것이
        // 바뀌면 그 경로가 알린다).
        const bool teardown = levelActorTeardown_;
        levelActorTeardown_ = true;
        FailActor(actor);
        levelActorTeardown_ = teardown;
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    // 시작은 World가 Playing일 때 다음 프레임 시작(또는 BeginPlay)에서 한다. 용량은 Spawn에서
    // 확보했다.
    auto queued = pendingStart_.TryPushBack(actor);
    (void)queued;
    if (ActorRecord* current = FindActorRecord(actor)) {
        current->finishing = false;
    }

    return Result<void>::Success();
}

Result<void> World::DestroyActor(ObjectHandle actor) noexcept {
    if (auto allowed = CheckEditorButtonChange("Destroying an actor"); !allowed) {
        return allowed;
    }

    // Level의 WorldSettings는 지울 수 없다(Docs/Design/WorldSettings 2.5절 — Level 파괴·World 끝이
    // 함께 정리한다).
    if (IsProtectedWorldSettings(actor)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 레벨 스크립트도 Level과 함께만 지운다 — 스크립트 진입 안이어도 요청 때 거부한다(지연 큐에
    // 넣으면 적용 때 아무도 결과를 받지 못한다 — Docs/Design/LevelScript 11.4절).
    if (IsProtectedLevelScript(actor)) {
        return RejectLevelScriptDestroy(actor);
    }

    // 스크립트 진입 안(또는 적용 중)이면 검사만 하고 스크립트 단계 끝에 적용한다(7.4절 ERD104 —
    // 그때까지 상태를 바꾸지 않는다).
    if (DefersChanges()) {
        const ActorRecord* record = FindActorRecord(actor);
        if (record == nullptr) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        if (record->state == ActorState::PendingDestroy) {
            return Result<void>::Success();
        }

        // 아직 생성 중인 대상(FinishSpawning 전·중)의 파괴는 생성 되돌리기라 즉시다("Spawn은
        // 즉시"의 짝 — SD3 밖: 같은 spawn 묶음의 다른 Awake가 잡은 참조도 바로 null이 된다).
        if (record->state == ActorState::Constructed || record->finishing) {
            return DestroyActorByGame(actor);
        }

        return DeferChange(actor, DeferredChangeKind::Destroy, true);
    }

    return DestroyActorByGame(actor);
}

Result<void> World::DestroyActor(ObjectHandle actor, ObjectSlotHold& hold) noexcept {
    if (auto allowed = CheckEditorButtonChange("Destroying an actor"); !allowed) {
        return allowed;
    }

    // 편집 전용 즉시 경로다 — 스크립트 진입 안에서는 지연 규칙과 섞이지 않게 받지 않는다(7.4절
    // ERD104).
    if (scriptEntryDepth_ != 0) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // 빈 hold만 받는다(17.7절 — 기록은 되살린 뒤 hold를 놓으므로 redo도 빈 hold다).
    if (!hold.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 이미 파괴 대기면 붙잡을 부분 트리와 정리 시점이 앞 요청으로 정해졌다.
    if (record->state == ActorState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // Level의 WorldSettings는 구조 편집·undo로도 지울 수 없다(Docs/Design/WorldSettings 2.5절).
    if (IsProtectedWorldSettings(actor)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 레벨 스크립트도 구조 편집으로 지울 수 없다(교체는 SetLevelScript — LevelScript 11.4절).
    if (IsProtectedLevelScript(actor)) {
        return RejectLevelScriptDestroy(actor);
    }

    // 펼친 prefab 인스턴스의 Actor(외부 장부 칸이 있는 실행 중 생성 Actor)는 되살리기가 영속 목록에
    // 넣어 저장 본문에 섞이고 장부 칸·앵커를 잃으므로 인스턴스 단위로 지운다(Docs/Design/Prefab
    // 14.7절). 장부 칸 없는 실행 중 spawn Actor는 여기서 막지 않는다.
    if (record->spawnedList && record->ledgerEntry != 0) {
        LogContextScope context("World", Name());
        Log::Error(LogWorld,
                   "Actor {Actor} belongs to an expanded prefab instance; delete the instance "
                   "instead ({Code})",
                   actor.slot, DiagExpandedActorHoldRejected);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return DestroyActorIntoHold(actor, hold);
}

Result<void> World::DestroyActorIntoHold(ObjectHandle actor, ObjectSlotHold& hold) noexcept {
    ObjectAccessScope scope(Access());
    Array<ObjectHandle> subtree(allocator_);
    if (auto collected = CollectSubtree(actor, subtree); !collected) {
        return collected;
    }

    auto held = objects_.HoldSlots(Access(), subtree.View());
    if (!held) {
        return Result<void>::Failure(held.Error());
    }

    // 레벨 스크립트는 간선을 먼저 끊어야 파괴할 수 있다(LevelScript 4.4절). 액터 경로는 앞에서
    // 레벨 스크립트를 거부했으므로 할 일이 없다.
    const ObjectHandle level = FindActorRecord(actor)->level;
    const bool levelScript = IsProtectedLevelScript(actor);
    if (levelScript) {
        CutLevelScriptEdge(actor);
    }

    // 실패하면 held가 소멸하며 등록을 지우고 간선을 되돌린다(아무것도 바뀌지 않는다).
    if (auto destroyed = DestroyActorByGame(actor); !destroyed) {
        if (levelScript) {
            if (auto linked = LinkLevelScript(level, actor); !linked) {
                platform::Fatal("World could not undo a level script unlink");
            }
        }

        return destroyed;
    }

    FindActorRecord(actor)->discardOnDestroy = true;
    hold = Move(held.Value());

    return Result<void>::Success();
}

bool World::HoldsHandle(const ObjectSlotHold& hold, ObjectHandle handle) noexcept {
    for (usize position = 0; position < hold.Size(); ++position) {
        if (hold.HandleAt(position) == handle) {
            return true;
        }
    }

    return false;
}

void World::DiscardRestored(ObjectHandle root) noexcept {
    Array<ObjectHandle> nodes(allocator_);
    if (auto collected = CollectSubtree(root, nodes); !collected) {
        LogContextScope context("World", Name());
        Log::Error(LogWorld,
                   "A failed restore could not list its loaded objects ({Error}); only the root is "
                   "released and clustered members may stay until their level is unloaded",
                   ErrorCodeName(collected.Error()));
        RequestDestroyOwned(root);
        return;
    }

    for (usize index = nodes.Size(); index > 0; --index) {
        RequestDestroyOwned(nodes[index - 1]);
    }
}

bool World::IsLiveSceneComponent(ObjectHandle component) noexcept {
    const ComponentRecord* record = componentRecords_.Find(component.slot);
    if (record == nullptr || record->component != component) {
        return false;
    }

    auto state = ReadComponentState(component);
    return state && state.Value() != ComponentState::PendingDestroy &&
           With<SceneComponent>(component, [](SceneComponent&) noexcept {}).IsOk();
}

uint32 World::SceneChainLength(ObjectHandle start) noexcept {
    uint32 length = 0;
    ObjectHandle current = start;
    while (!current.IsNull() && length <= SceneComponent::MaxHierarchyDepth) {
        ++length;
        auto next = With<SceneComponent>(
            current, [](SceneComponent& value) noexcept { return value.parent_; });
        current = next ? next.Value() : ObjectHandle{};
    }

    return length;
}

Result<void> World::CollectSubtree(ObjectHandle root, Array<ObjectHandle>& out) noexcept {
    const usize before = out.Size();
    if (auto pushed = out.TryPushBack(root); !pushed) {
        return pushed;
    }

    ObjectAccessScope scope(Access());
    auto alive = objects_.InspectLifecycle(Access(), root);
    if (!alive || alive.Value() != ObjectLifecycle::Alive) {
        (void)out.TryResize(before);
        return Result<void>::Failure(alive ? ErrorCode::Destroyed : alive.Error());
    }

    if (auto collected = objects_.CollectInners(Access(), root, InnerOrder::DepthFirst, out);
        !collected) {
        (void)out.TryResize(before);
        return collected;
    }

    return Result<void>::Success();
}

ObjectHandle World::FindActorByEntityId(Guid entityId) const noexcept {
    if (entityId == Guid{}) {
        return ObjectHandle{};
    }

    const ObjectHandle* found = entityIndex_.Find(entityId);
    return found != nullptr ? *found : ObjectHandle{};
}

Guid World::GetEntityId(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr ? record->entityId : Guid{};
}

Result<EntityRef> World::MakeEntityRef(Allocator& allocator, ObjectHandle target,
                                       ObjectHandle referrerLevel) noexcept {
    ObjectAccessScope scope(Access());
    // target에서 Outer를 올라가며 Actor를 찾고, 지나온 이름을 모은다(Actor 아래 객체 경로).
    ObjectHandle names[MaxEntityRefDepth];
    usize depth = 0;
    ObjectHandle current = target;
    const ActorRecord* actor = FindActorRecord(current);
    while (actor == nullptr) {
        if (depth == MaxEntityRefDepth) {
            return Result<EntityRef>::Failure(ErrorCode::InvalidArgument);
        }

        names[depth++] = current;
        auto outer = objects_.GetOuter(Access(), current);
        if (!outer) {
            return Result<EntityRef>::Failure(outer.Error());
        }

        if (outer.Value().IsNull()) {
            return Result<EntityRef>::Failure(ErrorCode::InvalidArgument);
        }

        current = outer.Value();
        actor = FindActorRecord(current);
    }

    EntityRef ref(allocator);
    if (!referrerLevel.IsNull() && referrerLevel == actor->level) {
        auto stored =
            With<Actor>(actor->handle, [](Actor& value) noexcept { return value.entityGuid_; });
        if (!stored) {
            return Result<EntityRef>::Failure(stored.Error());
        }

        ref.entity = stored.Value();
    } else {
        ref.entity = actor->entityId;
    }

    String name(allocator);
    for (usize index = depth; index > 0; --index) {
        // GetName은 out 뒤에 붙인다 — 조각마다 비운다.
        name.Clear();
        if (auto got = objects_.GetName(Access(), names[index - 1], name); !got) {
            return Result<EntityRef>::Failure(got.Error());
        }

        if (index != depth) {
            if (auto dot = ref.subPath.TryAppend(EntityRefPathSeparator); !dot) {
                return Result<EntityRef>::Failure(dot.Error());
            }
        }

        if (auto appended = ref.subPath.TryAppend(name.View()); !appended) {
            return Result<EntityRef>::Failure(appended.Error());
        }
    }

    return Result<EntityRef>::Success(Move(ref));
}

ObjectHandle World::FindLevelEntity(Guid entity, ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    if (entity == Guid{} || record == nullptr) {
        return ObjectHandle{};
    }

    const Guid local = record->instanceGuid == Guid{}
                           ? entity
                           : DeriveGuid(LevelInstanceEntityDomain, record->instanceGuid, entity);
    const ObjectHandle* found = entityIndex_.Find(local);
    if (found == nullptr) {
        return ObjectHandle{};
    }

    const ActorRecord* actor = FindActorRecord(*found);
    return actor != nullptr && actor->level == level ? *found : ObjectHandle{};
}

ObjectHandle World::Resolve(const EntityRef& ref, ObjectHandle referrerLevel) noexcept {
    if (ref.entity == Guid{}) {
        return ObjectHandle{};
    }

    ObjectHandle actor = FindLevelEntity(ref.entity, referrerLevel);
    if (actor.IsNull()) {
        actor = FindActorByEntityId(ref.entity);
        if (actor.IsNull()) {
            return ObjectHandle{};
        }
    }

    return DescendEntityPath(actor, ref.subPath.View());
}

ObjectHandle World::DescendEntityPath(ObjectHandle actor, StringView path) noexcept {
    // subPath를 이름마다 내려간다.
    ObjectAccessScope scope(Access());
    ObjectHandle current = actor;
    usize start = 0;
    while (start < path.ByteCount()) {
        usize end = start;
        while (end < path.ByteCount() && path.Data()[end] != EntityRefPathSeparator.Data()[0]) {
            ++end;
        }

        auto child = objects_.FindChild(Access(), current, path.SliceBytes(start, end - start));
        if (!child || child.Value().IsNull()) {
            return ObjectHandle{};
        }

        // 파괴된 객체도 GC가 거둘 때까지 이름으로 찾아진다. 가리키던 것이 없는 것과 같다.
        auto lifecycle = objects_.InspectLifecycle(Access(), child.Value());
        if (!lifecycle || lifecycle.Value() != ObjectLifecycle::Alive ||
            IsPendingDestroy(child.Value())) {
            return ObjectHandle{};
        }

        current = child.Value();
        start = end + 1;
    }

    return current;
}

void World::QueueEditEffect(ObjectHandle object) noexcept {
    auto queued = pendingEditEffects_.TryPushBack(object);
    if (queued) {
        return;
    }

    // 효과를 버리면 값과 상태가 갈라진 채 남는다(꺼졌다고 답하는데 Tick은 도는 Actor). 객체의
    // 비트는 켜져 있으므로 다음 flush가 모두 훑어 찾는다.
    if (!rescanEditEffects_) {
        Log::Warning(LogWorld,
                     "World {World} could not queue a deferred edit effect ({Error}); the next "
                     "flush scans every object",
                     Name(), ErrorCodeName(queued.Error()));
    }

    rescanEditEffects_ = true;
}

void World::FlushDeferredEditEffects() noexcept {
    // 처리 중 더해진 항목도 돈다(앞에서부터 — 자리 index로 걷는다).
    for (usize index = 0; index < pendingEditEffects_.Size(); ++index) {
        FlushEditEffects(pendingEditEffects_[index]);
    }

    pendingEditEffects_.Clear();
    if (rescanEditEffects_) {
        // 훑는 동안 또 넣지 못한 것은 다음 flush가 찾는다(여기서 되풀이하지 않는다).
        rescanEditEffects_ = false;
        FlushAllEditEffects();
    }
}

void World::FlushAllEditEffects() noexcept {
    // 효과의 hook이 Actor와 Component를 더하고 뺄 수 있어 자리 번호로 걷고 매번 다시 찾는다.
    for (usize slot = 0; slot < actors_.SlotCount(); ++slot) {
        const ActorRecord* record = actors_.FindAt(slot);
        if (record == nullptr) {
            continue;
        }

        const ObjectHandle actor = record->handle;
        FlushEditEffects(actor);
        for (usize index = 0;; ++index) {
            const ComponentSlot component = ComponentSlotAt(actor, index);
            if (index >= component.count) {
                break;
            }

            if (!component.component.IsNull()) {
                FlushEditEffects(component.component);
            }
        }
    }
}

void World::FlushEditEffects(ObjectHandle object) noexcept {
    uint16 bits = 0;
    const bool actor = FindActorRecord(object) != nullptr;
    auto take = [&](auto& value) noexcept {
        bits = value.pendingEditEffects_;
        value.pendingEditEffects_ = 0;
    };
    const Result<void> taken = actor ? With<Actor>(object, take) : With<Component>(object, take);
    // 파괴된 객체이거나 실행 중 API가 이미 효과를 했다.
    if (!taken || bits == 0) {
        return;
    }

    constexpr uint16 ComponentEffects =
        EditEffectBit(EditEffect::Transform) | EditEffectBit(EditEffect::AbsoluteFlags) |
        EditEffectBit(EditEffect::Visibility) | EditEffectBit(EditEffect::Rebuild) |
        EditEffectBit(EditEffect::Navigation) | EditEffectBit(EditEffect::Geometry) |
        EditEffectBit(EditEffect::Render);
    if (!actor && (bits & ComponentEffects) != 0) {
        (void)With<Component>(object,
                              [bits](Component& value) noexcept { value.ApplyEditEffects(bits); });
    }

    if ((bits & EditEffectBit(EditEffect::Enabled)) != 0) {
        // 앞 효과의 사용자 콜백이 값을 바꿨을 수 있어 적용 직전 값을 읽는다.
        bool enabled = false;
        auto read =
            actor ? With<Actor>(object, [&](Actor& value) noexcept { enabled = value.enabled_; })
                  : With<Component>(object,
                                    [&](Component& value) noexcept { enabled = value.enabled_; });
        Result<void> applied = !read   ? Result<void>::Failure(read.Error())
                               : actor ? SetActorEnabled(object, enabled)
                                       : SetComponentEnabled(object, enabled);
        if (!applied) {
            Log::Warning(LogWorld,
                         "Object #{Slot} could not apply its edited enabled state ({Error})",
                         object.slot, ErrorCodeName(applied.Error()));
        }
    }

    if ((bits & EditEffectBit(EditEffect::Ticks)) != 0) {
        RefreshTicks(object);
    }

    // Actor의 숨김·충돌 마커 편집이다(Docs/Design/WorldSettings 3.4.1절 — 위 컴포넌트 분기는
    // Actor handle을 받지 않는다).
    if (actor && (bits & EditEffectBit(EditEffect::Visibility)) != 0) {
        ApplyActorVisibility(object);
    }

    if (actor && (bits & EditEffectBit(EditEffect::ActorCollision)) != 0) {
        ApplyActorCollision(object);
    }

    // 값을 모두 고친 뒤의 모습으로 알리도록 마지막에 한다.
    if (actor && (bits & EditEffectBit(EditEffect::Navigation)) != 0) {
        (void)With<Actor>(object, [](Actor& value) noexcept { value.OnNavigationValuesEdited(); });
    }
}

bool World::IsActorHiddenInGame(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr && record->hidden;
}

bool World::IsTransientActor(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr && record->transient;
}

#if ROCKS_WITH_EDITOR_DATA
bool World::IsActorTemporarilyHiddenInEditor(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr && record->temporarilyHiddenInEditor;
}

bool World::IsEditorPreviewActor(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr && record->editorPreview;
}
#endif

bool World::IsActorCollisionEnabled(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record == nullptr || record->collisionEnabled;
}

void World::SyncActorFlags(ObjectHandle actor) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return;
    }

    (void)With<Actor>(actor, [record](Actor& value) noexcept {
        record->hidden = value.hidden_;
#if ROCKS_WITH_EDITOR_DATA
        record->temporarilyHiddenInEditor = value.temporarilyHiddenInEditor_;
#endif
        record->collisionEnabled = value.actorEnableCollision_;
        record->initialLifeSpan = value.initialLifeSpan_;
    });
}

void World::ApplyActorVisibility(ObjectHandle actor) noexcept {
    SyncActorFlags(actor);
    // UE UpdateComponentVisibility → OnActorVisibilityChanged(Actor.cpp:6352). 통지가 목록을 바꿀
    // 수 있어 자리마다 다시 읽는다.
    for (usize index = 0;; ++index) {
        const ComponentSlot slot = ComponentSlotAt(actor, index);
        if (index >= slot.count) {
            break;
        }

        (void)With<SceneComponent>(slot.component, [](SceneComponent& scene) noexcept {
            scene.NotifyVisibilityChanged();
        });
    }
}

void World::ApplyActorCollision(ObjectHandle actor) noexcept {
    SyncActorFlags(actor);
    // UE SetActorEnableCollision(Actor.cpp:5322-5340): 모든 Component에 알린 뒤 overlap을 한 번
    // 갱신한다. UE는 루트에서 하지만 Rocks Actor는 루트를 자동으로 정하지 않으므로 시작 처리의 초기
    // 겹침과 같이 이 Actor 안에서 맨 위인 SceneComponent(부모가 없거나 다른 Actor 것)마다 한다.
    for (usize index = 0;; ++index) {
        const ComponentSlot slot = ComponentSlotAt(actor, index);
        if (index >= slot.count) {
            break;
        }

        (void)With<Component>(slot.component, [](Component& component) noexcept {
            component.OnActorEnableCollisionChanged();
        });
    }

    for (usize index = 0;; ++index) {
        const ComponentSlot slot = ComponentSlotAt(actor, index);
        if (index >= slot.count) {
            break;
        }

        (void)With<SceneComponent>(slot.component, [this, actor](SceneComponent& scene) noexcept {
            const ObjectHandle parent = scene.Parent();
            auto parentOwner =
                With<Component>(parent, [](Component& value) noexcept { return value.GetOwner(); });
            if (parent.IsNull() || !parentOwner || parentOwner.Value() != actor) {
                scene.UpdateOverlaps();
            }
        });
    }
}

void World::ForgetEntityId(const ActorRecord& record) noexcept {
    // 같은 값으로 이어받아 새로 만든 Actor의 항목을 지우지 않게 handle이 같을 때만 뺀다.
    const ObjectHandle* found = entityIndex_.Find(record.entityId);
    if (found != nullptr && *found == record.handle) {
        entityIndex_.Erase(record.entityId);
    }
}

Result<void> World::DestroyActorByGame(ObjectHandle actor) noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    const bool reports = saveSource_ != nullptr && record != nullptr && record->fromLevel &&
                         record->state != ActorState::PendingDestroy;
    const Guid entity = reports ? record->entityId : Guid{};
    const bool onClients = reports && TellsClientsOfDestroy(actor);
    auto destroyed = DestroyActorFor(actor, EndPlayReason::Destroyed);
    if (destroyed && reports) {
        saveSource_->OnActorDestroyed(*this, actor, entity, onClients);
    }

    return destroyed;
}

Result<void> World::DestroyActorFor(ObjectHandle actor, EndPlayReason reason) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 이미 파괴 대기면 먼저 정한 이유를 유지한다(17.2절).
    if (record->state == ActorState::PendingDestroy) {
        return Result<void>::Success();
    }

    // Level의 WorldSettings는 전체 정리·Level 파괴·World API 밖 파괴 복구만 지운다(Docs/Design/
    // WorldSettings 2.5절 — 수명 만료 등 다른 내부 경로도 막는다).
    if (!levelActorTeardown_ && IsProtectedWorldSettings(actor)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 레벨 스크립트도 같은 허용 마커만 지운다(수명 만료·KillZ 등 — LevelScript 11.4절).
    if (!levelActorTeardown_ && IsProtectedLevelScript(actor)) {
        return RejectLevelScriptDestroy(actor);
    }

    // 자식 Actor를 먼저 넣는다(47.4절). Actor는 넣은 순서로 정리되므로 부모를 정리할 때는 떼어
    // 옮길 자식이 없다. 컴포넌트만 없앨 때는 컴포넌트가 Actor보다 먼저 정리되어, 파괴 대기인 자식의
    // 루트가 같은 round 안에서 잠깐 위 부모로 옮겨 붙는다(FlushDestroyRound).
    DestroyChildActorsOf(actor, reason);
    // 용량은 Spawn에서 확보했다.
    auto queued = destroyActors_.TryPushBack(actor);
    if (!queued) {
        return queued;
    }

    // 허용된 레벨 스크립트 파괴는 모두 여기서 Level의 강한 간선을 끊는다(회수를 막지 않게 —
    // LevelScript 4.4절).
    CutLevelScriptEdge(actor);

    ObjectAccessScope scope(Access());
    JudgeEntityLinksTo(record->entityId);
    if (const Guid entity = FindStandInEntity(actor); entity != Guid{}) {
        JudgeEntityLinksTo(entity);
    }

    record->state = ActorState::PendingDestroy;
    record->endReason = reason;
    EndSavedChild(*record);
    ForgetChildActor(*record);
    ++moveMarks_;
    placedRevision_ += record->fromLevel ? 1 : 0;
    // 파괴는 프레임 끝까지 미뤄지지만 Entity 색인에서는 요청 때 뺀다 — 같은 값으로 다시 만들기(삭제
    // undo·Unpack 되돌리기)가 그 사이에 와도 겹치지 않게(Docs/Design/WorldEditing.ko.md 2.3절).
    ForgetEntityId(*record);
    // 실행 중 Tick에서도 즉시 빠진다(스케줄러가 저장소 정리를 단계 경계까지 미룬다).
    UnregisterTicks(record->ticks);
    for (usize index = 0;; ++index) {
        const ComponentSlot slot = ComponentSlotAt(actor, index);
        if (index >= slot.count) {
            break;
        }

        const ObjectHandle component = slot.component;
        if (component.IsNull()) {
            continue;
        }

        UnregisterTickFunctions(component);
        auto marked = With<Component>(component, [this, reason](Component& value) noexcept {
            // 먼저 단독 파괴가 요청된 Component는 그 이유를 유지한다(17.2절).
            if (value.state_ != ComponentState::PendingDestroy) {
                value.endReason_ = reason;
            }
            value.state_ = ComponentState::PendingDestroy;
            UnregisterTicks(value.ticks_);
        });
        (void)marked;
    }

    return Result<void>::Success();
}

void World::DestroyAllActors(EndPlayReason reason) noexcept {
    // EndPlay·Shutdown·초기화 실패 경로다. 정리 hook의 지연 변경(hook이 Spawn한 Actor에 낸 것
    // 포함)을 끝에 버린다(7.4절 ERD104).
    ChangeTermination termination(*this);
    // 세 단계로 정리한다(Docs/Design/WorldSettings 2.4절 "늘 하나"): 다른 Actor → persistent가
    // 아닌 Level의 WorldSettings → persistent Level의 것. 단계마다 flush하므로 앞 단계의 정리
    // hook은 아직 남은 WorldSettings를 유효 것으로 본다(주 Level의 것이 정리될 때는 persistent
    // 것). 파괴 대기 표시는 hook을 부르지 않으므로 단계마다 Actor 수에 비례한다. 첫 단계에서는
    // Level마다 레벨 스크립트를 먼저 큐에 넣는다 — 같은 flush 안에서 다른 Actor보다 먼저 정리된다
    // (Docs/Design/LevelScript 11.6절). 간선 끊기는 레코드만 고치고 levels_ 길이는 그대로다.
    const bool scriptTeardown = levelActorTeardown_;
    levelActorTeardown_ = true;
    for (usize index = 0; index < levels_.Size(); ++index) {
        const ObjectHandle script = levels_[index].levelScript;
        if (!script.IsNull()) {
            auto destroyed = DestroyActorFor(script, reason);
            (void)destroyed;
        }
    }

    levelActorTeardown_ = scriptTeardown;
    // 위에서 큐에 넣지 못한 레벨 스크립트(할당 실패)는 여기서 다시 보호 Warning을 내지 않는다.
    for (const ActorRecord& record : actors_) {
        if (record.state != ActorState::PendingDestroy &&
            !IsProtectedWorldSettings(record.handle) && !IsProtectedLevelScript(record.handle)) {
            auto destroyed = DestroyActorFor(record.handle, reason);
            (void)destroyed;
        }
    }

    FlushDestroys();
    const bool teardown = levelActorTeardown_;
    levelActorTeardown_ = true;
    for (const bool persistentPass : {false, true}) {
        for (const ActorRecord& record : actors_) {
            if (record.state != ActorState::PendingDestroy &&
                IsProtectedWorldSettings(record.handle) &&
                (record.level == persistentLevel_) == persistentPass) {
                auto destroyed = DestroyActorFor(record.handle, reason);
                (void)destroyed;
            }
        }

        FlushDestroys();
    }

    levelActorTeardown_ = teardown;
    // 설정이 모두 정리됐으므로 값을 다시 읽는다(Docs/Design/WorldSettings 3.4.2절 5항 — 유효 것이
    // 없어 기본값). 전체 정리는 listener에 알리지 않는다(2.7절). 초기화 실패 되돌림은 Initialized
    // 상태라 알림 함수를 거치지 않고 직접 맞춘다.
    notifiedWorldSettings_ = WorldSettingsActor();
    RefreshWorldSettingsValues();
}

bool World::JoinsCluster(ConstructionContext& transaction, ObjectHandle object) noexcept {
    auto type = transaction.AcquireType(object);
    return type && type.Value().Ops().completeFieldLayout;
}

} // namespace rocks
