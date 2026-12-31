#include <PrefabEditor/PrefabUnpack.h>

#include "PrefabApplyPlanInternal.h"
#include "PrefabInstanceRespawn.h"
#include "PrefabUnpackCore.h"
#include "PrefabUnpackLayers.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <Prefab/PrefabRevision.h>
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

bool SameUnpackFrame(const ComponentAnchorFrame& left, const ComponentAnchorFrame& right) noexcept {
    if (left.identity || right.identity) {
        return left.identity == right.identity;
    }

    return left.matrix == right.matrix && SameUnpackTransform(left.components, right.components);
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
    state.remainingChecks.Clear();
}

// 남은 인스턴스 J overrides의 해시다(되돌리기 확인 값 — 16.33.10절). World Name pool이 없으면
// 계약 위반이다(편집 World는 늘 있다).
Result<ContentHash> UnpackOverridesHash(World& world, const PrefabOverrideSet& set) noexcept {
    NamePool* names = world.Objects().Names();
    if (names == nullptr) {
        Log::Error(LogPrefabUnpack, "Prefab unpack needs the world name pool to hash overrides");
        return Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
    }

    ContentHasher hasher;
    if (auto hashed = HashPrefabOverrideSet(hasher, *names, set); !hashed) {
        return Result<ContentHash>::Failure(hashed.Error());
    }

    return Result<ContentHash>::Success(hasher.Finish());
}

// 풀기가 다룬 원래 항목이다(떼었으면 detached, 나눴으면 split.original — 없으면 null).
const PrefabInstanceRecord* UnpackedRecord(const PrefabUnpackState& state) noexcept {
    if (state.detached.record.Get() != nullptr) {
        return state.detached.record.Get();
    }

    return state.split.original.record.Get();
}

void SwapSplitParts(PrefabUnpackState& state, Array<PrefabInstanceId>& found) noexcept {
    for (usize index = 0; index < found.Size(); ++index) {
        const PrefabInstanceId kept = state.split.parts[index];
        state.split.parts[index] = found[index];
        found[index] = kept;
    }
}

// 다시 건 J 루트 앵커를 [0, count) 칸만 건 값으로 되돌린다(되돌리기 실패 정리 — 그마저 실패하면
// Error 로그).
void ReanchorSplitRoots(World& world, const PrefabUnpackState& state, usize count) noexcept {
    for (usize index = 0; index < count; ++index) {
        const PrefabUnpackReanchor& entry = state.reanchored[index];
        if (auto put = world.SetComponentAnchor(entry.component, entry.anchor, entry.frame); !put) {
            Log::Error(LogPrefabUnpack,
                       "Prefab unpack undo could not put the remaining instance root anchor of "
                       "component {Slot} back: {Error}",
                       entry.component.slot, put.Error());
        }
    }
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
    const PrefabInstanceRecord& record = *UnpackedRecord(state);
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

    // 본문 Actor가 영속 목록 끝에 같은 순서로 있다(redo가 다시 끝에 붙인다 — 저장 byte 왕복).
    // 나눈 상태면 영속 목록으로 옮긴 본문 Actor만이다.
    const Span<const ObjectHandle> actors = state.detached.record.Get() != nullptr
                                                ? record.actors.View()
                                                : state.split.bodyActors.View();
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

Result<void> SplitPrefabUnpack(PrefabWorld& prefabs, PrefabInstanceId instance,
                               PrefabUnpackLayers& layers, PrefabUnpackState& state) noexcept {
    World& world = prefabs.GetWorld();
    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    auto fail = [&](ErrorCode error) noexcept {
        ClearUnpackTables(state);
        return Result<void>::Failure(error);
    };
    // --- J 추가 노드가 된 원형 노드 객체의 출처와 J 루트의 옛 앵커(바꾸기 전) ---
    for (const ObjectHandle object : layers.adopted) {
        auto origin = registry.GetOrigin(access, object);
        if (!origin) {
            return fail(origin.Error());
        }

        if (origin.Value() == ObjectOrigin::InstanceAdded) {
            continue;
        }

        if (!state.origins.TryPushBack(
                PrefabUnpackOrigin{object, origin.Value(), ObjectOrigin::InstanceAdded})) {
            return fail(ErrorCode::OutOfMemory);
        }
    }

    if (!state.reanchored.TryReserve(layers.roots.Size())) {
        return fail(ErrorCode::OutOfMemory);
    }

    for (const PrefabUnpackLayerRoot& root : layers.roots) {
        auto anchor = world.GetComponentAnchor(root.component);
        auto frame = world.GetComponentAnchorFrame(root.component);
        if (!anchor || !frame) {
            return fail(!anchor ? anchor.Error() : frame.Error());
        }

        PrefabUnpackReanchor entry;
        entry.component = root.component;
        entry.previous = anchor.Value();
        entry.previousFrame = frame.Value();
        entry.anchor = root.anchor;
        entry.frame = root.frame;
        (void)state.reanchored.TryPushBack(entry);
    }

    // J 확인 값(나누기 전 — 해시 실패로 바꾼 것 없이 멈출 수 있게)이다.
    if (!state.remainingChecks.TryReserve(layers.parts.Size())) {
        return fail(ErrorCode::OutOfMemory);
    }

    for (const PrefabSplitPart& part : layers.parts) {
        const PrefabInstanceRecord& record = *part.record;
        auto hash = UnpackOverridesHash(world, record.overrides);
        if (!hash) {
            return fail(hash.Error());
        }

        PrefabUnpackRemainingCheck check;
        check.key = record.key;
        check.resolvedRevision = record.resolvedRevision;
        check.archetype = record.archetype;
        check.overrides = hash.Value();
        (void)state.remainingChecks.TryPushBack(Move(check));
    }

    // --- 나누기(원자 — 본문 Actor는 영속 목록, J Actor는 J 항목으로) ---
    auto split =
        prefabs.SplitInstance(instance, layers.body.View(),
                              Span<PrefabSplitPart>(layers.parts.Data(), layers.parts.Size()));
    if (!split) {
        return fail(split.Error());
    }

    state.split = Move(split.Value());
    return Result<void>::Success();
}

ErrorCode FinishPrefabUnpackSplit(World& world, const PrefabUnpackLayers& layers,
                                  const PrefabUnpackState& state, uint32& objects,
                                  uint32& baked) noexcept {
    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    // --- 출처 ---
    for (const PrefabUnpackOrigin& entry : state.origins) {
        if (auto changed = registry.SetOrigin(access, entry.object, entry.unpacked); !changed) {
            Log::Error(LogPrefabUnpack,
                       "Prefab unpack could not change the creation origin of object {Slot}: "
                       "{Error}",
                       entry.object.slot, changed.Error());
            continue;
        }

        if (entry.unpacked == ObjectOrigin::Default) {
            ++objects;
        }
    }

    // --- J 루트 앵커(다시 열었을 때의 값 — T_J와 그 노드 경로 frame) ---
    ErrorCode first = ErrorCode::None;
    for (const PrefabUnpackLayerRoot& root : layers.roots) {
        if (auto anchored = world.SetComponentAnchor(root.component, root.anchor, root.frame);
            !anchored) {
            Log::Error(LogPrefabUnpack,
                       "Prefab unpack could not anchor remaining instance root {Slot}: {Error}; "
                       "a change observer must not change the unpacked objects",
                       root.component.slot, anchored.Error());
            first = first == ErrorCode::None ? anchored.Error() : first;
        }
    }

    // --- 본문 굽기(마지막) ---
    const ErrorCode bakeError = BakePrefabUnpack(world, state, baked);
    return first == ErrorCode::None ? bakeError : first;
}

// 나눈 상태 되돌리기의 J 확인이다(16.33.10절 — 아무것도 바꾸지 않는다). J마다 열쇠로 찾은 지금
// id를 found에 넣는다(split.parts 순서).
Result<void> CheckPrefabUnpackSplitRestore(PrefabWorld& prefabs, const PrefabUnpackState& state,
                                           Array<PrefabInstanceId>& found) noexcept {
    const PrefabInstanceRecord& original = *state.split.original.record;
    World& world = prefabs.GetWorld();
    auto drift = [&](const char* reason) noexcept {
        Log::Error(
            LogPrefabUnpack,
            "Prefab unpack of instance {Instance} (prefab {Prefab}) cannot be undone: {Reason}",
            original.instanceGuid, original.asset.value, reason);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    };
    if (state.remainingChecks.Size() != state.split.parts.Size()) {
        return drift("the remaining instance checks do not match the split state");
    }

    found.Clear();
    if (!found.TryReserve(state.remainingChecks.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < state.remainingChecks.Size(); ++index) {
        const PrefabUnpackRemainingCheck& check = state.remainingChecks[index];
        const PrefabInstanceId id = prefabs.FindInstanceByGuid(check.key);
        const PrefabInstanceRecord* record = id.IsValid() ? prefabs.FindInstance(id) : nullptr;
        if (record == nullptr) {
            return drift("a remaining nested instance is gone");
        }

        if (record->archetype.Get() != check.archetype.Get() ||
            record->resolvedRevision != check.resolvedRevision) {
            return drift("a remaining nested instance was updated to another prefab revision");
        }

        auto hash = UnpackOverridesHash(world, record->overrides);
        if (!hash) {
            return Result<void>::Failure(hash.Error());
        }

        if (hash.Value() != check.overrides) {
            return drift("the overrides of a remaining nested instance changed");
        }

        (void)found.TryPushBack(id);
    }

    for (const PrefabUnpackReanchor& entry : state.reanchored) {
        auto anchor = world.GetComponentAnchor(entry.component);
        auto frame = world.GetComponentAnchorFrame(entry.component);
        if (!anchor || !frame || !SameUnpackTransform(anchor.Value(), entry.anchor) ||
            !SameUnpackFrame(frame.Value(), entry.frame)) {
            return drift("a remaining nested instance root anchor changed");
        }
    }

    return Result<void>::Success();
}

// 확인이 끝난 뒤 split.parts를 J의 지금 id로 고치고 UnsplitInstance 검사를 미리 한다(그 뒤
// UnsplitInstance는 할당·World 바꾸기 오류 말고는 실패하지 않는다). 실패하면 옛 id로 되돌린다.
Result<void> CommitPrefabUnpackSplitParts(PrefabWorld& prefabs, PrefabUnpackState& state,
                                          Array<PrefabInstanceId>& found) noexcept {
    SwapSplitParts(state, found);
    if (auto checked = prefabs.CheckUnsplitInstance(state.split); !checked) {
        SwapSplitParts(state, found);
        return checked;
    }

    return Result<void>::Success();
}

// 나눈 상태 되돌리기의 적용이다(16.33.10절): J 루트 앵커 옛 값 → UnsplitInstance → 출처 → 본문
// 앵커. 앞 둘이 실패하면 되쓴 앵커를 되돌리고 state는 그대로다. 본문 앵커 실패는 다시 나누지
// 않는다.
Result<void> ApplyPrefabUnpackSplitRestore(PrefabWorld& prefabs, PrefabUnpackState& state,
                                           PrefabInstanceId& restored) noexcept {
    restored = PrefabInstanceId{};
    World& world = prefabs.GetWorld();
    ObjectRegistry& objects = world.Objects();
    const ObjectAccessContext access = world.Access();
    const Guid instanceGuid = state.split.original.record->instanceGuid;
    // --- 1. J 루트 앵커를 옛 값으로 ---
    for (usize index = 0; index < state.reanchored.Size(); ++index) {
        const PrefabUnpackReanchor& entry = state.reanchored[index];
        if (auto put =
                world.SetComponentAnchor(entry.component, entry.previous, entry.previousFrame);
            !put) {
            Log::Error(LogPrefabUnpack,
                       "Prefab unpack undo of instance {Instance} could not restore the anchor of "
                       "component {Slot}: {Error}",
                       instanceGuid, entry.component.slot, put.Error());
            ReanchorSplitRoots(world, state, index);
            return Result<void>::Failure(put.Error());
        }
    }

    // --- 2. 나누기 되돌리기(원자) ---
    auto unsplit = prefabs.UnsplitInstance(state.split);
    if (!unsplit) {
        ReanchorSplitRoots(world, state, state.reanchored.Size());
        return Result<void>::Failure(unsplit.Error());
    }

    // --- 3. 출처 ---
    for (const PrefabUnpackOrigin& entry : state.origins) {
        if (auto changed = objects.SetOrigin(access, entry.object, entry.origin); !changed) {
            Log::Error(LogPrefabUnpack,
                       "Prefab unpack undo could not set the creation origin of object {Slot}: "
                       "{Error}",
                       entry.object.slot, changed.Error());
        }
    }

    // --- 4. 본문 앵커(마지막 — 실패해도 다시 나누지 않는다) ---
    ErrorCode first = ErrorCode::None;
    for (const PrefabUnpackAnchor& entry : state.anchors) {
        auto put = world.RestoreComponentAnchor(entry.component, entry.relative, entry.anchor,
                                                entry.frame);
        if (!put) {
            Log::Error(LogPrefabUnpack,
                       "Prefab unpack undo of instance {Instance} could not restore the anchor of "
                       "component {Slot}: {Error}; the instance stays tracked; a change observer "
                       "must not change the restored objects",
                       instanceGuid, entry.component.slot, put.Error());
            first = first == ErrorCode::None ? put.Error() : first;
        }
    }

    ClearUnpackTables(state);
    state.split.bodyActors.Clear();
    state.split.parts.Clear();
    restored = unsplit.Value();
    if (first != ErrorCode::None) {
        return Result<void>::Failure(first);
    }

    return Result<void>::Success();
}

} // namespace prefab_editor_detail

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
        if (!out.remaining.TryReserve(layers.parts.Size())) {
            ClearUnpackTables(state);
            return UnpackFail<void>(failure, ErrorCode::OutOfMemory, asset);
        }

        if (auto split = prefab_editor_detail::SplitPrefabUnpack(prefabs, instance, layers, state);
            !split) {
            return UnpackFail<void>(failure, split.Error(), asset);
        }

        (void)out.remaining.TryAppend(state.split.parts.View());
        out.droppedLayers = layers.droppedLayers;
        const ErrorCode first = prefab_editor_detail::FinishPrefabUnpackSplit(
            world, layers, state, out.objects, out.bakedAnchors);
        out.actors = static_cast<uint32>(state.split.bodyActors.Size());
        out.droppedUnapplied =
            prefab_editor_detail::ReportPrefabUnpackDropped(state) + layers.droppedEntries;
        if (first != ErrorCode::None) {
            return UnpackFail<void>(failure, first, asset);
        }

        return Result<void>::Success();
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

    const PrefabInstanceRecord* unpacked = UnpackedRecord(state);
    if (unpacked == nullptr) {
        return UnpackFail<void>(failure, ErrorCode::InvalidArgument, AssetId{});
    }

    const bool split = state.detached.record.Get() == nullptr;
    const AssetId asset = unpacked->asset;
    const Guid instanceGuid = unpacked->instanceGuid;
    PrefabLevelPlacements& placements = sync.Placements();
    if (auto checked = prefab_editor_detail::CheckPrefabUnpackWorld(placements); !checked) {
        return UnpackFail<void>(failure, checked.Error(), asset);
    }

    PrefabWorld& prefabs = placements.Prefabs();
    // J 확인을 본문 확인보다 먼저 한다(J 원형 갱신이 넘겨받은 객체를 없앴으면 그 원인을 말한다).
    Array<PrefabInstanceId> found(prefabs.GetAllocator());
    if (split) {
        if (auto checked =
                prefab_editor_detail::CheckPrefabUnpackSplitRestore(prefabs, state, found);
            !checked) {
            return UnpackFail<void>(failure, checked.Error(), asset);
        }
    }

    if (auto checked = prefab_editor_detail::CheckPrefabUnpackRestore(prefabs.GetWorld(), state);
        !checked) {
        return UnpackFail<void>(failure, checked.Error(), asset);
    }

    if (split) {
        if (auto committed =
                prefab_editor_detail::CommitPrefabUnpackSplitParts(prefabs, state, found);
            !committed) {
            return UnpackFail<void>(failure, committed.Error(), asset);
        }
    }

    auto applied =
        split ? prefab_editor_detail::ApplyPrefabUnpackSplitRestore(prefabs, state, out.restored)
              : prefab_editor_detail::ApplyPrefabUnpackRestore(prefabs, state, out.restored);
    if (!applied) {
        // 본문 앵커 되쓰기 실패여도 인스턴스가 추적됐으면(out.restored) 전파는 하지 않고 오류를
        // 돌려준다.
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
