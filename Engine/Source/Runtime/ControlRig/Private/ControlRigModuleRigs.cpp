#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigModuleRigs.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

ControlRigModuleRigs::ControlRigModuleRigs(Allocator& allocator) noexcept
    : borrows_(allocator), rigs_(allocator) {
}

Result<void> ControlRigModuleRigs::Open(ObjectRegistry& registry, const ObjectAccessContext& access,
                                        const ControlRig& rig) noexcept {
    rigs_.Clear();
    borrows_.Clear();
    const usize count = rig.modules.Size();
    if (auto reserved = rigs_.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = borrows_.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < count; ++index) {
        const ObjectHandle target = rig.modules[index].rig.Handle();
        const ControlRig* found = nullptr;
        if (!target.IsNull() && target == rig.Handle()) {
            // 쓰려고 빌린 rig를 다시 빌릴 수 없다.
            found = &rig;
        } else if (!target.IsNull()) {
            auto borrowed = registry.Resolve<ControlRig>(access, target);
            auto value =
                borrowed ? borrowed.Value().Get() : Result<ControlRig*>::Failure(borrowed.Error());
            if (value) {
                found = value.Value();
                (void)borrows_.TryPushBack(Move(borrowed.Value()));
            } else if (value.Error() == ErrorCode::OutOfMemory) {
                rigs_.Clear();
                borrows_.Clear();
                return Result<void>::Failure(value.Error());
            }
        }

        (void)rigs_.TryPushBack(found);
    }

    return Result<void>::Success();
}

} // namespace rocks
