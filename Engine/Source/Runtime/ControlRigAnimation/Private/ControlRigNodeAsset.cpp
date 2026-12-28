#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRigAnimation/ControlRigNodeAsset.h>
#include <Object/ObjectRegistry.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ControlRigNodeAsset)

namespace rocks {

namespace control_rig_node_asset {

using Data = Result<SharedPtr<const ControlRigData>>;

// 실행할 수 없는 rig면 비어 있다.
Data ReadData(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle asset,
              Allocator& allocator) noexcept {
    if (registry.Names() == nullptr) {
        return Data::Failure(ErrorCode::NotReady);
    }

    auto borrowed = registry.Resolve<ControlRig>(access, asset);
    if (!borrowed) {
        return Data::Failure(borrowed.Error());
    }

    auto rig = borrowed.Value().Get();
    if (!rig) {
        return Data::Failure(rig.Error());
    }

    auto made = SharedPtr<ControlRigData>::TryMake(allocator, allocator);
    if (!made) {
        return Data::Failure(made.Error());
    }

    if (auto read = ReadControlRigData(*rig.Value(), *registry.Names(), *made.Value()); !read) {
        return read.Error() == ErrorCode::OutOfMemory
                   ? Data::Failure(read.Error())
                   : Data::Success(SharedPtr<const ControlRigData>());
    }

    return Data::Success(SharedPtr<const ControlRigData>(Move(made.Value())));
}

} // namespace control_rig_node_asset

Result<SharedPtr<const AnimationNodeAsset>>
ReadControlRigNodeAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle asset, Allocator& allocator) noexcept {
    using Read = Result<SharedPtr<const AnimationNodeAsset>>;
    auto rig = control_rig_node_asset::ReadData(registry, access, asset, allocator);
    if (!rig) {
        return Read::Failure(rig.Error());
    }

    auto made = SharedPtr<ControlRigNodeAsset>::TryMake(allocator, Move(rig.Value()));
    return made ? Read::Success(SharedPtr<const AnimationNodeAsset>(Move(made.Value())))
                : Read::Failure(made.Error());
}

} // namespace rocks
