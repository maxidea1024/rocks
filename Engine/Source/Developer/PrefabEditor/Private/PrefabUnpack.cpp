#include <PrefabEditor/PrefabUnpack.h>

#include "PrefabInstanceRespawn.h"

#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <Prefab/PrefabSpawn.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>

// 인스턴스 풀기와 그 undo다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32절). 객체는 그대로 두고
// 추적 항목·Level 목록·장부를 떼고(PrefabWorld::DetachInstance), 생성 출처를 Default로 바꾸고,
// 앵커를 relative에 굽는다(마지막 — 통지 안 관찰자가 풀린 최종 상태를 본다). undo는 같은 handle로
// 거꾸로 하고 같은 인스턴스 전파를 잇는다.
namespace rocks {

namespace {

constexpr LogCategory LogPrefabUnpack{"Prefab.Unpack"};

template <class T>
Result<T> UnpackFail(AssetDiagnostic* failure, ErrorCode error, AssetId asset,
                     AssetDiagnosticCode code = AssetDiagnosticCode::None) noexcept {
    if (failure != nullptr && failure->error == ErrorCode::None) {
        *failure = AssetDiagnostic{};
        failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure->error = error;
        failure->asset = asset;
    }

    return Result<T>::Failure(error);
}

Result<void> CheckUnpackWorld(PrefabLevelPlacements& placements) noexcept {
    PrefabWorld& prefabs = placements.Prefabs();
    World& world = prefabs.GetWorld();
    if (world.Kind() != WorldKind::Editor ||
        prefabs.Configuration() != ClassDefaultsConfiguration::Editor) {
        Log::Error(LogPrefabUnpack,
                   "Prefab unpack runs only in an editor world with the editor configuration");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return world.Settle();
}

bool SameUnpackTransform(const Transform& left, const Transform& right) noexcept {
    return left.rotation == right.rotation && left.translation == right.translation &&
           left.scale == right.scale;
}

Result<Transform> UnpackRelativeOf(World& world, ObjectHandle component) noexcept {
    return world.With<SceneComponent>(
        component, [](SceneComponent& value) noexcept { return value.RelativeTransform(); });
}

Result<ObjectHandle> UnpackParentOf(World& world, ObjectHandle component) noexcept {
    return world.With<SceneComponent>(
        component, [](SceneComponent& value) noexcept { return value.Parent(); });
}

// actors 부분 트리의 살아 있는 handle을 Actor 순으로 out 끝에 붙인다.
Result<void> CollectUnpackSubtrees(World& world, Span<const ObjectHandle> actors,
                                   Array<ObjectHandle>& out) noexcept {
    ObjectRegistry& objects = world.Objects();
    const ObjectAccessContext access = world.Access();
    Array<ObjectHandle> subtree(out.GetAllocator());
    for (const ObjectHandle actor : actors) {
        subtree.Clear();
        if (auto collected = world.CollectSubtree(actor, subtree); !collected) {
            return collected;
        }

        for (const ObjectHandle object : subtree) {
            // 생존 객체만 본다(RequestDestroy만 받은 Inner는 건너뛴다 — 16.31.4절).
            auto lifecycle = objects.InspectLifecycle(access, object);
            if (!lifecycle) {
                return Result<void>::Failure(lifecycle.Error());
            }

            if (lifecycle.Value() != ObjectLifecycle::Alive) {
                continue;
            }

            if (auto pushed = out.TryPushBack(object); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// 추적 항목 노드·추가 노드의 살아 있는 handle이 훑은 부분 트리 밖이면 Error 로그를 남기고
// 거부한다(U4 — 그 노드는 출처를 바꾸지 못해 어느 인스턴스에도 속하지 않는 prefab 노드로 남는다).
// 아무것도 바꾸기 전에 부른다.
Result<void> CheckUnpackNodesCovered(World& world, const PrefabInstanceRecord& record,
                                     const HashSet<ObjectHandle>& seen) noexcept {
    ObjectRegistry& objects = world.Objects();
    const ObjectAccessContext access = world.Access();
    uint32 missed = 0;
    auto check = [&](ObjectHandle node) noexcept {
        if (node.IsNull() || seen.Contains(node)) {
            return;
        }

        auto lifecycle = objects.InspectLifecycle(access, node);
        if (lifecycle && lifecycle.Value() == ObjectLifecycle::Alive) {
            ++missed;
        }
    };
    for (const ObjectHandle node : record.nodes) {
        check(node);
    }

    for (const PrefabSpawnedNode& node : record.added) {
        check(node.handle);
    }

    if (missed != 0) {
        Log::Error(LogPrefabUnpack,
                   "Prefab instance {Instance} of prefab {Prefab} has {Count} live nodes outside "
                   "its actor subtrees; it cannot be unpacked",
                   record.instanceGuid, record.asset.value, missed);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

} // namespace

Result<void> UnpackPrefabInstance(PrefabLevelPlacements& placements,
                                  Span<PrefabEditSession* const> sessions,
                                  PrefabInstanceId instance, PrefabUnpackResult& out,
                                  AssetDiagnostic* failure) noexcept {
    PrefabUnpackState& state = out.before;
    state.detached = PrefabDetachedInstance{};
    state.origins.Clear();
    state.anchors.Clear();
    state.subtree.Clear();
    out.actors = 0;
    out.objects = 0;
    out.bakedAnchors = 0;
    out.droppedUnapplied = 0;
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    PrefabWorld& prefabs = placements.Prefabs();
    World& world = prefabs.GetWorld();
    ObjectRegistry& objects = world.Objects();
    const ObjectAccessContext access = world.Access();
    // --- 1. 검사 ---
    for (PrefabEditSession* session : sessions) {
        bool variant = false;
        if (session == nullptr || PrefabSessionContains(*session, instance, variant)) {
            Log::Error(LogPrefabUnpack,
                       "Prefab unpack of a level instance got a null session or an instance of a "
                       "prefab edit session");
            return UnpackFail<void>(failure, ErrorCode::InvalidArgument, AssetId{});
        }
    }

    if (auto checked = CheckUnpackWorld(placements); !checked) {
        return UnpackFail<void>(failure, checked.Error(), AssetId{});
    }

    if (!instance.IsValid()) {
        Log::Error(LogPrefabUnpack,
                   "Prefab unpack got the id of an untracked spawn; only tracked prefab instances "
                   "can be unpacked");
        return UnpackFail<void>(failure, ErrorCode::Unsupported, AssetId{});
    }

    const PrefabInstanceRecord* record = prefabs.FindInstance(instance);
    if (record == nullptr) {
        return UnpackFail<void>(failure, ErrorCode::StaleHandle, AssetId{});
    }

    const AssetId asset = record->asset;
    const Guid instanceGuid = record->instanceGuid;
    Allocator& allocator = prefabs.GetAllocator();
    Array<ObjectHandle> live(allocator);
    if (auto reserved = live.TryReserve(record->actors.Size()); !reserved) {
        return UnpackFail<void>(failure, reserved.Error(), asset);
    }

    for (const ObjectHandle actor : record->actors) {
        if (world.GetActorLedgerInstance(actor) == instance.slot) {
            (void)live.TryPushBack(actor);
        }
    }

    // --- 2. 모은다(바꾸지 않는다) ---
    auto clearState = [&]() noexcept {
        state.origins.Clear();
        state.anchors.Clear();
        state.subtree.Clear();
    };
    auto fail = [&](ErrorCode error,
                    AssetDiagnosticCode code = AssetDiagnosticCode::None) noexcept {
        clearState();
        return UnpackFail<void>(failure, error, asset, code);
    };
    if (auto collected = CollectUnpackSubtrees(world, live.View(), state.subtree); !collected) {
        return fail(collected.Error());
    }

    HashSet<ObjectHandle> seen(allocator);
    if (auto reserved = seen.Reserve(state.subtree.Size()); !reserved) {
        return fail(reserved.Error());
    }

    for (const ObjectHandle object : state.subtree) {
        if (auto added = seen.Add(object); !added) {
            return fail(added.Error());
        }

        auto origin = objects.GetOrigin(access, object);
        if (!origin) {
            return fail(origin.Error());
        }

        if (origin.Value() == ObjectOrigin::PrefabNode ||
            origin.Value() == ObjectOrigin::InstanceAdded) {
            if (!state.origins.TryPushBack(PrefabUnpackOrigin{object, origin.Value()})) {
                return fail(ErrorCode::OutOfMemory);
            }
        }

        // 앵커는 root에만 있다고 가정하지 않는다(SetRootComponent는 앵커를 옮기지 않는다 — U5).
        auto anchor = world.GetComponentAnchor(object);
        if (!anchor) {
            if (anchor.Error() != ErrorCode::NotFound) {
                return fail(anchor.Error());
            }

            continue;
        }

        auto baked = world.ComputeComponentAnchorBake(object);
        if (!baked) {
            if (baked.Error() == ErrorCode::Unsupported) {
                Log::Error(LogPrefabUnpack,
                           "Prefab instance {Instance} of prefab {Prefab} has an anchored "
                           "component whose placement is sheared; unpacking cannot bake it into a "
                           "relative transform",
                           instanceGuid, asset.value);
                return fail(ErrorCode::Unsupported, AssetDiagnosticCode::PrefabTransformShear);
            }

            return fail(baked.Error());
        }

        auto frame = world.GetComponentAnchorFrame(object);
        auto relative = UnpackRelativeOf(world, object);
        auto parent = UnpackParentOf(world, object);
        if (!frame || !relative || !parent) {
            return fail(!frame ? frame.Error() : !relative ? relative.Error() : parent.Error());
        }

        PrefabUnpackAnchor entry;
        entry.component = object;
        entry.relative = relative.Value();
        entry.anchor = anchor.Value();
        entry.frame = frame.Value();
        entry.baked = baked.Value();
        entry.attachParent = parent.Value();
        if (!state.anchors.TryPushBack(entry)) {
            return fail(ErrorCode::OutOfMemory);
        }
    }

    if (auto covered = CheckUnpackNodesCovered(world, *record, seen); !covered) {
        return fail(covered.Error());
    }

    // --- 3. 추적 항목·Level 목록·장부를 뗀다(실패하면 아무것도 바뀌지 않는다) ---
    auto detached = prefabs.DetachInstance(instance);
    if (!detached) {
        return fail(detached.Error());
    }

    state.detached = Move(detached.Value());
    record = nullptr;
    // --- 4. 출처 ---
    for (const PrefabUnpackOrigin& entry : state.origins) {
        if (auto changed = objects.SetOrigin(access, entry.object, ObjectOrigin::Default);
            !changed) {
            // 2에서 생존·바꿀 수 있는 출처로 확인했고 그 뒤 통지가 없었다 — 계약 위반이다.
            Log::Error(LogPrefabUnpack,
                       "Prefab unpack could not change the creation origin of object {Slot}: "
                       "{Error}",
                       entry.object.slot, changed.Error());
            continue;
        }

        ++out.objects;
    }

    // --- 5. 굽기(마지막 — 변경 통지가 나간다) ---
    ErrorCode bakeError = ErrorCode::None;
    for (const PrefabUnpackAnchor& entry : state.anchors) {
        auto baked = world.BakeComponentAnchor(entry.component, &entry.baked);
        if (!baked) {
            Log::Error(LogPrefabUnpack,
                       "Prefab unpack could not bake the anchor of component {Slot}: {Error}; a "
                       "change observer must not change the unpacked objects",
                       entry.component.slot, baked.Error());
            if (bakeError == ErrorCode::None) {
                bakeError = baked.Error();
            }

            continue;
        }

        ++out.bakedAnchors;
    }

    const PrefabInstanceRecord& unpacked = *state.detached.record;
    out.actors = static_cast<uint32>(unpacked.actors.Size());
    out.droppedUnapplied = static_cast<uint32>(unpacked.unapplied.Size());
    if (out.droppedUnapplied != 0) {
        Log::Warning(LogPrefabUnpack,
                     "Prefab instance {Instance} of prefab {Prefab} was unpacked with {Count} "
                     "override entries that could not be applied; they are dropped",
                     instanceGuid, asset.value, out.droppedUnapplied);
    }

    if (bakeError != ErrorCode::None) {
        return UnpackFail<void>(failure, bakeError, asset);
    }

    return Result<void>::Success();
}

Result<void> RestorePrefabUnpack(PrefabPlacementSync& sync, Span<PrefabEditSession* const> sessions,
                                 PrefabUnpackState& state, PrefabUnpackRestoreResult& out,
                                 AssetDiagnostic* failure) noexcept {
    out.restored = PrefabInstanceId{};
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    if (state.detached.record.Get() == nullptr) {
        return UnpackFail<void>(failure, ErrorCode::InvalidArgument, AssetId{});
    }

    const PrefabInstanceRecord& record = *state.detached.record;
    const AssetId asset = record.asset;
    const Guid instanceGuid = record.instanceGuid;
    PrefabLevelPlacements& placements = sync.Placements();
    if (auto checked = CheckUnpackWorld(placements); !checked) {
        return UnpackFail<void>(failure, checked.Error(), asset);
    }

    PrefabWorld& prefabs = placements.Prefabs();
    World& world = prefabs.GetWorld();
    ObjectRegistry& objects = world.Objects();
    const ObjectAccessContext access = world.Access();
    Allocator& allocator = prefabs.GetAllocator();
    // --- 상태 어긋남 검사(바꾸지 않는다) ---
    auto drift = [&](const char* reason) noexcept {
        Log::Error(
            LogPrefabUnpack,
            "Prefab unpack of instance {Instance} (prefab {Prefab}) cannot be undone: {Reason}",
            instanceGuid, asset.value, reason);
        return UnpackFail<void>(failure, ErrorCode::InvalidArgument, asset);
    };
    for (const PrefabUnpackOrigin& entry : state.origins) {
        auto lifecycle = objects.InspectLifecycle(access, entry.object);
        auto origin = objects.GetOrigin(access, entry.object);
        if (!lifecycle || lifecycle.Value() != ObjectLifecycle::Alive || !origin ||
            origin.Value() != ObjectOrigin::Default) {
            return drift("an unpacked object is gone or its creation origin changed");
        }
    }

    for (const PrefabUnpackAnchor& entry : state.anchors) {
        auto anchor = world.GetComponentAnchor(entry.component);
        if (anchor || anchor.Error() != ErrorCode::NotFound) {
            return drift("a baked component has an anchor again or is gone");
        }

        auto relative = UnpackRelativeOf(world, entry.component);
        auto parent = UnpackParentOf(world, entry.component);
        if (!relative || !parent) {
            return drift("a baked component is gone");
        }

        if (!SameUnpackTransform(relative.Value(), entry.baked)) {
            return drift("a baked component was moved after unpacking");
        }

        if (parent.Value() != entry.attachParent) {
            return drift("a baked component was attached to another parent after unpacking");
        }
    }

    // 인스턴스 Actor가 영속 목록 끝에 같은 순서로 있다(redo가 다시 끝에 붙인다 — 저장 byte 왕복).
    const Span<const ObjectHandle> actors = record.actors.View();
    auto ordered = world.With<Level>(record.level, [&](Level& level) noexcept {
        const auto& placed = level.Actors();
        if (placed.Size() < actors.Size()) {
            return false;
        }

        const usize first = placed.Size() - actors.Size();
        for (usize index = 0; index < actors.Size(); ++index) {
            if (placed[first + index] != actors[index]) {
                return false;
            }
        }

        return true;
    });
    if (!ordered || !ordered.Value()) {
        return drift("the unpacked actors are not the last actors of their level in order");
    }

    // 부분 트리의 살아 있는 handle이 같다(풀린 뒤 더한 객체가 남으면 수집이 새 추가 노드로 잡는다).
    Array<ObjectHandle> now(allocator);
    if (auto collected = CollectUnpackSubtrees(world, actors, now); !collected) {
        return drift("an unpacked actor subtree cannot be read");
    }

    if (now.Size() != state.subtree.Size()) {
        return drift("objects were added to or removed from the unpacked actors");
    }

    HashSet<ObjectHandle> before(allocator);
    if (auto reserved = before.Reserve(state.subtree.Size()); !reserved) {
        return UnpackFail<void>(failure, reserved.Error(), asset);
    }

    for (const ObjectHandle object : state.subtree) {
        if (auto added = before.Add(object); !added) {
            return UnpackFail<void>(failure, added.Error(), asset);
        }
    }

    for (const ObjectHandle object : now) {
        if (!before.Contains(object)) {
            return drift("objects were added to or removed from the unpacked actors");
        }
    }

    // --- 추적 항목·Level 목록·장부를 되돌린다(원자적) ---
    auto attached = prefabs.AttachInstance(state.detached);
    if (!attached) {
        return UnpackFail<void>(failure, attached.Error(), asset);
    }

    // --- 출처 ---
    auto setOrigins = [&](bool restore) noexcept {
        for (const PrefabUnpackOrigin& entry : state.origins) {
            const ObjectOrigin origin = restore ? entry.origin : ObjectOrigin::Default;
            if (auto changed = objects.SetOrigin(access, entry.object, origin); !changed) {
                Log::Error(LogPrefabUnpack,
                           "Prefab unpack undo could not set the creation origin of object "
                           "{Slot}: {Error}",
                           entry.object.slot, changed.Error());
            }
        }
    };
    setOrigins(true);

    // --- 앵커(마지막 — 실패하면 항목을 다시 떼고 출처를 되돌리고 되쓴 앵커를 다시 굽는다) ---
    for (usize index = 0; index < state.anchors.Size(); ++index) {
        const PrefabUnpackAnchor& entry = state.anchors[index];
        auto put = world.RestoreComponentAnchor(entry.component, entry.relative, entry.anchor,
                                                entry.frame);
        if (put) {
            continue;
        }

        // 다시 떼기를 먼저 한다 — 실패하면 추적 인스턴스 쪽(출처·되쓴 앵커)으로 둔다(출처만
        // Default인 추적 인스턴스는 다음 수집이 모든 노드를 추가 노드로 잡는다).
        auto again = prefabs.DetachInstance(attached.Value());
        if (!again) {
            Log::Error(LogPrefabUnpack,
                       "Prefab unpack undo of instance {Instance} failed at an anchor write and "
                       "could not detach the instance again: {Error}; it stays tracked with "
                       "{Restored} of {Count} anchors restored",
                       instanceGuid, again.Error(), index, state.anchors.Size());
            state.origins.Clear();
            state.anchors.Clear();
            state.subtree.Clear();
            state.detached = PrefabDetachedInstance{};
            out.restored = attached.Value();
            return UnpackFail<void>(failure, put.Error(), asset);
        }

        state.detached = Move(again.Value());
        setOrigins(false);
        // 실패한 칸은 앵커를 남기지 않는다(RestoreComponentAnchor 계약) — 앵커가 있는 칸만 굽는다.
        for (usize undone = index; undone > 0; --undone) {
            const PrefabUnpackAnchor& back = state.anchors[undone - 1];
            if (auto rebaked = world.BakeComponentAnchor(back.component, &back.baked); !rebaked) {
                Log::Error(LogPrefabUnpack,
                           "Prefab unpack undo could not put component {Slot} back: {Error}",
                           back.component.slot, rebaked.Error());
            }
        }

        return UnpackFail<void>(failure, put.Error(), asset);
    }

    state.origins.Clear();
    state.anchors.Clear();
    state.subtree.Clear();
    state.detached = PrefabDetachedInstance{};
    out.restored = attached.Value();
    // --- 풀어 둔 동안 원형이 바뀌었으면 맞춘다(키가 같으면 바꾸지 않는다) ---
    PrefabRebaseOptions options;
    if (auto rebased = RebasePrefabInstance(sync, sessions, out.restored, options, out.rebase);
        !rebased) {
        Log::Warning(LogPrefabUnpack,
                     "Prefab unpack of instance {Instance} (prefab {Prefab}) was undone but "
                     "rebasing it on the current prefab failed: {Error}",
                     instanceGuid, asset.value, rebased.Error());
    }

    return Result<void>::Success();
}

} // namespace rocks
