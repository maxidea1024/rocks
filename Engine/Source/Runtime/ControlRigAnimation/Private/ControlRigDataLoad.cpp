#include "ControlRigDataLoad.h"

#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigModuleRigs.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

Result<SharedPtr<const ControlRigData>> LoadControlRigData(ObjectRegistry& registry,
                                                           const ObjectAccessContext& access,
                                                           ObjectHandle asset,
                                                           Allocator& allocator) noexcept {
    using Loaded = Result<SharedPtr<const ControlRigData>>;
    if (registry.Names() == nullptr) {
        return Loaded::Failure(ErrorCode::NotReady);
    }

    auto borrowed = registry.Resolve<ControlRig>(access, asset);
    if (!borrowed) {
        return Loaded::Failure(borrowed.Error());
    }

    auto rig = borrowed.Value().Get();
    if (!rig) {
        return Loaded::Failure(rig.Error());
    }

    ControlRigModuleRigs modules(allocator);
    if (auto opened = modules.Open(registry, access, *rig.Value()); !opened) {
        return Loaded::Failure(opened.Error());
    }

    auto made = SharedPtr<ControlRigData>::TryMake(allocator, allocator);
    if (!made) {
        return Loaded::Failure(made.Error());
    }

    if (auto read = ReadControlRigData(*rig.Value(), *registry.Names(), *made.Value(),
                                       EngineRigNodes(), &modules);
        !read) {
        return Loaded::Failure(read.Error());
    }

    return Loaded::Success(SharedPtr<const ControlRigData>(Move(made.Value())));
}

} // namespace rocks
