#include "PlacedPrefabStructure.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>
#include <EditorBackend/WorldEditing/PlacedPrefabs.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::editor::detail {

namespace {

// object가 속한 추적 인스턴스의 열쇠다. 없으면 빈 Guid다.
Guid PlacedKeyOf(World& world, ObjectHandle object) noexcept {
    for (ObjectHandle at = object; !at.IsNull();) {
        if (const ObjectHandle actor = world.GetOwningActor(at); !actor.IsNull()) {
            return FindPlacedPrefab(world, actor).key;
        }

        auto outer = world.Objects().GetOuter(world.Access(), at);
        at = outer ? outer.Value() : ObjectHandle{};
    }

    return Guid{};
}

ObjectHandle RootOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

Result<void> NoteBinding(void* user, ObjectHandle target, Guid functionId, bool resolved) noexcept {
    (void)target;
    (void)functionId;
    (void)resolved;
    *static_cast<bool*>(user) = true;
    return Result<void>::Success();
}

} // namespace

CommandIssue PlacedEditIssue(World& world, ObjectHandle object) noexcept {
    return IsPlacedPrefabObject(world, object) && PlacedKeyOf(world, object) == Guid{}
               ? CommandIssue::PlacedPrefab
               : CommandIssue::None;
}

CommandIssue PlacedComponentIssue(World& world, ObjectHandle actor, TypeId type) noexcept {
    if (!IsPlacedPrefabObject(world, actor)) {
        return CommandIssue::None;
    }

    if (const CommandIssue issue = PlacedEditIssue(world, actor); issue != CommandIssue::None) {
        return issue;
    }

    if (!RootOf(world, actor).IsNull()) {
        return CommandIssue::None;
    }

    // 모르는 타입의 오류는 더하기가 낸다.
    auto lease = world.Objects().Types().Acquire(type);
    return lease && lease.Value().IsNativeA(NativeTypeKey<SceneComponent>())
               ? CommandIssue::PlacedPrefabRoot
               : CommandIssue::None;
}

CommandIssue PlacedAttachIssue(World& world, ObjectHandle child, ObjectHandle parent) noexcept {
    const bool childPlaced = IsPlacedPrefabObject(world, child);
    const bool parentPlaced = !parent.IsNull() && IsPlacedPrefabObject(world, parent);
    if (!childPlaced && !parentPlaced) {
        return CommandIssue::None;
    }

    for (const ObjectHandle object : {child, parent}) {
        if (const CommandIssue issue =
                object.IsNull() ? CommandIssue::None : PlacedEditIssue(world, object);
            issue != CommandIssue::None) {
            return issue;
        }
    }

    const bool sameInstance =
        parent.IsNull() || PlacedKeyOf(world, child) == PlacedKeyOf(world, parent);
    return !sameInstance || RootOf(world, world.GetOwningActor(child)) == child
               ? CommandIssue::PlacedPrefabAttachment
               : CommandIssue::None;
}

Result<void> RefusePlacedEdit(CommandIssue issue, ObjectHandle object, StringView action) noexcept {
    if (issue == CommandIssue::None) {
        return Result<void>::Success();
    }

    Log::Warning(LogEditorBackend,
                 "Object #{Slot} belongs to a prefab instance placed in the level; it cannot be "
                 "{Action} ({Issue})",
                 object.slot, action, CommandIssueName(issue));
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<bool> HasSavedEventBindings(Allocator& allocator, World& world,
                                   ObjectHandle object) noexcept {
    Array<ObjectHandle> nodes(allocator);
    if (auto collected = world.CollectSubtree(object, nodes); !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    ObjectRegistry& registry = world.Objects();
    for (const ObjectHandle node : nodes) {
        auto lease = registry.AcquireType(world.Access(), node);
        if (!lease) {
            return Result<bool>::Failure(lease.Error());
        }

        const usize count = lease.Value().Schema().fields.Size();
        for (usize index = 0; index < count; ++index) {
            const RuntimeEventOps* ops = lease.Value().EventOps(index);
            if (ops == nullptr || ops->bindings == nullptr) {
                continue;
            }

            bool found = false;
            if (auto visited =
                    ops->bindings(*ops, registry, world.Access(), node, &NoteBinding, &found);
                !visited) {
                return Result<bool>::Failure(visited.Error());
            }

            if (found) {
                return Result<bool>::Success(true);
            }
        }
    }

    return Result<bool>::Success(false);
}

} // namespace rocks::editor::detail
