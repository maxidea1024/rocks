#include "PlacedPrefabSnapshot.h"

#include "ImportExternals.h"
#include "RemapHandles.h"
#include "StructuralGraphLimits.h"

#include <EditorBackend/EditorBackendLog.h>

#include <Core/Diagnostics/Log.h>
#include <Object/ConstructionContext.h>
#include <Object/NativeEditData.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectSlotHold.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/VanishedComponents.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>

namespace rocks::editor::detail {

namespace {

// 스크립트 클래스는 native 부모와 같은 native 키를 쓴다. 그 키를 처음 쓴 형식이 native 형식이다.
TypeId NearestNativeType(TypeRegistry& types, TypeId type) noexcept {
    auto lease = types.Acquire(type);
    while (lease && lease.Value().Schema().baseType != TypeId{}) {
        auto base = types.Acquire(lease.Value().Schema().baseType);
        if (!base || base.Value().Ops().nativeType != lease.Value().Ops().nativeType) {
            break;
        }

        type = base.Value().Id();
        lease = Move(base);
    }

    return type;
}

} // namespace

PlacedPrefabSnapshot::PlacedPrefabSnapshot(Allocator& allocator) noexcept
    : allocator_(allocator), graph_(allocator), nativeData_(allocator), imports_(allocator),
      rootNodes_(allocator), hiddenActors_(allocator), pins_(allocator), orders_(allocator) {
}

Result<void> PlacedPrefabSnapshot::Capture(World& world, Span<const ObjectHandle> actors,
                                           Array<ObjectHandle>& nodes) noexcept {
    Clear();
    auto captured = CaptureParts(world, actors, nodes);
    if (!captured) {
        Clear();
    }

    return captured;
}

Result<void> PlacedPrefabSnapshot::CaptureParts(World& world, Span<const ObjectHandle> actors,
                                                Array<ObjectHandle>& nodes) noexcept {
    if (actors.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    nodes.Clear();
    if (auto reserved = rootNodes_.TryReserve(actors.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle actor : actors) {
        (void)rootNodes_.TryPushBack(static_cast<uint32>(nodes.Size())); // 예약했다
        if (auto collected = world.CollectSubtree(actor, nodes); !collected) {
            return collected;
        }

        if (!world.IsActorTemporarilyHiddenInEditor(actor)) {
            continue;
        }

        if (auto pushed = hiddenActors_.TryPushBack(actor); !pushed) {
            return pushed;
        }
    }

    ImportAllExternals hooks;
    ObjectGraphSaveOptions options;
    options.limits = MakeStructuralGraphLimits();
    options.externals = GraphExternalPolicy::Admit;
    options.weakExternals = GraphWeakExternalPolicy::Import;
    options.writeNodeTable = true;
    options.unsaveable = UnsaveablePolicy::Keep;
    options.hooks = &hooks;
    auto saved =
        SaveObjectGraphSet(allocator_, world.Objects(), world.Access(), nodes.View(), options);
    if (!saved) {
        return Result<void>::Failure(saved.Error());
    }

    const Span<const GraphExternal> externals = saved.Value().Externals();
    if (auto reserved = imports_.TryReserve(externals.Size()); !reserved) {
        return reserved;
    }

    for (const GraphExternal& external : externals) {
        const TypeId native = NearestNativeType(world.Objects().Types(), external.type);
        (void)imports_.TryPushBack(
            Import{external.target, external.type, native, !external.weakOnly});
    }

    if (auto ordered = orders_.Capture(world, nodes.View()); !ordered) {
        return ordered;
    }

    if (auto appended =
            AppendNativeEditData(world.Objects(), world.Access(), nodes.View(), nativeData_);
        !appended) {
        return appended;
    }

    if (auto pinned = pins_.Pin(world.Objects(), world.Access(), externals, actors[0]); !pinned) {
        return pinned;
    }

    graph_ = saved.Value().TakeBytes();
    return Result<void>::Success();
}

Result<void> PlacedPrefabSnapshot::ResolveImports(World& world, Array<ObjectHandle>& targets,
                                                  Array<TypeId>& types) const noexcept {
    if (!targets.TryReserve(imports_.Size()) || !types.TryReserve(imports_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    usize lost = 0;
    for (const Import& import : imports_) {
        ObjectHandle target = import.target;
        TypeId type = import.type;
        if (!target.IsNull()) {
            auto lease = world.Objects().AcquireType(world.Access(), target);
            if (lease) {
                type = lease.Value().Id();
            } else if (lease.Error() != ErrorCode::StaleHandle &&
                       lease.Error() != ErrorCode::Destroyed) {
                return Result<void>::Failure(lease.Error());
            } else if (import.strong) {
                // 그 참조만 비운다. 인스턴스를 되살리지 못하는 것보다 낫다.
                target = {};
                ++lost;
            } else {
                // weak는 handle을 그대로 둔다. 그 객체가 나중에 되살아나면 다시 풀린다.
                type = {};
            }
        }

        // 빈 참조에도 강한 참조는 필드와 맞는 형식이 있어야 한다.
        if (target.IsNull()) {
            if (!import.strong) {
                type = {};
            } else if (!world.Objects().Types().Acquire(type)) {
                type = import.nativeType;
            }
        }

        (void)targets.TryPushBack(target); // 예약했다
        (void)types.TryPushBack(type);
    }

    if (lost > 0) {
        Log::Warning(LogEditorBackend,
                     "{Count} object(s) referenced by a deleted prefab instance no longer exist; "
                     "the references are restored empty",
                     lost);
    }

    return Result<void>::Success();
}

Result<void> PlacedPrefabSnapshot::Create(World& world, ObjectHandle level,
                                          const ObjectSlotHold& hold,
                                          Array<GraphDeferredEvent>& events,
                                          Array<RootRef<Object>>& roots,
                                          ErrorCode& nativeError) noexcept {
    roots.Clear();
    nativeError = ErrorCode::None;
    auto permit = world.BeginExternalCreation();
    if (!permit) {
        return Result<void>::Failure(permit.Error());
    }

    ObjectRegistry& registry = world.Objects();
    ObjectAccessScope scope(world.Access());
    Array<ObjectHandle> targets(allocator_);
    Array<TypeId> types(allocator_);
    if (auto resolved = ResolveImports(world, targets, types); !resolved) {
        return resolved;
    }

    // stage는 이벤트를 이을 때까지 산다. transaction이 먼저 끝난다.
    ObjectGraphLoadOptions options;
    options.limits = MakeStructuralGraphLimits();
    options.keepUnresolvedEventBindings = true;
    options.skipMissingSubobjects = true;
    options.deferredEvents = &events;
    ObjectGraphStage stage(allocator_, registry, registry.Types(), world.Access(), options);
    ObjectGraphInput input;
    input.bytes = graph_.View();
    input.importTypes = types.View();
    if (auto valid = stage.Validate(input); !valid) {
        return valid;
    }

    auto context = permit.Value().CreateContext(allocator_);
    if (!context) {
        return Result<void>::Failure(context.Error());
    }

    ConstructionContext& transaction = *context.Value();
    if (auto revive = transaction.ReviveFrom(hold); !revive) {
        return revive;
    }

    if (auto created = stage.CreateObjects(transaction); !created) {
        return created;
    }

    if (auto applied = stage.ApplyFields(transaction, targets.View()); !applied) {
        return applied;
    }

    if (auto checked = stage.CheckRequired(transaction); !checked) {
        return checked;
    }

    if (auto placed = RelocateVanishedComponents(allocator_, transaction, graph_.View(),
                                                 stage.Nodes(), targets.View());
        !placed) {
        return placed;
    }

    if (auto joined = world.PrepareActorCluster(transaction, level, stage.Nodes()); !joined) {
        return joined;
    }

    Array<ObjectHandle> actors(allocator_);
    if (auto reserved = actors.TryReserve(rootNodes_.Size()); !reserved) {
        return reserved;
    }

    for (const uint32 node : rootNodes_) {
        if (!stage.Nodes()[node].IsNull()) {
            (void)actors.TryPushBack(stage.Nodes()[node]); // 예약했다
        }
    }

    if (auto resized = roots.TryResize(actors.Size()); !resized) {
        return resized;
    }

    if (auto committed = transaction.Commit(actors.View(), roots.View()); !committed) {
        roots.Clear();
        return committed;
    }

    (void)stage.BindEvents();
    if (auto read =
            ApplyNativeEditData(registry, world.Access(), stage.Nodes(), nativeData_.View());
        !read) {
        nativeError = read.Error();
    }

    return Result<void>::Success();
}

void PlacedPrefabSnapshot::RestoreEditorState(World& world) const noexcept {
    orders_.Restore(world);
    for (const ObjectHandle actor : hiddenActors_) {
        if (!world.HasActor(actor)) {
            continue;
        }

        auto hidden = world.With<Actor>(
            actor, [](Actor& value) noexcept { value.SetTemporarilyHiddenInEditor(true); });
        if (!hidden) {
            Log::Warning(LogEditorBackend,
                         "Actor #{Slot} is restored but could not be hidden again ({Error})",
                         actor.slot, ErrorCodeName(hidden.Error()));
        }
    }
}

void PlacedPrefabSnapshot::Clear() noexcept {
    graph_.Empty();
    nativeData_.Empty();
    imports_.Empty();
    rootNodes_.Empty();
    hiddenActors_.Empty();
    pins_.Clear();
    orders_.Empty();
}

bool PlacedPrefabSnapshot::RemapObjects(const ObjectRemapTable& table) noexcept {
    // 찍은 노드와 숨긴 Actor는 잡아 둔 슬롯이라 표에 없다.
    bool changed = pins_.Remap(table);
    for (Import& import : imports_) {
        changed = MapHandle(import.target, table) || changed;
    }

    return orders_.RemapObjects(table) || changed;
}

} // namespace rocks::editor::detail
