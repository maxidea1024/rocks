#include "WorldInternal.h"
#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/InsertOutcome.h>
#include <Object/ConstructionContext.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/LevelTransform.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <World/WorldSaveSource.h>

// 레벨 편입이다(Docs/Design/EngineRuntime 29절): 로드한 Level 그래프를 장부에 넣고 수명 단계로
// 진행한다. 순서: 검증(바꾸지 않음) → 용량 → 장부·타입 규칙(실패하면 되돌림) → 정리 → 부착
// 재구성 → 수명.
namespace rocks {

Result<LevelAdoption> World::AdoptLevel(RootRef<Object>&& loaded,
                                        LevelAdoptOptions&& options) noexcept {
    // 예약한 Level의 편입이 실패하면 예약도 풀린다(Docs/Design/WorldSettings 2.4절).
    const ObjectHandle level = loaded.Handle();
    auto adopted = AdoptLevelInternal(Move(loaded), Move(options));
    if (!adopted && !reservedLevel_.IsNull() && reservedLevel_ == level) {
        ReleaseMainLevelReservation();
    }

    return adopted;
}

Result<LevelAdoption> World::AdoptLevelInternal(RootRef<Object>&& loaded,
                                                LevelAdoptOptions&& options) noexcept {
    RootRef<Object> root = Move(loaded);
    if (!CanMutate()) {
        return Result<LevelAdoption>::Failure(
            state_ == WorldState::Created ? ErrorCode::InvalidArgument : ErrorCode::ShuttingDown);
    }

    // hook 안은 Busy다. Tick의 레벨 편입 엔진 단계 콜백 안만 받는다(15.4절 ERD169).
    if (!CanAdoptLevelNow()) {
        return Result<LevelAdoption>::Failure(ErrorCode::Busy);
    }

    if (auto allowed = CheckEditorButtonChange("Adopting a level"); !allowed) {
        return Result<LevelAdoption>::Failure(allowed.Error());
    }

    const ObjectHandle level = root.Handle();
    ObjectAccessScope scope(Access());
    auto unadopted =
        With<Level>(level, [](Level& value) noexcept { return value.world_ == nullptr; });
    if (!unadopted) {
        return Result<LevelAdoption>::Failure(unadopted.Error());
    }

    if (!unadopted.Value() || FindLevelRecord(level) != nullptr) {
        return Result<LevelAdoption>::Failure(ErrorCode::AlreadyExists);
    }

    // 레벨 Transform(Docs/Design/Prefab 16.42.2절 T3 — 바꾸기 전): 받을 수 없는 값과 주 Level의
    // Transform은 받지 않는다(UE 주 레벨에는 Transform이 없다).
    const bool moved = !IsIdentityLevelTransform(options.levelTransform);
    if (!IsAcceptableLevelTransform(options.levelTransform)) {
        Log::Error(LogWorld, "Level adoption rejected: the level transform is not finite, its "
                             "rotation is not a unit quaternion, or a scale component is zero");
        return Result<LevelAdoption>::Failure(ErrorCode::InvalidArgument);
    }

    if (moved && options.main) {
        Log::Error(LogWorld,
                   "Level adoption rejected: the main level cannot be adopted with a level "
                   "transform");
        return Result<LevelAdoption>::Failure(ErrorCode::InvalidArgument);
    }

    // 스트리밍 셀(Docs/Design/WorldStreaming 4.3.1절): 주 Level의 일부라 제 자리에 단독으로만 온다.
    if (options.streamingCell != NoStreamingCell &&
        (options.streamingCell < 0 || options.main || moved || options.levelAsset.IsNull() ||
         options.levelInstanceGuid != Guid{})) {
        Log::Error(LogWorld, "Level adoption rejected: a streaming cell needs a valid cell index "
                             "and a level asset, and cannot be a main level, a level instance or "
                             "a moved level");
        return Result<LevelAdoption>::Failure(ErrorCode::InvalidArgument);
    }

    // 함께 읽은 조명 결과는 자료 에셋을 대신하고, Level 인스턴스의 결과는 주 Level에
    // 있다(Docs/Design/Ignis 14.17.6절).
    if (options.lightingPayload &&
        (!options.lightingData.IsNull() || options.levelInstanceGuid != Guid{})) {
        Log::Error(LogWorld, "Level adoption rejected: a lighting payload cannot be combined with "
                             "a lighting data asset or a level instance");
        return Result<LevelAdoption>::Failure(ErrorCode::InvalidArgument);
    }

    LevelAdoption report;
    report.level = level;

    // --- 1·2. 검증과 용량(바꾸지 않는다 — 29.2절 2·4) ---
    // 실행 중 생성 목록은 저장되지 않으므로 로드한 Level에는 비어 있다(코드로 채운 Level은
    // 받지 않는다 — 그 Actor는 장부에 들지 않는다).
    auto spawnedEmpty =
        With<Level>(level, [](Level& value) noexcept { return value.spawnedActors_.IsEmpty(); });
    if (!spawnedEmpty || !spawnedEmpty.Value()) {
        return Result<LevelAdoption>::Failure(ErrorCode::InvalidArgument);
    }

    Array<ObjectHandle> listed(allocator_);
    auto copied =
        With<Level>(level, [&](Level& value) noexcept { return listed.TryAppend(value.Actors()); });
    if (!copied) {
        return Result<LevelAdoption>::Failure(copied.Error());
    }

    // null 원소는 정리 단계에서 순서를 지키며 뺀다(29.2절 3).
    Array<ObjectHandle> actors(allocator_);
    usize levelNulls = 0;
    for (const ObjectHandle actor : listed) {
        if (actor.IsNull()) {
            ++levelNulls;
        } else if (auto pushed = actors.TryPushBack(actor); !pushed) {
            return Result<LevelAdoption>::Failure(pushed.Error());
        }
    }

    // WorldSettings 규칙(Docs/Design/WorldSettings 2.3·2.4절): 둘 이상이면 받지 않는다(수리는 편입
    // 전 단계다). 주 Level은 정확히 하나가 있어야 하고 World마다 하나이며, 예약이 있으면 그
    // Level만 주 편입할 수 있다. 예약한 Level을 주가 아니게 편입할 수는 없다.
    auto listedSettings = FindListedWorldSettings(level);
    if (!listedSettings) {
        return Result<LevelAdoption>::Failure(listedSettings.Error());
    }

    if (listedSettings.Value().count > 1 || (options.main && listedSettings.Value().count != 1)) {
        LogContextScope context("World", Name());
        Log::Error(LogWorld,
                   "Cannot adopt a level with {Count} WorldSettings actors (a level needs at most "
                   "one, a main level exactly one)",
                   listedSettings.Value().count);
        return Result<LevelAdoption>::Failure(ErrorCode::InvalidArgument);
    }

    if (options.main &&
        (!mainLevel_.IsNull() || (!reservedLevel_.IsNull() && reservedLevel_ != level))) {
        return Result<LevelAdoption>::Failure(ErrorCode::AlreadyExists);
    }

    if (!options.main && reservedLevel_ == level) {
        return Result<LevelAdoption>::Failure(ErrorCode::InvalidArgument);
    }

    detail::ActorBatch batch(allocator_);
    batch.level = level;
    batch.instanceGuid = options.levelInstanceGuid;
    batch.clustered = options.clustered;
    batch.fromLevel = true;
    batch.levelBody = true;
    batch.skippedObjects = static_cast<uint32>(levelNulls);
    if (auto collected = CollectActorBatch(batch, actors.View()); !collected) {
        return Result<LevelAdoption>::Failure(collected.Error());
    }

    // 건너뛴 component의 빈 원소는 본문을 읽을 때 이미 지워지므로 세어도 나오지 않는다.
    if (batch.skippedObjects < options.skippedObjects) {
        batch.skippedObjects = options.skippedObjects;
    }

    // 레벨 스크립트(Docs/Design/LevelScript 11.5절 — 바꾸지 않는다): 많아야 하나, Level의
    // levelScript와 같고 충돌체가 없어야 한다.
    auto levelScript = CheckAdoptedLevelScript(batch);
    if (!levelScript) {
        return Result<LevelAdoption>::Failure(levelScript.Error());
    }

    if (!levels_.TryEnsureCapacity(levels_.Size() + 1)) {
        return Result<LevelAdoption>::Failure(ErrorCode::OutOfMemory);
    }

    // --- 3. 장부·타입 규칙(29.2절 4 — 실패하면 되돌려 아무것도 바꾸지 않는다) ---
    auto pinned = objects_.TryPin<Level>(Access(), level);
    if (!pinned) {
        return Result<LevelAdoption>::Failure(pinned.Error());
    }

    if (auto indexed = levelSlots_.Insert(level.slot, 0); !indexed) {
        return Result<LevelAdoption>::Failure(indexed.Error());
    }

    // 용량을 위에서 확보했으므로 실패하지 않는다.
    auto levelEntry = levels_.TryEmplaceBack();
    levelEntry.Value()->root = Move(pinned.Value());
    levelEntry.Value()->handle = level;
    // 레벨 인스턴스 Guid다(같은 레벨 패키지 안 참조를 이 인스턴스 안으로 푼다 —
    // WorldEditing 2.5절).
    levelEntry.Value()->instanceGuid = options.levelInstanceGuid;
    levelEntry.Value()->levelAsset = options.levelAsset;
    levelEntry.Value()->streamingCell = options.streamingCell;
    levelEntry.Value()->baseNavigation =
        options.streamingCell == NoStreamingCell || options.baseNavigation;
    levelEntry.Value()->hasNetKey = options.hasNetKey;
    levelEntry.Value()->lightingData = options.lightingData;
    // 허용 오차 안의 값은 정확한 항등으로 둔다(GetLevelTransform을 보는 쪽 판정이 갈리지 않게).
    levelEntry.Value()->levelTransform = moved ? options.levelTransform : Transform{};
    levelEntry.Value()->clustered = options.clustered;
    levelEntry.Value()->worldSettings = listedSettings.Value().first;
    levelEntry.Value()->levelScript = levelScript.Value();
    root.Reset();
    (void)With<Level>(level, [this](Level& value) noexcept {
        value.world_ = this;
        value.persistent_ = false;
    });

    // 실패하면 Level 레코드도 되돌린다. Level 배열에 레코드 없는 Actor가 남으면 파괴 경로가
    // Fatal이므로 DestroyLevel을 쓰지 않는다. 정리는 아직 하지 않았으므로 그래프는 그대로다.
    if (auto recorded = RecordActorBatch(batch); !recorded) {
        (void)With<Level>(level, [](Level& value) noexcept { value.world_ = nullptr; });
        levelSlots_.Erase(level.slot);
        (void)levels_.TryRemoveAt(levels_.Size() - 1);
        return Result<LevelAdoption>::Failure(recorded.Error());
    }

    report.actors = static_cast<uint32>(batch.actors.Size());
    report.droppedEntries = batch.droppedEntries + static_cast<uint32>(levelNulls);
    report.brokenLinks = batch.brokenLinks;

    // --- 4. Level 배열 정리(29.2절 3 — 순서를 지킨다) ---
    // 관찰자 없는 World registry의 참조 API는 할당하지 않아 여기서는 실패하지 않는다. 실패하면
    // 장부가 그래프와 어긋나므로 Fatal로 막는다.
    if (levelNulls != 0) {
        auto compacted = With<Level>(level, [&](Level& value) noexcept -> Result<void> {
            for (usize removed = 0; removed < levelNulls; ++removed) {
                if (auto erased =
                        objects_.RemoveReference(Access(), level, value.actors_, ObjectHandle{});
                    !erased) {
                    return erased;
                }
            }

            return Result<void>::Success();
        });
        if (!compacted) {
            platform::Fatal("Level adoption could not remove a null actor entry");
        }
    }

    // 성공이 확정됐다. 살려 둘 것을 Level 레코드로 옮긴다(실패 경로에서는 호출자 소유로 남는다).
    if (LevelRecord* adoptedRecord = FindLevelRecord(level); adoptedRecord != nullptr) {
        adoptedRecord->keepAlive = Move(options.keepAlive);
        adoptedRecord->lightingPayload = Move(options.lightingPayload);
    }

    // 레벨 Transform을 옮긴다(Docs/Design/Prefab 16.42.2절 T2 — 내비게이션·레벨 listener·부착
    // 재구성 앞, 등록 전이라 알림 없이 relative를 바꾼다).
    if (moved) {
        ApplyLevelTransformToBatch(batch, options.levelTransform);
    }

    // 주 Level이 된다(예약이 있었으면 풀린다 — 예약한 handle과 같은 WorldSettings라 유효 것은
    // 그대로다). 레벨 listener가 Adopted 안에서 MainLevel()로 주 Level을 알아보도록 알림 앞에서
    // 정한다(Docs/Design/Ignis 14.6.8절 — 볼륨 isBase). WorldSettings FinishSpawning과 유효 바뀜
    // 알림은 아래 그래프를 고친 뒤 그대로다(Docs/Design/WorldSettings 2.5절).
    if (options.main) {
        mainLevel_ = level;
        reservedLevel_ = {};
        reservedWorldSettings_ = {};
    }

    // 내비게이션에 레벨 데이터를 넘긴다(Docs/Design/Navigation 5.4절 — 편입이 확정된 뒤, Actor 시작
    // 앞. 데이터가 없어도 부른다).
    if (navigationSystem_ != nullptr) {
        navigationSystem_->OnLevelAdopting(level, options.navigationData);
    }

    // --- 5. Actor 정리·부착 재구성(29.2절 3·5) ---
    // Placed는 레벨 listener보다 앞이다. 네트워킹이 여기서 저장된 값을 담아 두고 나중에 견준다.
    // listener가 바꾼 뒤에 담으면 바뀐 것을 찾지 못해 클라이언트에 보내지 않는다(Docs/Design/
    // GameNetworking 6.55절).
    RebuildActorBatchGraph(batch);
    AnnouncePlacedNetActors(batch);

    // 레벨 listener도 Actor 시작 앞이다(Docs/Design/Ignis 14.6.6절 — 조명 등록부가 자료를 올린다).
    // 알린 Level만 Removing을 받는다.
    if (LevelRecord* announced = FindLevelRecord(level); announced != nullptr) {
        announced->announced = true;
    }

    NotifyLevelListeners(level, LevelChange::Adopted);
    ReceiveSavedActorState(batch);

    // 그래프를 고친 뒤 WorldSettings를 다른 Actor보다 먼저 FinishSpawning하고 알린 뒤 나머지를
    // 깨운다 — 배치 Actor의 OnAwake가 맵의 값을 본다(Docs/Design/WorldSettings 2.5절).
    uint32 settingsFailed = 0;
    const ObjectHandle settings = listedSettings.Value().first;
    if (const ActorRecord* settingsRecord = FindActorRecord(settings);
        settingsRecord != nullptr && settingsRecord->state == ActorState::Constructed) {
        if (!FinishSpawning(settings)) {
            settingsFailed = 1;
        }
    }

    if (options.main) {
        NotifyWorldSettingsIfChanged();
    }

    // --- 6. 수명(29.2절 6) — WorldSettings → 나머지 Actor → 레벨 스크립트(LevelScript 11.5절) ---
    report.failedActors = FinishActorBatchLifetimes(batch) + settingsFailed;
    // 배치 펼치기·참조 되살리기가 뒤따르는 호출자(AdoptPreparedLevel)는 미루고 그 뒤에 깨운다.
    if (!options.deferLevelScript && !levelScript.Value().IsNull()) {
        if (!FinishLevelScript(level)) {
            ++report.failedActors;
        }
    }

    return Result<LevelAdoption>::Success(report);
}

Result<void> World::CollectActorBatch(detail::ActorBatch& batch,
                                      Span<const ObjectHandle> actors) noexcept {
    using detail::BatchActor;
    using detail::BatchComponent;
    for (const ObjectHandle actor : actors) {
        // 한 Actor가 배열에 두 번 있으면 장부가 둘로 갈라진다(29.2절 2).
        auto seen = batch.actorSlots.Insert(actor.slot, static_cast<uint32>(batch.actors.Size()));
        if (!seen) {
            return Result<void>::Failure(seen.Error());
        }

        if (seen.Value() != InsertOutcome::Inserted) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        BatchActor entry;
        entry.handle = actor;
        entry.firstComponent = batch.components.Size();
        Array<ObjectHandle> owned(allocator_);
        ObjectHandle rootComponent;
        auto read = With<Actor>(actor, [&](Actor& value) noexcept -> Result<void> {
            if (value.world_ != nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            rootComponent = value.RootComponent();
            entry.entityGuid = value.entityGuid_;
            entry.levelScript = value.IsLevelScript();
            return owned.TryAppend(value.Components());
        });
        if (!read) {
            return Result<void>::Failure(read.Error() == ErrorCode::OutOfMemory
                                             ? ErrorCode::OutOfMemory
                                             : ErrorCode::InvalidArgument);
        }

        entry.clearRoot = !rootComponent.IsNull();
        entry.root = rootComponent;
        for (const ObjectHandle component : owned) {
            if (component.IsNull()) {
                entry.hasNull = true;
                ++batch.droppedEntries;
                ++batch.skippedObjects;
                continue;
            }

            if (component == rootComponent) {
                entry.clearRoot = false;
            }

            BatchComponent adopted;
            adopted.handle = component;
            adopted.actor = actor;
            auto checked = With<Component>(
                component, [](Component& value) noexcept { return value.world_ == nullptr; });
            if (!checked || !checked.Value()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            // Component의 Outer는 그 목록을 가진 Actor다(Docs/Design/Prefab 10.7절 —
            // AddComponent·선언 subobject가 같은 규칙으로 만든다).
            auto outer = objects_.GetOuter(Access(), component);
            if (!outer || outer.Value() != actor) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            auto scene = With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
                adopted.parent = value.attachParent_.Handle();
                adopted.staticMobility = value.mobility_ == ComponentMobility::Static;
                return value.relative_.IsValid();
            });
            if (scene) {
                adopted.scene = true;
                if (!scene.Value()) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                // 묶음에 광원이 하나라도 있는지만 본다.
                batch.hasLight =
                    batch.hasLight ||
                    With<LightComponent>(component, [](LightComponent&) noexcept {}).IsOk();
            }

            auto inserted = batch.componentIndex.Insert(
                component.slot, static_cast<uint32>(batch.components.Size()));
            if (!inserted) {
                return Result<void>::Failure(inserted.Error());
            }

            // 한 Component가 두 번 나온다(두 Actor 또는 한 Actor에 두 번).
            if (inserted.Value() != InsertOutcome::Inserted) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto pushed = batch.components.TryPushBack(adopted); !pushed) {
                return pushed;
            }
        }

        entry.componentCount = batch.components.Size() - entry.firstComponent;
        if (entry.clearRoot) {
            ++batch.droppedEntries;
            ++batch.brokenLinks;
        }

        if (auto pushed = batch.actors.TryPushBack(entry); !pushed) {
            return pushed;
        }
    }

    // 부착 부모가 묶음의 SceneComponent가 아니거나 Static 자식이 Static이 아닌 부모에 붙었으면
    // 끊는다(29.2절 2 — ERD59, UE AttachToComponent의 Mobility 규칙). 구조 복원은 묶음 밖 부모가
    // 이 World 장부의 SceneComponent면 잇는다(RocksStrata 17.7절 — 삭제 전 부착으로 되돌린다).
    // 순환은 거부한다.
    for (BatchComponent& component : batch.components) {
        if (component.parent.IsNull()) {
            continue;
        }

        const uint32* parentIndex = batch.componentIndex.Find(component.parent.slot);
        const bool inside =
            parentIndex != nullptr && batch.components[*parentIndex].handle == component.parent;
        bool parentScene = inside && batch.components[*parentIndex].scene;
        bool parentStatic = inside && batch.components[*parentIndex].staticMobility;
        if (!inside && batch.restore && component.scene) {
            if (IsLiveSceneComponent(component.parent)) {
                auto mobility =
                    With<SceneComponent>(component.parent, [](SceneComponent& value) noexcept {
                        return value.mobility_ == ComponentMobility::Static;
                    });
                if (mobility) {
                    parentScene = true;
                    parentStatic = mobility.Value();
                    component.externalParent = true;
                }
            }
        }

        const bool foreign = !component.scene || !parentScene;
        const bool mobilityViolation = !foreign && component.staticMobility && !parentStatic;
        if (foreign || mobilityViolation) {
            component.parent = ObjectHandle{};
            component.externalParent = false;
            ++batch.droppedEntries;
            ++batch.brokenLinks;
        }
    }

    // 구간(Actor 묶음 편입 — Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.6절): 최상위 root(부착 부모가
    // 묶음 안에 없는 Actor root)의 구움을 계산하고 바깥 부착 부모를 잇는다. 바꾸지 않는다(쓰기는
    // 편입이 레코드 뒤에 한다).
    if (auto grouped = CollectActorGroups(batch); !grouped) {
        return grouped;
    }

    // 묶음 밖 부모(구조 복원·구간 부착 부모)는 이미 있는 계층이라 새 Component를 담지 않는다 —
    // 순환은 볼 필요가 없고 그 사슬 길이만 깊이에 더한다.
    for (const BatchComponent& component : batch.components) {
        ObjectHandle current = component.parent;
        uint32 depth = 0;
        while (!current.IsNull()) {
            if (current == component.handle || depth >= SceneComponent::MaxHierarchyDepth) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const uint32* next = batch.componentIndex.Find(current.slot);
            if (next == nullptr || batch.components[*next].handle != current) {
                depth += SceneChainLength(current);
                if (depth > SceneComponent::MaxHierarchyDepth) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                break;
            }

            current = batch.components[*next].parent;
            ++depth;
        }
    }

    // 영속 Entity ID(Docs/Design/WorldEditing.ko.md 2.3절 — 바꾸지 않는다): 값이 없는 Actor는
    // CorruptData, 이 묶음이나 World에 같은 Entity ID가 있으면 AlreadyExists다. 조용히 새로
    // 발급하지 않는다(WE-D3 — 인스턴스 Guid 없이 같은 레벨을 두 번 편입하는 실수를 드러낸다).
    {
        HashMap<Guid, uint32> adoptedIds(allocator_);
        for (usize position = 0; position < batch.actors.Size(); ++position) {
            BatchActor& actor = batch.actors[position];
            if (!batch.entityIds.IsEmpty()) {
                // Actor 묶음 편입은 호출자가 레벨 지역 Entity ID를 정한다(프리팹 파생 ID — 12.4절).
                // 레벨 인스턴스 Level이면 본문 편입과 같이 유도한다(Prefab 14.7절).
                const Guid local = batch.entityIds[position];
                if (local == Guid{}) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                actor.entityId =
                    batch.instanceGuid == Guid{}
                        ? local
                        : DeriveGuid(LevelInstanceEntityDomain, batch.instanceGuid, local);
            } else if (actor.entityGuid == Guid{}) {
                Log::Error(LogWorld, "Actor adoption rejected: actor {Index} has no entity guid",
                           position);
                return Result<void>::Failure(ErrorCode::CorruptData);
            } else {
                actor.entityId = batch.instanceGuid == Guid{}
                                     ? actor.entityGuid
                                     : DeriveGuid(LevelInstanceEntityDomain, batch.instanceGuid,
                                                  actor.entityGuid);
            }

            auto seen = adoptedIds.Insert(actor.entityId, static_cast<uint32>(position));
            if (!seen) {
                return Result<void>::Failure(seen.Error());
            }

            if (seen.Value() != InsertOutcome::Inserted || entityIndex_.Contains(actor.entityId)) {
                Log::Error(LogWorld,
                           "Actor adoption rejected: actor {Index} repeats an entity id already "
                           "in the level or the world (adopt the level as an instance to place "
                           "it more than once)",
                           position);
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }
        }
    }

    // 용량(뒤 단계가 할당 실패로 멈추지 않게 — 29.2절 4).
    const usize actorTotal = actors_.Size() + batch.actors.Size();
    const usize componentTotal = componentCount_ + batch.components.Size();
    if (!pendingStart_.TryEnsureCapacity(actorTotal) ||
        !destroyActors_.TryEnsureCapacity(actorTotal) ||
        !destroyComponents_.TryEnsureCapacity(componentTotal) ||
        !pendingComponentStart_.TryEnsureCapacity(componentTotal) ||
        !entityIndex_.Reserve(entityIndex_.Count() + batch.actors.Size()) ||
        !batch.createdSlots.TryEnsureCapacity(batch.actors.Size()) ||
        !ReserveDeferredChanges(batch.actors.Size() + batch.components.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 부모마다 자식 수를 세어 자식 목록 용량을 먼저 늘린다(부착 재구성이 실패하지 않게 — 묶음 밖
    // 부모 포함).
    HashMap<uint32, uint32> childCounts(allocator_);
    Array<ObjectHandle> parents(allocator_);
    for (const BatchComponent& component : batch.components) {
        if (component.parent.IsNull()) {
            continue;
        }

        if (uint32* count = childCounts.Find(component.parent.slot)) {
            ++*count;
            continue;
        }

        if (auto inserted = childCounts.Insert(component.parent.slot, 1u); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (auto pushed = parents.TryPushBack(component.parent); !pushed) {
            return pushed;
        }
    }

    for (const ObjectHandle parent : parents) {
        const uint32 count = *childCounts.Find(parent.slot);
        auto reserved = With<SceneComponent>(parent, [&](SceneComponent& value) noexcept {
            return value.children_.TryEnsureCapacity(value.children_.Size() + count);
        });
        if (!reserved) {
            return Result<void>::Failure(reserved.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> World::RecordActorBatch(detail::ActorBatch& batch) noexcept {
    using detail::BatchActor;
    using detail::BatchComponent;
    const ObjectHandle level = batch.level;
    auto rollback = [&](ErrorCode error) noexcept {
        ForgetActorBatch(batch);
        return Result<void>::Failure(error);
    };

    for (usize position = 0; position < batch.actors.Size(); ++position) {
        const BatchActor& actor = batch.actors[position];
        auto slot = actors_.TryEmplace(allocator_);
        if (!slot) {
            return rollback(slot.Error());
        }

        // 용량은 CollectActorBatch가 확보했다.
        (void)batch.createdSlots.TryPushBack(slot.Value());
        auto indexed = actorIndex_.Insert(actor.handle.slot, slot.Value());
        if (!indexed || indexed.Value() != InsertOutcome::Inserted) {
            return rollback(indexed ? ErrorCode::InvalidArgument : indexed.Error());
        }

        ActorRecord& record = *actors_.Find(slot.Value());
        record.handle = actor.handle;
        record.level = level;
        // 정리는 순서를 지키므로 이 자리가 정리 뒤 Level 배열의 자리다.
        record.levelPosition = batch.firstPosition + static_cast<uint32>(position);
        record.spawnOrder = ++spawnedTotal_;
        record.entityId = actor.entityId;
        record.spawnedList = batch.spawned;
        record.fromLevel = batch.fromLevel;
        record.netReceived = batch.received;
        if (batch.freshIds) {
            record.runtimeSpawn = ++runtimeSpawns_;
        } else if (batch.spawned && !batch.fromLevel && saveSource_ != nullptr &&
                   saveSource_->IsRespawning()) {
            record.runtimeSpawn = ++respawns_;
            record.respawned = true;
        }

        // 디코드로 만든 Actor다 — 외부 통로 Awake의 fresh는 거짓이다(EI3b1a).
        record.decoded = true;
        // 숨김·충돌·initialLifeSpan 사본(저장 값)이다.
        SyncActorFlags(actor.handle);
        NoteActorNetClass(actor.handle);
        // 되돌리기(ForgetActorBatch)는 레코드가 있는 Actor마다 하나씩 뺀다.
        FindLevelRecord(level)->actorCount += 1;
        // Actor 묶음 편입은 호출자가 Commit 전에 가입시켰으므로(PrepareActorCluster) 실제 소속을
        // 적는다(가입하지 않았으면 클러스터 밖 일반 객체 — 장부와 어긋나지 않는다).
        if (batch.clustered && batch.inspectMembership) {
            auto member = objects_.InspectClusterMembership(Access(), actor.handle);
            record.clustered = member && member.Value();
        } else if (batch.clustered) {
            // JoinLevelCluster와 같은 판정이다(Level이 클러스터이고 Actor가 완전한 필드 배치).
            auto actorType = objects_.AcquireType(Access(), actor.handle);
            record.clustered = actorType && actorType.Value().Ops().completeFieldLayout;
        }

        // 용량을 확보했으므로 실패하지 않는다.
        (void)entityIndex_.Insert(actor.entityId, actor.handle);
        if (!record.components.TryEnsureCapacity(actor.componentCount)) {
            return rollback(ErrorCode::OutOfMemory);
        }

        (void)With<Actor>(actor.handle, [this, level](Actor& value) noexcept {
            value.world_ = this;
            value.level_ = level;
        });

        for (usize index = 0; index < actor.componentCount; ++index) {
            const BatchComponent& component = batch.components[actor.firstComponent + index];
            ComponentRecord entry;
            entry.component = component.handle;
            entry.actor = actor.handle;
            entry.netClass = HasOwnNetMembers(component.handle, false);
            // prefab의 것은 RecordPrefabActors가 원형의 번호를 준다.
            entry.placedIndex = batch.prefab == nullptr && index < NumericLimits<uint16>::Max()
                                    ? static_cast<uint16>(index + 1)
                                    : uint16{0};
            auto inserted = componentRecords_.Insert(component.handle.slot, entry);
            if (!inserted || inserted.Value() != InsertOutcome::Inserted) {
                return rollback(inserted ? ErrorCode::InvalidArgument : inserted.Error());
            }

            ++componentCount_;
            // 용량을 위에서 확보했다.
            ActorRecord& ownerRecord = *actors_.Find(slot.Value());
            (void)ownerRecord.components.TryPushBack(component.handle);
            ownerRecord.netBundle = ownerRecord.netBundle || entry.netClass;
            (void)With<Component>(component.handle, [this, &actor](Component& value) noexcept {
                value.world_ = this;
                value.owner_ = actor.handle;
                value.externalDecoded_ = true;
            });
        }
    }

    // 타입 규칙·EditorOnly(23.2절)는 Actor의 Component가 다 들어간 뒤에 Actor마다 한 번 본다.
    for (const BatchActor& actor : batch.actors) {
        if (auto allowed = CheckActorComponentRules(actor.handle); !allowed) {
            return rollback(allowed.Error());
        }
    }

    if (auto linked = AddActorEntityLinks(batch); !linked) {
        return rollback(linked.Error());
    }

    if (auto reserved = ReserveStandIns(batch); !reserved) {
        return rollback(reserved.Error());
    }

    if (auto noted = RecordPrefabActors(batch); !noted) {
        return rollback(noted.Error());
    }

    if (auto listed = RecordPlacedNetActors(batch); !listed) {
        return rollback(listed.Error());
    }

    // 광원이 몇 개든 묶음마다 한 번이다.
    if (batch.hasLight) {
        ++lightRevision_;
    }

    return Result<void>::Success();
}

void World::ForgetActorBatch(detail::ActorBatch& batch) noexcept {
    ForgetPlacedNetActors(batch);
    for (const detail::BatchComponent& component : batch.components) {
        const ComponentRecord* entry = componentRecords_.Find(component.handle.slot);
        if (entry != nullptr && entry->component == component.handle) {
            componentRecords_.Erase(component.handle.slot);
            EraseComponentAnchor(component.handle.slot);
            --componentCount_;
        }

        (void)With<Component>(component.handle, [](Component& value) noexcept {
            value.world_ = nullptr;
            value.owner_ = ObjectHandle{};
        });
    }

    LevelRecord* levelRecord = FindLevelRecord(batch.level);
    for (const detail::BatchActor& actor : batch.actors) {
        entityLinks_.RemoveOf(actor.handle);
        if (const ObjectHandle* indexed = entityIndex_.Find(actor.entityId);
            indexed != nullptr && *indexed == actor.handle) {
            entityIndex_.Erase(actor.entityId);
        }

        const SlotHandle* recorded = actorIndex_.Find(actor.handle.slot);
        const ActorRecord* record = recorded != nullptr ? actors_.Find(*recorded) : nullptr;
        if (record != nullptr && record->handle == actor.handle) {
            actorIndex_.Erase(actor.handle.slot);
            componentNameCounters_.Erase(actor.handle.slot);
            if (levelRecord != nullptr && levelRecord->actorCount != 0) {
                --levelRecord->actorCount;
            }
        }

        (void)With<Actor>(actor.handle, [](Actor& value) noexcept {
            value.world_ = nullptr;
            value.level_ = ObjectHandle{};
        });
    }

    for (const SlotHandle slot : batch.createdSlots) {
        (void)actors_.TryRemove(slot);
    }

    batch.createdSlots.Clear();
}

uint32 World::FinishActorBatch(detail::ActorBatch& batch, Span<uint8> groupFailed) noexcept {
    RebuildActorBatchGraph(batch);
    AnnouncePlacedNetActors(batch);
    ReceiveSavedActorState(batch);
    const uint32 failed = FinishActorBatchLifetimes(batch, groupFailed);
    // 레벨이 준 것을 기다리던 자리는 뒤의 AdoptEntityLinks가 한꺼번에 채운다.
    if (!batch.levelBody && !batch.fromLevel) {
        for (const detail::BatchActor& actor : batch.actors) {
            FillEntityLinksToActor(actor.handle);
        }
    }

    return failed;
}

void World::ApplyLevelTransformToBatch(detail::ActorBatch& batch,
                                       const Transform& levelTransform) noexcept {
    // 최종 부모(정리 뒤 batch.components[i].parent — 묶음 밖 부모·Mobility 위반 부착은 이미
    // 끊겼다)로 성분을 고른다. 구조 복원의 묶음 밖 World 부모(externalParent)도 부모가 있는 것이다.
    for (const detail::BatchComponent& component : batch.components) {
        if (!component.scene) {
            continue;
        }

        const bool hasParent = !component.parent.IsNull();
        (void)With<SceneComponent>(component.handle, [&](SceneComponent& value) noexcept {
            const LevelTransformParts parts = LevelTransformPartsFor(
                hasParent, value.absoluteLocation_, value.absoluteRotation_, value.absoluteScale_);
            if (parts.Any()) {
                value.relative_ = ApplyLevelTransformTo(levelTransform, value.relative_, parts);
            }
        });
    }
}

void World::RebuildActorBatchGraph(detail::ActorBatch& batch) noexcept {
    // 관찰자 없는 World registry의 참조 API는 할당하지 않아 여기서는 실패하지 않는다. 실패하면
    // 장부가 그래프와 어긋나므로 Fatal로 막는다.
    for (const detail::BatchActor& actor : batch.actors) {
        if (!actor.clearRoot && !actor.hasNull) {
            continue;
        }

        auto cleaned = With<Actor>(actor.handle, [&](Actor& value) noexcept -> Result<void> {
            if (actor.clearRoot) {
                if (auto cleared = objects_.SetReference(Access(), actor.handle,
                                                         value.rootComponent_, ObjectHandle{});
                    !cleared) {
                    return cleared;
                }
            }

            while (actor.hasNull) {
                auto removed = objects_.RemoveReference(Access(), actor.handle, value.components_,
                                                        ObjectHandle{});
                if (!removed) {
                    if (removed.Error() == ErrorCode::NotFound) {
                        break;
                    }

                    return removed;
                }
            }

            return Result<void>::Success();
        });
        if (!cleaned) {
            platform::Fatal("Actor adoption could not clean an actor component list");
        }
    }

    // 끊은 부착(그리고 부모 없이 socket만 남은 손상)을 비운다.
    for (const detail::BatchComponent& component : batch.components) {
        if (!component.scene || !component.parent.IsNull()) {
            continue;
        }

        (void)With<SceneComponent>(component.handle, [](SceneComponent& value) noexcept {
            if (!value.attachParent_.Handle().IsNull() || !value.attachSocket_.IsEmpty()) {
                value.attachParent_ = WeakObjectRef<SceneComponent>();
                value.attachSocket_.Clear();
            }
        });
    }

    // 부착 재구성(29.2절 5 — Level 배열 → components 순). 용량은 확보했다.
    for (const detail::BatchComponent& component : batch.components) {
        if (!component.parent.IsNull()) {
            LinkAttachment(component.handle, component.parent);
        }
    }

    for (const detail::BatchComponent& component : batch.components) {
        if (component.scene) {
            (void)With<SceneComponent>(component.handle,
                                       [](SceneComponent& value) noexcept { value.MarkDirty(); });
        }
    }
}

uint32 World::FinishActorBatchLifetimes(detail::ActorBatch& batch,
                                        Span<uint8> groupFailed) noexcept {
    // 구간이 있으면 구간마다 원자적으로 깨우고 켠다(Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.2.2절).
    if (!batch.groups.IsEmpty()) {
        uint32 failedGroups = 0;
        usize first = 0;
        for (usize group = 0; group < batch.groups.Size(); ++group) {
            const usize count = batch.groups[group].actorCount;
            const bool finished = FinishActorGroup(batch, group, first, count);
            if (!finished) {
                ++failedGroups;
            }

            if (group < groupFailed.Size()) {
                groupFailed[group] = finished ? 0 : 1;
            }

            first += count;
        }

        return failedGroups;
    }

    // 수명(29.2절 6 — Level 배열 순서). 앞 Actor의 hook이 뒤 Actor를 파괴하거나 직접 진행했으면
    // 건너뛴다(실패로 세지 않는다).
    uint32 failed = 0;
    // 레벨 스크립트는 그 Level에서 마지막이다 — FinishLevelScript가 깨운다(LevelScript 11.5절).
    for (const detail::BatchActor& actor : batch.actors) {
        const ActorRecord* record = FindActorRecord(actor.handle);
        if (actor.levelScript || record == nullptr || record->state != ActorState::Constructed) {
            continue;
        }

        if (!StartSpawnedActor(actor.handle)) {
            ++failed;
        }
    }

    return failed;
}

void World::RenumberLevelPositions(ObjectHandle level, usize at) noexcept {
    auto renumbered = With<Level>(level, [&](Level& owner) noexcept {
        for (usize index = at; index < owner.actors_.Size(); ++index) {
            ActorRecord* shifted = FindActorRecord(owner.actors_[index]);
            if (shifted == nullptr) {
                platform::Fatal("Level array holds an actor without a record");
            }

            shifted->levelPosition = static_cast<uint32>(index);
        }
    });
    if (!renumbered) {
        platform::Fatal("World could not borrow a Level to renumber its actors");
    }
}

Result<bool> World::JoinLevelCluster(ConstructionContext& transaction,
                                     Span<const ObjectHandle> nodes) const noexcept {
    if (nodes.IsEmpty()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const ObjectHandle level = nodes[0];
    auto levelType = transaction.AcquireType(level);
    if (!levelType) {
        return Result<bool>::Failure(levelType.Error());
    }

    if (!levelType.Value().IsNativeA(NativeTypeKey<Level>())) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // CreateLevel과 같다: 클러스터를 끈 Registry이거나 Level 타입이 완전한 배치가 아니면 클러스터
    // 없이 둔다.
    if (auto rooted = transaction.SetClusterRoot(level); !rooted) {
        if (rooted.Error() == ErrorCode::Unsupported) {
            return Result<bool>::Success(false);
        }

        return Result<bool>::Failure(rooted.Error());
    }

    // 소속이 된 Actor다(그 아래 객체만 따라 들어간다 — Spawn·AddComponent와 같다).
    HashSet<ObjectHandle> members(allocator_);
    for (usize index = 1; index < nodes.Size(); ++index) {
        const ObjectHandle node = nodes[index];
        auto summary = transaction.DescribeOuter(node);
        if (!summary) {
            return Result<bool>::Failure(summary.Error());
        }

        if (summary.Value().isOutermost) {
            // Outer 없는 노드는 Actor다(LP-W1). 완전한 배치가 아니면 JoinCluster가 가입시키지 않고
            // 성공한다(native 파생 — 클러스터 밖 일반 객체).
            auto type = transaction.AcquireType(node);
            if (!type) {
                return Result<bool>::Failure(type.Error());
            }

            if (!type.Value().IsNativeA(NativeTypeKey<Actor>())) {
                continue;
            }

            if (auto joined = transaction.JoinCluster(node, level); !joined) {
                return Result<bool>::Failure(joined.Error());
            }

            if (JoinsCluster(transaction, node)) {
                if (auto added = members.Add(node); !added) {
                    return Result<bool>::Failure(added.Error());
                }
            }

            continue;
        }

        const ObjectHandle outermost = summary.Value().outermost;
        if (outermost != level && !members.Contains(outermost)) {
            continue;
        }

        if (auto joined = transaction.JoinCluster(node, level); !joined) {
            return Result<bool>::Failure(joined.Error());
        }
    }

    return Result<bool>::Success(true);
}

} // namespace rocks
