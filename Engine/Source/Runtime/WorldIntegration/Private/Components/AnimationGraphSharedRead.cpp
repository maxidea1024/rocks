#include "AnimationGraphSharedRead.h"

#include "ComponentAssetRead.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Meta/GeneratedType.h>

namespace rocks {

namespace {

constexpr LogCategory LogAnimationGraphSharedRead{"WorldIntegration.AnimationGraphSharedRead"};

} // namespace

Result<SharedPtr<const AnimationGraphShared>>
ReadAnimationGraphShared(const ComponentAssetReady& ready) noexcept {
    using ReadResult = Result<SharedPtr<const AnimationGraphShared>>;
    auto shared = ready.loader->FindShared<AnimationGraphShared>(ready);
    if (shared) {
        return ReadResult::Success(Move(shared));
    }

    auto made = SharedPtr<AnimationGraphShared>::TryMake(*ready.allocator, *ready.allocator);
    if (!made) {
        return ReadResult::Failure(made.Error());
    }

    Result<void> read = Result<void>::Success();
    auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = ready.manager->Registry();
        read = ReadComponentAsset<AnimationGraph>(
            registry, object, [&](const AnimationGraph& graph) noexcept {
                return ReadAnimationGraphData(registry, registry.OwnerAccess(), graph,
                                              *made.Value());
            });
    });
    if (!opened || !read) {
        return ReadResult::Failure(opened ? read.Error() : opened.Error());
    }

    // 넣지 못하면 이 컴포넌트만 쓴다.
    if (auto added = ready.loader->AddShared(ready, made.Value()); !added) {
        Log::Warning(LogAnimationGraphSharedRead,
                     "Animation graph {Asset} load copy is not shared: {Error}", ready.asset,
                     ErrorCodeName(added.Error()));
    }

    return ReadResult::Success(SharedPtr<const AnimationGraphShared>(Move(made.Value())));
}

} // namespace rocks
