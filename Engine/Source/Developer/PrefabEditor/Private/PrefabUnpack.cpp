#include <PrefabEditor/PrefabUnpack.h>

#include "PrefabApplyPlanInternal.h"
#include "PrefabInstanceRespawn.h"
#include "PrefabUnpackCore.h"
#include "PrefabUnpackLayers.h"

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

void ClearUnpackTables(PrefabUnpackState& state) noexcept {
    state.origins.Clear();
    state.anchors.Clear();
    state.subtree.Clear();
    state.reanchored.Clear();
}

// 풀기가 다룬 원래 항목이다(떼었으면 detached, 나눴으면 split.original — 없으면 null).
const PrefabInstanceRecord* UnpackedRecord(const PrefabUnpackState& state) noexcept {
    if (state.detached.record.Get() != nullptr) {
        return state.detached.record.Get();
    }

    return state.split.original.record.Get();
}

} // namespace

namespace prefab_editor_detail {

Result<void> CheckPrefabUnpackWorld(PrefabLevelPlacements& placements) noexcept {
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

Result<void> CollectPrefabUnpack(World& world, const PrefabInstanceRecord& record,
                                 PrefabInstanceId instance, Array<ObjectHandle>& live,
                                 PrefabUnpackState& state, AssetDiagnosticCode& code,
                                 Span<const ObjectHandle> remaining) noexcept {
    code = AssetDiagnosticCode::None;
    ClearUnpackTables(state);
    live.Clear();
    ObjectRegistry& objects = world.Objects();
    const ObjectAccessContext access = world.Access();
    auto fail = [&](ErrorCode error) noexcept {
        ClearUnpackTables(state);
        return Result<void>::Failure(error);
    };
    if (!live.TryReserve(record.actors.Size())) {
        return fail(ErrorCode::OutOfMemory);
    }

    for (const ObjectHandle actor : record.actors) {
        if (world.GetActorLedgerInstance(actor) == instance.slot) {
            (void)live.TryPushBack(actor);
        }
    }

    // 본문 Actor(남는 인스턴스 Actor가 아닌 것)만 바꾼다. 남는 Actor 부분 트리는 덮기 검사에만
    // 쓴다.
    Allocator& allocator = live.GetAllocator();
    HashSet<ObjectHandle> kept(allocator);
    Array<ObjectHandle> body(allocator);
    Array<ObjectHandle> keptTree(allocator);
    if (auto reserved = kept.Reserve(remaining.Size()); !reserved) {
        return fail(reserved.Error());
    }

    for (const ObjectHandle actor : remaining) {
        if (auto added = kept.Add(actor); !added) {
            return fail(added.Error());
        }
    }

    if (!body.TryReserve(live.Size())) {
        return fail(ErrorCode::OutOfMemory);
    }

    for (const ObjectHandle actor : live) {
        if (!kept.Contains(actor)) {
            (void)body.TryPushBack(actor);
        }
    }

    if (auto collected = CollectUnpackSubtrees(world, body.View(), state.subtree); !collected) {
        return fail(collected.Error());
    }

    if (auto collected = CollectUnpackSubtrees(world, remaining, keptTree); !collected) {
        return fail(collected.Error());
    }

    HashSet<ObjectHandle> seen(allocator);
    if (auto reserved = seen.Reserve(state.subtree.Size() + keptTree.Size()); !reserved) {
        return fail(reserved.Error());
    }

    for (const ObjectHandle object : keptTree) {
        if (auto added = seen.Add(object); !added) {
            return fail(added.Error());
        }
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
            if (!state.origins.TryPushBack(
                    PrefabUnpackOrigin{object, origin.Value(), ObjectOrigin::Default})) {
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
                           record.instanceGuid, record.asset.value);
                code = AssetDiagnosticCode::PrefabTransformShear;
                return fail(ErrorCode::Unsupported);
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

    if (auto covered = CheckUnpackNodesCovered(world, record, seen); !covered) {
        return fail(covered.Error());
    }

    return Result<void>::Success();
}

Result<void> DetachPrefabUnpack(PrefabWorld& prefabs, PrefabInstanceId instance,
                                PrefabUnpackState& state, uint32& objects) noexcept {
    objects = 0;
    auto detached = prefabs.DetachInstance(instance);
    if (!detached) {
        return Result<void>::Failure(detached.Error());
    }

    state.detached = Move(detached.Value());
    World& world = prefabs.GetWorld();
    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    for (const PrefabUnpackOrigin& entry : state.origins) {
        if (auto changed = registry.SetOrigin(access, entry.object, entry.unpacked); !changed) {
            // 모으기에서 생존·바꿀 수 있는 출처로 확인했고 그 뒤 통지가 없었다 — 계약 위반이다.
            Log::Error(LogPrefabUnpack,
                       "Prefab unpack could not change the creation origin of object {Slot}: "
                       "{Error}",
                       entry.object.slot, changed.Error());
            continue;
        }

        ++objects;
    }

    return Result<void>::Success();
}

ErrorCode BakePrefabUnpack(World& world, const PrefabUnpackState& state, uint32& baked) noexcept {
    baked = 0;
    ErrorCode first = ErrorCode::None;
    for (const PrefabUnpackAnchor& entry : state.anchors) {
        auto made = world.BakeComponentAnchor(entry.component, &entry.baked);
        if (!made) {
            Log::Error(LogPrefabUnpack,
                       "Prefab unpack could not bake the anchor of component {Slot}: {Error}; a "
                       "change observer must not change the unpacked objects",
                       entry.component.slot, made.Error());
            if (first == ErrorCode::None) {
                first = made.Error();
            }

            continue;
        }

        ++baked;
    }

    return first;
}

uint32 ReportPrefabUnpackDropped(const PrefabUnpackState& state) noexcept {
    const PrefabInstanceRecord& unpacked = *UnpackedRecord(state);
    const uint32 dropped = static_cast<uint32>(unpacked.unapplied.Size());
    if (dropped != 0) {
        Log::Warning(LogPrefabUnpack,
                     "Prefab instance {Instance} of prefab {Prefab} was unpacked with {Count} "
                     "override entries that could not be applied; they are dropped",
                     unpacked.instanceGuid, unpacked.asset.value, dropped);
    }

    return dropped;
}

Result<void> CheckPrefabUnpackRestore(World& world, const PrefabUnpackState& state) noexcept {
    const PrefabInstanceRecord& record = *state.detached.record;
    ObjectRegistry& objects = world.Objects();
    const ObjectAccessContext access = world.Access();
    auto drift = [&](const char* reason) noexcept {
        Log::Error(
            LogPrefabUnpack,
            "Prefab unpack of instance {Instance} (prefab {Prefab}) cannot be undone: {Reason}",
            record.instanceGuid, record.asset.value, reason);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    };
    for (const PrefabUnpackOrigin& entry : state.origins) {
        auto lifecycle = objects.InspectLifecycle(access, entry.object);
        auto origin = objects.GetOrigin(access, entry.object);
        if (!lifecycle || lifecycle.Value() != ObjectLifecycle::Alive || !origin ||
            origin.Value() != entry.unpacked) {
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
    Allocator& allocator = state.subtree.GetAllocator();
    Array<ObjectHandle> now(allocator);
    if (auto collected = CollectUnpackSubtrees(world, actors, now); !collected) {
        return drift("an unpacked actor subtree cannot be read");
    }

    if (now.Size() != state.subtree.Size()) {
        return drift("objects were added to or removed from the unpacked actors");
    }

    HashSet<ObjectHandle> before(allocator);
    if (auto reserved = before.Reserve(state.subtree.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle object : state.subtree) {
        if (auto added = before.Add(object); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (const ObjectHandle object : now) {
        if (!before.Contains(object)) {
            return drift("objects were added to or removed from the unpacked actors");
        }
    }

    return Result<void>::Success();
}

Result<void> ApplyPrefabUnpackRestore(PrefabWorld& prefabs, PrefabUnpackState& state,
                                      PrefabInstanceId& restored) noexcept {
    restored = PrefabInstanceId{};
    const Guid instanceGuid = state.detached.record->instanceGuid;
    World& world = prefabs.GetWorld();
    ObjectRegistry& objects = world.Objects();
    const ObjectAccessContext access = world.Access();
    // --- 추적 항목·Level 목록·장부를 되돌린다(원자적) ---
    auto attached = prefabs.AttachInstance(state.detached);
    if (!attached) {
        return Result<void>::Failure(attached.Error());
    }

    // --- 출처 ---
    auto setOrigins = [&](bool restore) noexcept {
        for (const PrefabUnpackOrigin& entry : state.origins) {
            const ObjectOrigin origin = restore ? entry.origin : entry.unpacked;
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
            ClearUnpackTables(state);
            state.detached = PrefabDetachedInstance{};
            restored = attached.Value();
            return Result<void>::Failure(put.Error());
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

        return Result<void>::Failure(put.Error());
    }

    ClearUnpackTables(state);
    state.detached = PrefabDetachedInstance{};
    restored = attached.Value();
    return Result<void>::Success();
}

} // namespace prefab_editor_detail

namespace {

// 한 층 풀기의 바꾸기(16.33.8절 B8 5–8): 나누기 → 출처 → J 루트 앵커 → 본문 굽기. 모으기와 J
// 만들기는 끝났다. 나누기가 실패하면 아무것도 바뀌지 않는다.
Result<void> SplitPrefabUnpack(PrefabWorld& prefabs, PrefabInstanceId instance,
                               prefab_editor_detail::PrefabUnpackLayers& layers,
                               PrefabUnpackResult& out, AssetId asset,
                               AssetDiagnostic* failure) noexcept {
    PrefabUnpackState& state = out.before;
    World& world = prefabs.GetWorld();
    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    // --- J 추가 노드가 된 원형 노드 객체의 출처와 J 루트의 옛 앵커(바꾸기 전) ---
    for (const ObjectHandle object : layers.adopted) {
        auto origin = registry.GetOrigin(access, object);
        if (!origin) {
            ClearUnpackTables(state);
            return UnpackFail<void>(failure, origin.Error(), asset);
        }

        if (origin.Value() == ObjectOrigin::InstanceAdded) {
            continue;
        }

        if (!state.origins.TryPushBack(
                PrefabUnpackOrigin{object, origin.Value(), ObjectOrigin::InstanceAdded})) {
            ClearUnpackTables(state);
            return UnpackFail<void>(failure, ErrorCode::OutOfMemory, asset);
        }
    }

    if (!state.reanchored.TryReserve(layers.roots.Size()) ||
        !out.remaining.TryReserve(layers.parts.Size())) {
        ClearUnpackTables(state);
        return UnpackFail<void>(failure, ErrorCode::OutOfMemory, asset);
    }

    for (const prefab_editor_detail::PrefabUnpackLayerRoot& root : layers.roots) {
        auto anchor = world.GetComponentAnchor(root.component);
        auto frame = world.GetComponentAnchorFrame(root.component);
        if (!anchor || !frame) {
            ClearUnpackTables(state);
            return UnpackFail<void>(failure, !anchor ? anchor.Error() : frame.Error(), asset);
        }

        PrefabUnpackReanchor entry;
        entry.component = root.component;
        entry.previous = anchor.Value();
        entry.previousFrame = frame.Value();
        entry.anchor = root.anchor;
        (void)state.reanchored.TryPushBack(entry);
    }

    // --- 5. 나누기(원자 — 본문 Actor는 영속 목록, J Actor는 J 항목으로) ---
    auto split =
        prefabs.SplitInstance(instance, layers.body.View(),
                              Span<PrefabSplitPart>(layers.parts.Data(), layers.parts.Size()));
    if (!split) {
        ClearUnpackTables(state);
        return UnpackFail<void>(failure, split.Error(), asset);
    }

    state.split = Move(split.Value());
    (void)out.remaining.TryAppend(state.split.parts.View());
    out.droppedLayers = layers.droppedLayers;

    // --- 6. 출처 ---
    for (const PrefabUnpackOrigin& entry : state.origins) {
        if (auto changed = registry.SetOrigin(access, entry.object, entry.unpacked); !changed) {
            Log::Error(LogPrefabUnpack,
                       "Prefab unpack could not change the creation origin of object {Slot}: "
                       "{Error}",
                       entry.object.slot, changed.Error());
            continue;
        }

        if (entry.unpacked == ObjectOrigin::Default) {
            ++out.objects;
        }
    }

    // --- 7. J 루트 앵커(다시 열었을 때의 값 — T_J와 그 노드 경로 frame) ---
    ErrorCode first = ErrorCode::None;
    for (usize index = 0; index < layers.roots.Size(); ++index) {
        const prefab_editor_detail::PrefabUnpackLayerRoot& root = layers.roots[index];
        if (auto anchored = world.SetComponentAnchor(root.component, root.anchor, root.frame);
            !anchored) {
            Log::Error(LogPrefabUnpack,
                       "Prefab unpack could not anchor remaining instance root {Slot}: {Error}; "
                       "a change observer must not change the unpacked objects",
                       root.component.slot, anchored.Error());
            first = first == ErrorCode::None ? anchored.Error() : first;
        }
    }

    // --- 8. 본문 굽기(마지막) ---
    const ErrorCode bakeError =
        prefab_editor_detail::BakePrefabUnpack(world, state, out.bakedAnchors);
    first = first == ErrorCode::None ? bakeError : first;
    out.actors = static_cast<uint32>(state.split.bodyActors.Size());
    out.droppedUnapplied =
        prefab_editor_detail::ReportPrefabUnpackDropped(state) + layers.droppedEntries;
    if (first != ErrorCode::None) {
        return UnpackFail<void>(failure, first, asset);
    }

    return Result<void>::Success();
}

} // namespace

Result<void> UnpackPrefabInstance(PrefabLevelPlacements& placements,
                                  Span<PrefabEditSession* const> sessions,
                                  PrefabInstanceId instance, PrefabUnpackResult& out,
                                  AssetDiagnostic* failure,
                                  const PrefabUnpackOptions& options) noexcept {
    PrefabUnpackState& state = out.before;
    state.detached = PrefabDetachedInstance{};
    state.split.original = PrefabDetachedInstance{};
    state.split.bodyActors.Clear();
    state.split.parts.Clear();
    ClearUnpackTables(state);
    out.actors = 0;
    out.objects = 0;
    out.bakedAnchors = 0;
    out.droppedUnapplied = 0;
    out.remaining.Clear();
    out.droppedLayers = 0;
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    PrefabWorld& prefabs = placements.Prefabs();
    World& world = prefabs.GetWorld();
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

    if (auto checked = prefab_editor_detail::CheckPrefabUnpackWorld(placements); !checked) {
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
    Allocator& allocator = prefabs.GetAllocator();
    // --- 한 층 풀기: 낡은 원형 거부와 남는 인스턴스 J 만들기(바꾸지 않는다 — 16.33.8절 B8 2·4) ---
    prefab_editor_detail::PrefabUnpackLayers layers(allocator);
    if (options.mode == PrefabUnpackMode::Outermost && record->archetype.Get() == nullptr) {
        Log::Error(LogPrefabUnpack,
                   "Prefab unpack of instance {Instance} (prefab {Prefab}) cannot keep its nested "
                   "instances: the tracked instance has no archetype",
                   record->instanceGuid, asset.value);
        return UnpackFail<void>(failure, ErrorCode::InvalidArgument, asset);
    }

    const bool outermost = options.mode == PrefabUnpackMode::Outermost &&
                           prefab_editor_detail::HasPrefabDirectLayers(*record->archetype);
    if (outermost) {
        if (options.set == nullptr) {
            Log::Error(LogPrefabUnpack,
                       "Prefab unpack of instance {Instance} (prefab {Prefab}) keeps its nested "
                       "instances and needs the editor package set to read their overrides",
                       record->instanceGuid, asset.value);
            return UnpackFail<void>(failure, ErrorCode::InvalidArgument, asset);
        }

        auto changed = prefab_editor_detail::PrefabInstanceArchetypeChanged(placements.Archetypes(),
                                                                            *record, failure);
        if (!changed) {
            return UnpackFail<void>(failure, changed.Error(), asset);
        }

        if (changed.Value()) {
            Log::Error(LogPrefabUnpack,
                       "Prefab instance {Instance} of prefab {Prefab} was spawned from an older "
                       "archetype; rebase first before unpacking it one level",
                       record->instanceGuid, asset.value);
            return UnpackFail<void>(failure, ErrorCode::InvalidArgument, asset);
        }

        Array<ObjectHandle> alive(allocator);
        if (!alive.TryReserve(record->actors.Size())) {
            return UnpackFail<void>(failure, ErrorCode::OutOfMemory, asset);
        }

        for (const ObjectHandle actor : record->actors) {
            if (world.GetActorLedgerInstance(actor) == instance.slot) {
                (void)alive.TryPushBack(actor);
            }
        }

        if (auto built = prefab_editor_detail::BuildPrefabUnpackLayers(
                placements, *options.set, instance, *record, alive.View(), layers, failure);
            !built) {
            return UnpackFail<void>(failure, built.Error(), asset);
        }
    }

    // --- 2. 모은다(바꾸지 않는다 — 한 층 풀기면 본문 Actor만) ---
    Array<ObjectHandle> live(allocator);
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    if (auto collected = prefab_editor_detail::CollectPrefabUnpack(
            world, *record, instance, live, state, code, layers.remaining.View());
        !collected) {
        return UnpackFail<void>(failure, collected.Error(), asset, code);
    }

    // 남는 인스턴스가 하나라도 있으면 나눈다(모든 층이 비었으면 아래 떼기 길 — 16.33.8절 B6).
    if (!layers.parts.IsEmpty()) {
        return SplitPrefabUnpack(prefabs, instance, layers, out, asset, failure);
    }

    // --- 3·4. 추적 항목·Level 목록·장부를 떼고 출처를 바꾼다(떼기가 실패하면 그대로다) ---
    if (auto detached =
            prefab_editor_detail::DetachPrefabUnpack(prefabs, instance, state, out.objects);
        !detached) {
        ClearUnpackTables(state);
        return UnpackFail<void>(failure, detached.Error(), asset);
    }

    // --- 5. 굽기(마지막 — 변경 통지가 나간다) ---
    const ErrorCode bakeError =
        prefab_editor_detail::BakePrefabUnpack(world, state, out.bakedAnchors);
    out.actors = static_cast<uint32>(state.detached.record->actors.Size());
    out.droppedUnapplied =
        prefab_editor_detail::ReportPrefabUnpackDropped(state) + layers.droppedEntries;
    out.droppedLayers = layers.droppedLayers;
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

    const AssetId asset = state.detached.record->asset;
    const Guid instanceGuid = state.detached.record->instanceGuid;
    PrefabLevelPlacements& placements = sync.Placements();
    if (auto checked = prefab_editor_detail::CheckPrefabUnpackWorld(placements); !checked) {
        return UnpackFail<void>(failure, checked.Error(), asset);
    }

    PrefabWorld& prefabs = placements.Prefabs();
    if (auto checked = prefab_editor_detail::CheckPrefabUnpackRestore(prefabs.GetWorld(), state);
        !checked) {
        return UnpackFail<void>(failure, checked.Error(), asset);
    }

    if (auto applied = prefab_editor_detail::ApplyPrefabUnpackRestore(prefabs, state, out.restored);
        !applied) {
        return UnpackFail<void>(failure, applied.Error(), asset);
    }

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
