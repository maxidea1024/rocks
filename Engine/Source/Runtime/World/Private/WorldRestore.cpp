#include "WorldInternal.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectSlotHold.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/VanishedComponents.h>
#include <World/World.h>
#include <World/WorldLog.h>

// 구조 복원이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.7절): 삭제 undo가 스냅샷을
// 붙잡은 슬롯에 같은 handle로 다시 만들고(ObjectGraphLoadOptions::revive) 기록 위치에 넣는다.
// Actor는 묶음 편입(detail::ActorBatch), Component는 AddComponent의 등록 경로를 탄다.
namespace rocks {

namespace {

// 클러스터 가입 prepare가 받는 값이다(Commit 전 — Spawn·AddComponent와 같은 규칙).
struct RestoreCluster {
    ObjectHandle level;
};

// Actor 되살리기의 prepare가 받는 값이다. level이 null이면 클러스터에 가입하지 않는다.
struct RestoreActorPrepare {
    Allocator& allocator;
    Span<const uint8> snapshot;
    Span<const ObjectHandle> imports;
    ObjectHandle level;
};

} // namespace

Result<ObjectHandle> World::RestoreActor(ObjectHandle level, Span<const uint8> snapshot,
                                         Span<const ObjectHandle> imports,
                                         const ObjectSlotHold& hold, uint32 position,
                                         WorldRestoreLoaded onLoaded) noexcept {
    return RestoreActorOrLevelScript(level, snapshot, imports, hold, position, onLoaded, false);
}

Result<ObjectHandle> World::RestoreActorOrLevelScript(ObjectHandle level,
                                                      Span<const uint8> snapshot,
                                                      Span<const ObjectHandle> imports,
                                                      const ObjectSlotHold& hold, uint32 position,
                                                      WorldRestoreLoaded onLoaded,
                                                      bool levelScript) noexcept {
    if (!CanMutate()) {
        return Result<ObjectHandle>::Failure(
            state_ == WorldState::Created ? ErrorCode::InvalidArgument : ErrorCode::ShuttingDown);
    }

    // 구조 기록은 편집 World만이다(17.1절 — 다른 World의 Level 배열은 순서를 지키지 않는다).
    if (Kind() != WorldKind::Editor) {
        return Result<ObjectHandle>::Failure(ErrorCode::Unsupported);
    }

    if (hookDepth_ != 0) {
        return Result<ObjectHandle>::Failure(ErrorCode::Busy);
    }

    const LevelRecord* levelRecord = FindLevelRecord(level);
    if (levelRecord == nullptr || levelRecord->pendingDestroy) {
        return Result<ObjectHandle>::Failure(ErrorCode::StaleHandle);
    }

    if (levelScript && !levelRecord->levelScript.IsNull()) {
        return Result<ObjectHandle>::Failure(ErrorCode::AlreadyExists);
    }

    const bool clustered = levelRecord->clustered;
    const Guid instanceGuid = levelRecord->instanceGuid;
    ObjectAccessScope scope(Access());
    RestoreActorPrepare prepare{allocator_, snapshot, imports, clustered ? level : ObjectHandle{}};
    ObjectGraphLoadOptions options;
    options.imports = imports;
    options.importTypes = onLoaded.importTypes;
    options.revive = &hold;
    options.worldOnlyCreationKey = CreationKey();
    options.keepUnresolvedEventBindings = true;
    // 없는 동안 스크립트를 다시 올려 선언 부분이 사라졌어도 나머지를 되살린다.
    options.skipMissingSubobjects = true;
    options.deferredEvents = onLoaded.deferredEvents;
    if (onLoaded.limits != nullptr) {
        options.limits = *onLoaded.limits;
    }

    options.prepare = +[](ConstructionContext& transaction, Span<const ObjectHandle> nodes,
                          void* user) noexcept -> Result<void> {
        const RestoreActorPrepare& restoring = *static_cast<RestoreActorPrepare*>(user);
        if (auto moved = RelocateVanishedComponents(restoring.allocator, transaction,
                                                    restoring.snapshot, nodes, restoring.imports);
            !moved) {
            return moved;
        }

        const ObjectHandle target = restoring.level;
        if (target.IsNull()) {
            return Result<void>::Success();
        }

        // Actor가 소속이면 그 아래 노드도 소속이다(JoinLevelCluster·Spawn과 같다).
        if (auto joined = transaction.JoinCluster(nodes[0], target); !joined) {
            return joined;
        }

        if (!JoinsCluster(transaction, nodes[0])) {
            return Result<void>::Success();
        }

        for (usize index = 1; index < nodes.Size(); ++index) {
            // 클래스에서 사라져 건너뛴 선언 부분의 자리는 null이다.
            if (nodes[index].IsNull()) {
                continue;
            }

            if (auto member = transaction.JoinCluster(nodes[index], target); !member) {
                return member;
            }
        }

        return Result<void>::Success();
    };
    options.prepareUser = &prepare;

    auto loaded =
        LoadObjectGraph(allocator_, objects_, objects_.Types(), Access(), snapshot, Move(options));
    if (!loaded) {
        return Result<ObjectHandle>::Failure(loaded.Error());
    }

    // 장부에 넣기 전 실패는 로드한 노드를 모두 파괴 요청한다(회수 뒤 슬롯이 다시 붙잡힌다).
    RootRef<Object> root = Move(loaded.Value());
    const ObjectHandle actor = root.Handle();
    auto discard = [&](ErrorCode error) noexcept {
        DiscardRestored(actor);
        root.Reset();
        return Result<ObjectHandle>::Failure(error);
    };

    // hold 밖 handle(빈 hold·다른 객체의 hold — 보통 생성)은 되살리기가 아니다.
    if (!HoldsHandle(hold, actor)) {
        return discard(ErrorCode::InvalidArgument);
    }

    if (!With<Actor>(actor, [](Actor&) noexcept {})) {
        return discard(ErrorCode::TypeMismatch);
    }

    // 편입(등록) 전 콜백이다(17.5절 개정 22 — native 편집 데이터 되읽기).
    if (onLoaded.function != nullptr) {
        onLoaded.function(onLoaded.user);
    }

    usize count = 0;
    (void)With<Level>(level, [&](Level& owner) noexcept { count = owner.actors_.Size(); });
    if (position > count) {
        LogContextScope context("World", Name());
        Log::Warning(LogWorld,
                     "Restored actor position {Position} is past the level array ({Count}); "
                     "appending it ({Code})",
                     position, count, DiagRestorePositionOutOfRange);
        position = static_cast<uint32>(count);
    }

    auto inserted = With<Level>(level, [&](Level& owner) noexcept {
        return objects_.InsertReferenceAt(Access(), level, owner.actors_, position, actor);
    });
    if (!inserted) {
        return discard(inserted.Error());
    }

    RenumberLevelPositions(level, usize{position} + 1);
    auto undoInsert = [&](ErrorCode error) noexcept {
        auto removed = With<Level>(level, [&](Level& owner) noexcept {
            return objects_.RemoveReferenceAt(Access(), level, owner.actors_, position);
        });
        if (!removed) {
            platform::Fatal("World could not undo a restored actor insertion");
        }

        RenumberLevelPositions(level, position);
        return discard(error);
    };

    detail::ActorBatch batch(allocator_);
    batch.level = level;
    batch.instanceGuid = instanceGuid;
    batch.clustered = clustered;
    batch.restore = true;
    batch.firstPosition = position;
    const ObjectHandle actors[] = {actor};
    if (auto collected = CollectActorBatch(batch, Span<const ObjectHandle>(actors, 1));
        !collected) {
        return undoInsert(collected.Error());
    }

    // 레벨 스크립트는 RestoreLevelScript만 되살린다(LevelScript 11.10절).
    if (auto allowed =
            levelScript ? CheckRestoredLevelScript(batch) : RejectLevelScriptBatch(batch);
        !allowed) {
        return undoInsert(allowed.Error());
    }

    if (auto recorded = RecordActorBatch(batch); !recorded) {
        return undoInsert(recorded.Error());
    }

    // Level 간선이 소유를 넘겨받았다.
    root.Reset();
    if (FinishActorBatch(batch) != 0) {
        // FinishSpawning 실패는 Spawn 실패처럼 Actor를 정리했다(그 원인은 이미 로그에 있다).
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<ObjectHandle>::Success(actor);
}

Result<ObjectHandle> World::RestoreComponent(ObjectHandle actor, Span<const uint8> snapshot,
                                             Span<const ObjectHandle> imports,
                                             const ObjectSlotHold& hold, uint32 position,
                                             WorldRestoreLoaded onLoaded) noexcept {
    if (!CanMutate()) {
        return Result<ObjectHandle>::Failure(
            state_ == WorldState::Created ? ErrorCode::InvalidArgument : ErrorCode::ShuttingDown);
    }

    if (Kind() != WorldKind::Editor) {
        return Result<ObjectHandle>::Failure(ErrorCode::Unsupported);
    }

    if (hookDepth_ != 0) {
        return Result<ObjectHandle>::Failure(ErrorCode::Busy);
    }

    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::StaleHandle);
    }

    if (record->state == ActorState::PendingDestroy) {
        return Result<ObjectHandle>::Failure(ErrorCode::Destroyed);
    }

    // AddComponent와 같은 용량이다(Component 하나는 각 큐에 많아야 한 번 들어간다).
    if (!destroyComponents_.TryEnsureCapacity(componentCount_ + 1) ||
        !pendingComponentStart_.TryEnsureCapacity(componentCount_ + 1) ||
        !record->components.TryEnsureCapacity(record->components.Size() + 1) ||
        !ReserveDeferredChanges(1)) {
        return Result<ObjectHandle>::Failure(ErrorCode::OutOfMemory);
    }

    ObjectAccessScope scope(Access());
    RestoreCluster join{record->level};
    ObjectGraphLoadOptions options;
    options.baseOuter = actor;
    options.imports = imports;
    options.importTypes = onLoaded.importTypes;
    options.revive = &hold;
    options.worldOnlyCreationKey = CreationKey();
    options.keepUnresolvedEventBindings = true;
    // 없는 동안 스크립트를 다시 올려 선언 부분이 사라졌어도 나머지를 되살린다.
    options.skipMissingSubobjects = true;
    options.deferredEvents = onLoaded.deferredEvents;
    if (onLoaded.limits != nullptr) {
        options.limits = *onLoaded.limits;
    }

    if (record->clustered) {
        // Actor가 소속이면 Component도 가입한다(AddComponent와 같다 — Component 자신만).
        options.prepare = +[](ConstructionContext& transaction, Span<const ObjectHandle> nodes,
                              void* user) noexcept -> Result<void> {
            return transaction.JoinCluster(nodes[0], static_cast<RestoreCluster*>(user)->level);
        };
        options.prepareUser = &join;
    }

    auto loaded =
        LoadObjectGraph(allocator_, objects_, objects_.Types(), Access(), snapshot, Move(options));
    if (!loaded) {
        return Result<ObjectHandle>::Failure(loaded.Error());
    }

    RootRef<Object> root = Move(loaded.Value());
    const ObjectHandle component = root.Handle();
    auto discard = [&](ErrorCode error) noexcept {
        DiscardRestored(component);
        root.Reset();
        return Result<ObjectHandle>::Failure(error);
    };

    auto unowned = With<Component>(
        component, [](Component& value) noexcept { return value.world_ == nullptr; });
    auto outer = objects_.GetOuter(Access(), component);
    if (!HoldsHandle(hold, component) || !unowned || !unowned.Value() || !outer ||
        outer.Value() != actor) {
        return discard(ErrorCode::InvalidArgument);
    }

    // 저장된 부착 부모다. 이 World 장부의 파괴 대기 아닌 SceneComponent이고 Mobility 규칙에 맞으면
    // 다시 붙이고(17.7절), 아니면 Warning과 함께 비운다. 부모 사슬이 깊이 한도를 넘으면
    // 거부한다(AttachTo와 같다). 자식 목록 용량은 장부에 넣기 전에 확보한다.
    ObjectHandle parent;
    bool staticChild = false;
    const bool scene =
        static_cast<bool>(With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
            parent = value.attachParent_.Handle();
            staticChild = value.mobility_ == ComponentMobility::Static;
        }));
    if (!parent.IsNull()) {
        bool keep = false;
        if (scene && IsLiveSceneComponent(parent)) {
            if (SceneChainLength(parent) > SceneComponent::MaxHierarchyDepth) {
                return discard(ErrorCode::InvalidArgument);
            }

            auto reserved = With<SceneComponent>(parent, [&](SceneComponent& value) noexcept {
                keep = !staticChild || value.mobility_ == ComponentMobility::Static;
                return keep ? value.children_.TryEnsureCapacity(value.children_.Size() + 1)
                            : Result<void>::Success();
            });
            if (!reserved && reserved.Error() == ErrorCode::OutOfMemory) {
                return discard(ErrorCode::OutOfMemory);
            }

            keep = keep && reserved;
        }

        if (!keep) {
            LogContextScope context("World", Name());
            Log::Warning(
                LogWorld,
                "Restored component #{Slot} cannot reattach to its saved parent #{Parent}; "
                "it is left unattached ({Code})",
                component.slot, parent.slot, DiagRestoreParentDropped);
            parent = ObjectHandle{};
        }
    }

    // 타입 규칙·EditorOnly(23.2절) — 등록 전이라 hook을 하나도 부르지 않는다.
    if (auto allowed = CheckComponentRules(actor, component); !allowed) {
        return discard(allowed.Error());
    }

    // 값을 스냅샷에서 읽었다. 생성 초기화가 덮지 않게 한다(묶음 편입과 같다).
    (void)With<Component>(component,
                          [](Component& value) noexcept { value.externalDecoded_ = true; });
    // 장부에 넣기(등록) 전 콜백이다(17.5절 개정 22).
    if (onLoaded.function != nullptr) {
        onLoaded.function(onLoaded.user);
    }

    if (auto recorded = RecordComponent(actor, component); !recorded) {
        return discard(recorded.Error());
    }

    // 레코드 목록과 Actor 배열은 같은 순서다. RecordComponent가 끝에 넣은 것을 position으로 옮긴다.
    record = FindActorRecord(actor);
    const usize count = record->components.Size() - 1;
    if (position > count) {
        LogContextScope context("World", Name());
        Log::Warning(LogWorld,
                     "Restored component position {Position} is past the component list "
                     "({Count}); appending it ({Code})",
                     position, count, DiagRestorePositionOutOfRange);
        position = static_cast<uint32>(count);
    }

    if (position != count) {
        // 용량 안의 이동이라 실패하지 않는다.
        (void)record->components.TryRemoveAt(count);
        (void)record->components.TryInsert(component, position);
    }

    auto owned = With<Actor>(actor, [&](Actor& owner) noexcept {
        return objects_.InsertReferenceAt(Access(), actor, owner.components_, position, component);
    });
    if (!owned) {
        ForgetRecordedComponent(actor, component);
        return discard(owned.Error());
    }

    if (scene) {
        if (parent.IsNull()) {
            (void)With<SceneComponent>(component, [](SceneComponent& value) noexcept {
                value.attachParent_ = WeakObjectRef<SceneComponent>();
                value.attachSocket_.Clear();
            });
        } else {
            LinkAttachment(component, parent);
        }

        (void)With<SceneComponent>(component,
                                   [](SceneComponent& value) noexcept { value.MarkDirty(); });
    }

    root.Reset();
    record = FindActorRecord(actor);
    if (record != nullptr && (record->awake || record->registeredOnly)) {
        HookScope hooks(*this);
        if (auto advanced = AdvanceComponent(actor, component); !advanced) {
            return Result<ObjectHandle>::Failure(advanced.Error());
        }
    }

    return Result<ObjectHandle>::Success(component);
}

} // namespace rocks
