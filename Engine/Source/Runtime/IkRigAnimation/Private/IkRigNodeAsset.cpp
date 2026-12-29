#include <IkRigAnimation/IkRigNodeAsset.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::IkRigNodeAsset)

namespace rocks {

Result<SharedPtr<const AnimationNodeAsset>> ReadIkRigNodeAsset(ObjectRegistry& registry,
                                                               const ObjectAccessContext& access,
                                                               ObjectHandle asset,
                                                               Allocator& allocator) noexcept {
    using Read = Result<SharedPtr<const AnimationNodeAsset>>;
    auto rig = BuildIkRigTemplate(registry, access, asset, allocator);
    if (!rig) {
        return Read::Failure(rig.Error());
    }

    auto made = SharedPtr<IkRigNodeAsset>::TryMake(allocator, Move(rig.Value()));
    return made ? Read::Success(SharedPtr<const AnimationNodeAsset>(Move(made.Value())))
                : Read::Failure(made.Error());
}

} // namespace rocks
