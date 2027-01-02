// 레벨 본문 노드의 색인 태그 수집이다(Docs/Design/Terrain 3.10.4절 TN4d).
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <LevelAssetsEditor/ChildActorTags.h>
#include <LevelAssetsEditor/LevelNodeTags.h>
#include <Object/TypeLease.h>
#include <World/ChildActorComponent.generated.h>

#include "LevelTagKeys.h"

namespace rocks {

namespace level_node_tags {

constexpr LogCategory LogLevelNodeTags{"LevelAssets"};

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
    struct Known {
        const LevelNodeTagsHook* hook = nullptr;
        bool mountsChild = false;
    };

    HashMap<TypeId, Known> found(allocator);
    Array<ObjectHandle> mounts(allocator);
    for (const ObjectHandle node : nodes) {
        auto type = registry.AcquireType(access, node);
        if (!type) {
            Log::Error(LogLevelNodeTags,
                       "The type of level object #{Slot} could not be read for its tags: {Error}",
                       node.slot, ErrorCodeName(type.Error()));
            return Result<void>::Failure(type.Error());
        }

        const TypeId id = type.Value().Id();
        Known known;
        if (const Known* seen = found.Find(id)) {
            known = *seen;
        } else {
            auto nearest = table.FindNearestExtension(id, LevelNodeTagsExtension);
            if (!nearest) {
                Log::Error(LogLevelNodeTags,
                           "The tag hook of level object type {Type} could not be found: {Error}",
                           id, ErrorCodeName(nearest.Error()));
                return Result<void>::Failure(nearest.Error());
            }

            auto mountsChild = registry.Types().IsA(id, GeneratedType<ChildActorComponent>::Id());
            if (!mountsChild) {
                return Result<void>::Failure(mountsChild.Error());
            }

            known = {static_cast<const LevelNodeTagsHook*>(nearest.Value()), mountsChild.Value()};
            if (auto added = found.Insert(id, known); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        if (known.mountsChild) {
            if (auto added = mounts.TryPushBack(node); !added) {
                return added;
            }
        }

        if (known.hook == nullptr) {
            continue;
        }

        if (auto collected = known.hook->collect(registry, access, node, sink); !collected) {
            Log::Error(LogLevelNodeTags,
                       "The tag hook of level object #{Slot} of type {Type} failed: {Error}",
                       node.slot, id, ErrorCodeName(collected.Error()));
            return collected;
        }
    }

    if (auto checked = WarnUntaggedChildActors(allocator, table, registry, access, mounts.View(),
                                               LevelNodeTagsExtension);
        !checked) {
        return checked;
    }

    for (const LevelNodeTag& tag : sink.Tags()) {
        if (level_detail::IsReservedLevelTagKey(tag.key.View())) {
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
