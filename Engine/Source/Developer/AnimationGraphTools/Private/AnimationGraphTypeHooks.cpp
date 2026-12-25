#include <AnimationGraphTools/AnimationGraphTypeHooks.h>

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AssetRuntime/Package.generated.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>

namespace rocks {
namespace animation_graph_type_hooks {

// 비어 있는 원소는 쿠킹이 진단한다.
Result<void> AddDependencies(const AssetTypeHookContext& context, Span<const ObjectHandle> assets,
                             AssetDependencySink& sink) noexcept {
    for (const ObjectHandle handle : assets) {
        if (handle.IsNull()) {
            continue;
        }

        auto borrowed = context.registry.Resolve<Asset>(context.access, handle);
        auto value = borrowed ? borrowed.Value().Get() : Result<Asset*>::Failure(borrowed.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (auto added = sink.Add(value.Value()->Id()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> CollectBuildDependencies(const AssetTypeHookContext& context,
                                      AssetDependencySink& sink) noexcept {
    if (auto base = context.CallBaseBuildDependencies(sink); !base) {
        return base;
    }

    auto borrowed = context.registry.Resolve<AnimationGraph>(context.access, context.object);
    auto value =
        borrowed ? borrowed.Value().Get() : Result<AnimationGraph*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    if (auto added = AddDependencies(context, value.Value()->clips.View(), sink); !added) {
        return added;
    }

    return AddDependencies(context, value.Value()->blends.View(), sink);
}

} // namespace animation_graph_type_hooks

Result<void> RegisterAnimationGraphTypeHooks(void* state, AssetTypeHookTable& table,
                                             Array<AssetTypeHookRegistration>& tokens) noexcept {
    (void)state;
    if (auto reserved = tokens.TryReserve(tokens.Size() + 1); !reserved) {
        return reserved;
    }

    AssetTypeHooks hooks;
    hooks.buildDependencies = &animation_graph_type_hooks::CollectBuildDependencies;
    auto token = table.Register(TypeIdOf<AnimationGraph>(), hooks);
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    return tokens.TryPushBack(Move(token.Value()));
}

} // namespace rocks
