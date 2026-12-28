#include <Object/ObjectRegistry.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetarget.h>
#include <PoseRetarget/PoseRetargetBuild.h>
#include <PoseRetargetAnimation/PoseRetargetNodeAsset.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::PoseRetargetNodeAsset)

namespace rocks {

namespace {

Result<void> ReadGameValues(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle asset,
                            Array<PoseRetargetNodeAsset::GameValue>& out) noexcept {
    auto borrowed = registry.Resolve<PoseRetarget>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto retarget = borrowed.Value().Get();
    if (!retarget) {
        return Result<void>::Failure(retarget.Error());
    }

    const PoseRetarget& data = *retarget.Value();
    for (const RetargetGameValueInfo& value : data.gameValues) {
        auto added = out.TryPushBack({.name = value.name, .kind = value.kind});
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<SharedPtr<const AnimationNodeAsset>>
ReadPoseRetargetNodeAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle asset, Allocator& allocator) noexcept {
    using Read = Result<SharedPtr<const AnimationNodeAsset>>;
    auto retarget = BuildRetargetTemplate(registry, access, asset, allocator);
    if (!retarget) {
        return Read::Failure(retarget.Error());
    }

    Array<PoseRetargetNodeAsset::GameValue> values(allocator);
    if (auto read = ReadGameValues(registry, access, asset, values); !read) {
        return Read::Failure(read.Error());
    }

    auto made = SharedPtr<PoseRetargetNodeAsset>::TryMake(allocator, asset, Move(retarget.Value()),
                                                          Move(values));
    return made ? Read::Success(SharedPtr<const AnimationNodeAsset>(Move(made.Value())))
                : Read::Failure(made.Error());
}

} // namespace rocks
