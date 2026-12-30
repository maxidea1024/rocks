#include "ControlRigDataLoad.h"

#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRigAnimation/ControlRigNodeAsset.h>
#include <Object/ObjectRegistry.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ControlRigNodeAsset)

namespace rocks {

Result<SharedPtr<const AnimationNodeAsset>>
ReadControlRigNodeAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle asset, Allocator& allocator) noexcept {
    using Read = Result<SharedPtr<const AnimationNodeAsset>>;
    if (registry.Names() == nullptr) {
        return Read::Failure(ErrorCode::NotReady);
    }

    if (auto borrowed = registry.Resolve<ControlRig>(access, asset); !borrowed) {
        return Read::Failure(borrowed.Error());
    }

    // 실행할 수 없는 rig면 비워 둔다. 노드가 까닭을 알린다.
    auto rig = LoadControlRigData(registry, access, asset, allocator);
    if (!rig && rig.Error() == ErrorCode::OutOfMemory) {
        return Read::Failure(rig.Error());
    }

    auto made = SharedPtr<ControlRigNodeAsset>::TryMake(
        allocator, rig ? Move(rig.Value()) : SharedPtr<const ControlRigData>());
    return made ? Read::Success(SharedPtr<const AnimationNodeAsset>(Move(made.Value())))
                : Read::Failure(made.Error());
}

} // namespace rocks
