#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigModuleRigs.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>

namespace rocks {
namespace control_rig_module_rigs {

ControlRigModuleView ViewOf(const ControlRigModuleEntry& entry) noexcept {
    ControlRigModuleView view;
    view.name = entry.name;
    view.parent = entry.parent;
    view.values = entry.values.View();
    view.bindings = entry.bindings.View();
    view.connections = entry.connections.View();
    return view;
}

} // namespace control_rig_module_rigs

ControlRigModuleRigs::ControlRigModuleRigs(Allocator& allocator) noexcept
    : borrows_(allocator), views_(allocator) {
}

void ControlRigModuleRigs::Clear() noexcept {
    views_.Clear();
    borrows_.Clear();
}

Result<void> ControlRigModuleRigs::Open(ObjectRegistry& registry, const ObjectAccessContext& access,
                                        const ControlRig& rig) noexcept {
    Clear();
    for (usize index = 0; index < rig.modules.Size(); ++index) {
        const ControlRigModuleEntry& entry = rig.modules[index];
        if (auto added = Add(registry, access, rig, entry.rig.Handle(),
                             control_rig_module_rigs::ViewOf(entry));
            !added) {
            Clear();
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigModuleRigs::OpenWithoutRigs(const ControlRig& rig) noexcept {
    Clear();
    for (usize index = 0; index < rig.modules.Size(); ++index) {
        if (auto added = views_.TryPushBack(control_rig_module_rigs::ViewOf(rig.modules[index]));
            !added) {
            Clear();
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigModuleRigs::Add(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       const ControlRig& owner, ObjectHandle target,
                                       const ControlRigModuleView& view) noexcept {
    ControlRigModuleView added = view;
    added.rig = nullptr;
    if (target.IsNull()) {
        return views_.TryPushBack(added);
    }

    if (target == owner.Handle()) {
        // owner는 이것보다 오래 살아서 빌리지 않아도 된다.
        added.rig = &owner;
        return views_.TryPushBack(added);
    }

    auto borrowed = registry.Resolve<ControlRig>(access, target);
    auto value = borrowed ? borrowed.Value().Get() : Result<ControlRig*>::Failure(borrowed.Error());
    if (!value) {
        return value.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(value.Error())
                                                       : views_.TryPushBack(added);
    }

    added.rig = value.Value();
    if (auto pushed = borrows_.TryPushBack(Move(borrowed.Value())); !pushed) {
        return pushed;
    }

    auto pushed = views_.TryPushBack(added);
    if (!pushed) {
        (void)borrows_.TryPopBack();
    }

    return pushed;
}

} // namespace rocks
