#include <AnimationGraphTools/AnimationGraphTypeHooks.h>

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraphTools/AnimationGraphSlots.h>
#include <AnimationTools/AnimationSlotTag.h>
#include <AssetRuntime/PackageFormat.h>
#include <AssetRuntime/Package.generated.h>
#include <Base/Compiler.h>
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

        // 자기를 부르는 그래프다. 저장은 할 수 있고 컴파일이 진단한다.
        const AssetId id = value.Value()->Id();
        if (id == context.asset) {
            continue;
        }

        if (auto added = sink.Add(id); !added) {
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

    if (auto added = AddDependencies(context, value.Value()->blends.View(), sink); !added) {
        return added;
    }

    // 불린 그래프의 서명이 바뀌면 다시 컴파일해야 한다. 쿠킹의 키가 의존을 끝까지 이어 계산하므로
    // 바로 부르는 것만 넣는다.
    return AddDependencies(context, value.Value()->graphs.View(), sink);
}

#if ROCKS_WITH_EDITOR_DATA

// 카탈로그 없이 문서를 바로 읽는다. 저장하는 길마다 저장 전 단계를 거치지는 않으므로 다른 곳이 채워
// 둔 값을 옮겨 적으면 옛 이름이 남는다.
Result<void> CollectTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    NamePool* const names = context.registry.Names();
    auto borrowed = context.registry.Resolve<AnimationGraph>(context.access, context.object);
    auto value =
        borrowed ? borrowed.Value().Get() : Result<AnimationGraph*>::Failure(borrowed.Error());
    if (!value || names == nullptr) {
        return Result<void>::Failure(!value ? value.Error() : ErrorCode::InvalidArgument);
    }

    AnimationGraphSlots slots(context.registry.ObjectAllocator());
    if (auto read = ReadAnimationGraphSlots(value.Value()->document, *names, slots); !read) {
        return read;
    }

    bool hasUnreadable = slots.hasUnreadable;
    for (const String& slot : slots.names) {
        // 태그에 담을 수 없는 글이다.
        if (slot.View().ByteCount() > PackageMaxStringBytes) {
            hasUnreadable = true;
            continue;
        }

        if (auto added = sink.Add(AnimationSlotTagKey, slot.View()); !added) {
            return added;
        }
    }

    // 읽을 수 없는 노드가 있어도 저장은 막지 않고, 모른다는 것을 남긴다.
    if (hasUnreadable) {
        if (auto added = sink.Add(AnimationSlotUnreadableTagKey, "true"); !added) {
            return added;
        }
    }

    return slots.names.IsEmpty() ? sink.Add(AnimationSlotTagKey, NoAnimationSlotTagValue)
                                 : Result<void>::Success();
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace animation_graph_type_hooks

Result<void> RegisterAnimationGraphTypeHooks(void* state, AssetTypeHookTable& table,
                                             Array<AssetTypeHookRegistration>& tokens) noexcept {
    (void)state;
    if (auto reserved = tokens.TryReserve(tokens.Size() + 1); !reserved) {
        return reserved;
    }

    AssetTypeHooks hooks;
    hooks.buildDependencies = &animation_graph_type_hooks::CollectBuildDependencies;
#if ROCKS_WITH_EDITOR_DATA
    hooks.tags = &animation_graph_type_hooks::CollectTags;
#endif
    auto token = table.Register(TypeIdOf<AnimationGraph>(), hooks);
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    return tokens.TryPushBack(Move(token.Value()));
}

} // namespace rocks
