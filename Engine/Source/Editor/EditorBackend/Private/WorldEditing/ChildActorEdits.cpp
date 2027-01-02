#include "ChildActorEdits.h"

#include <EditorBackend/EditorBackendLog.h>

#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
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
