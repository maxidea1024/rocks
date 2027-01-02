#include "ChildActorEdits.h"

#include "DeleteRecorded.h"

#include <EditorBackend/EditorBackendLog.h>

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/WorldEditing/ActorComponents.h>
#include <Object/ObjectRegistry.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::editor::detail {

ObjectHandle ChildMountOf(World& world, ObjectHandle object) noexcept {
    // 일반 하위 객체는 World 장부에 없어 Outer를 거슬러 Actor나 Component를 찾는다.
    ObjectHandle node = object;
    while (!node.IsNull()) {
        const ObjectHandle actor = world.GetOwningActor(node);
        if (!actor.IsNull()) {
            return world.ParentComponentOf(actor);
        }

        auto outer = world.Objects().GetOuter(world.Access(), node);
        node = outer ? outer.Value() : ObjectHandle{};
    }

    return {};
}

ObjectHandle AttachTargetOf(World& world, ObjectHandle scene) noexcept {
    ObjectHandle target = scene;
    for (ObjectHandle mount = ChildMountOf(world, target); !mount.IsNull();
         mount = ChildMountOf(world, target)) {
        target = mount;
    }

    return target;
}

Result<void> MoveGuestsToMount(World& world, ObjectHandle component,
                               Allocator& allocator) noexcept {
    const ObjectHandle child = world.ChildActorOf(component);
    if (child.IsNull()) {
        return Result<void>::Success();
    }

    Array<ObjectHandle> parts(allocator);
    if (auto listed = AppendShownComponents(world, child, parts); !listed) {
        return listed;
    }

    Array<ObjectHandle> children(allocator);
    for (const ObjectHandle part : parts) {
        auto parent = ReadHierarchy(world, part, children);
        if (!parent) {
            if (parent.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            return Result<void>::Failure(parent.Error());
        }

        for (const ObjectHandle guest : children) {
            // 자식의 것이면 남긴다.
            bool own = false;
            for (const ObjectHandle known : parts) {
                own = own || known == guest;
            }

            if (own) {
                continue;
            }

            auto moved =
                world.With<SceneComponent>(guest, [component](SceneComponent& scene) noexcept {
                    return scene.AttachTo(component, AttachmentRules::KeepWorldTransform());
                });
            if (!moved) {
                return moved;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> RefuseChildActorEdit(World& world, ObjectHandle object, StringView action) noexcept {
    const ObjectHandle mount = ChildMountOf(world, object);
    if (mount.IsNull()) {
        return Result<void>::Success();
    }

    Log::Warning(LogEditorBackend,
                 "Object #{Slot} belongs to a child actor made by component #{Mount}; it cannot be "
                 "{Action}, edit the component instead",
                 object.slot, mount.slot, action);
    return Result<void>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::editor::detail
