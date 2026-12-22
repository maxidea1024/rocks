// 레벨 본문 노드의 색인 태그 수집이다(Docs/Design/Terrain 3.10.4절 TN4d).
#include <AssetRuntime/PackageTags.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelNodeTags.h>
#include <Meta/TypeSchema.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>

namespace rocks {

namespace level_node_tags {

constexpr LogCategory LogLevelNodeTags{"LevelAssets"};

// start에서 base 사슬을 따라 가장 가까운 태그 hook이다(없으면 null).
Result<const LevelNodeTagsHook*> FindNodeTagsHook(const AssetTypeHookTable& table,
                                                  TypeRegistry& types, TypeId start) noexcept {
    using Out = const LevelNodeTagsHook*;
    TypeId current = start;
    while (current != TypeId{}) {
        if (const void* found = table.FindExtension(current, LevelNodeTagsExtension)) {
            return Result<Out>::Success(static_cast<Out>(found));
        }

        auto lease = types.Acquire(current);
        if (!lease) {
            return Result<Out>::Failure(lease.Error());
        }

        current = lease.Value().Schema().baseType;
    }

    return Result<Out>::Success(nullptr);
}

// 레벨·패키지 저장이 스스로 내는 태그 키인지다.
bool IsReservedNodeTagKey(StringView key) noexcept {
    return key.StartsWith(LevelReservedTagPrefix) || key.StartsWith(AssetBundleTagPrefix) ||
           key == LevelLightingDataTagKey;
}

} // namespace level_node_tags

Result<AssetTypeHookRegistration> RegisterLevelNodeTags(AssetTypeHookTable& table, TypeId nodeType,
                                                        const LevelNodeTagsHook& hook) noexcept {
    if (nodeType == TypeId{} || hook.collect == nullptr) {
        return Result<AssetTypeHookRegistration>::Failure(ErrorCode::InvalidArgument);
    }

    AssetTypeHooks hooks;
    hooks.extension = &hook;
    hooks.extensionKind = LevelNodeTagsExtension;
    return table.Register(nodeType, hooks);
}

Result<void> CollectLevelNodeTags(Allocator& allocator, const AssetTypeHookTable& table,
                                  ObjectRegistry& registry, const ObjectAccessContext& access,
                                  Span<const ObjectHandle> nodes, LevelNodeTagSink& sink) noexcept {
    using level_node_tags::LogLevelNodeTags;
    // 노드는 백만 개를 넘을 수 있으므로 타입마다 한 번만 찾는다.
    HashMap<TypeId, const LevelNodeTagsHook*> found(allocator);
    for (const ObjectHandle node : nodes) {
        auto type = registry.AcquireType(access, node);
        if (!type) {
            Log::Error(LogLevelNodeTags,
                       "The type of level object #{Slot} could not be read for its tags: {Error}",
                       node.slot, ErrorCodeName(type.Error()));
            return Result<void>::Failure(type.Error());
        }

        const TypeId id = type.Value().Id();
        const LevelNodeTagsHook* hook = nullptr;
        if (const LevelNodeTagsHook* const* known = found.Find(id)) {
            hook = *known;
        } else {
            auto nearest = level_node_tags::FindNodeTagsHook(table, registry.Types(), id);
            if (!nearest) {
                Log::Error(LogLevelNodeTags,
                           "The tag hook of level object type {Type} could not be found: {Error}",
                           id, ErrorCodeName(nearest.Error()));
                return Result<void>::Failure(nearest.Error());
            }

            hook = nearest.Value();
            if (auto added = found.Insert(id, hook); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        if (hook == nullptr) {
            continue;
        }

        if (auto collected = hook->collect(registry, access, node, sink); !collected) {
            Log::Error(LogLevelNodeTags,
                       "The tag hook of level object #{Slot} of type {Type} failed: {Error}",
                       node.slot, id, ErrorCodeName(collected.Error()));
            return collected;
        }
    }

    for (const LevelNodeTag& tag : sink.Tags()) {
        if (level_node_tags::IsReservedNodeTagKey(tag.key.View())) {
            Log::Error(LogLevelNodeTags,
                       "A level object tag uses the reserved key '{Key}' (value '{Value}', "
                       "asset {Asset})",
                       tag.key.View(), tag.value.View(), tag.asset.asset);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
