// 레벨과 prefab에 저장하는 기록의 색인 태그다(Docs/Design/Prefab 16.44절).
#include <LevelAssetsEditor/LevelRecordTags.h>

#include "LevelTagKeys.h"

#include <AssetRuntime/DerivedAsset.h>
#include <AssetRuntime/PackageFormat.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Serialization/Record.h>

namespace rocks {

namespace level_record_tags {

constexpr LogCategory LogLevelRecordTags{"LevelAssets"};

bool IsUsableKey(StringView key) noexcept {
    return !key.IsEmpty() && !level_detail::IsReservedLevelTagKey(key) &&
           !IsDerivedAssetTagKey(key);
}

struct RecordWalk {
    Allocator& allocator;
    const AssetTypeHookTable& table;
    LevelNodeTagSink& sink;
};

bool HasRecordHook(void* user, Guid type) noexcept {
    return static_cast<const RecordWalk*>(user)->table.FindExtension(
               type, LevelRecordTagsExtension) != nullptr;
}

Result<void> VisitRecord(void* user, Guid type, Span<const uint8> record) noexcept {
    const RecordWalk& walk = *static_cast<const RecordWalk*>(user);
    const auto* const hook = static_cast<const LevelRecordTagsHook*>(
        walk.table.FindExtension(type, LevelRecordTagsExtension));
    if (hook == nullptr) {
        return Result<void>::Success();
    }

    Array<String> values(walk.allocator);
    const auto read = hook->collect(walk.allocator, record, values);
    if (!read) {
        Log::Error(LogLevelRecordTags, "The tag hook of stored type {Type} failed: {Error}", type,
                   ErrorCodeName(read.Error()));
        return Result<void>::Failure(read.Error());
    }

    bool isComplete = read.Value();
    for (const String& value : values) {
        // 태그에 담을 수 없는 긴 글이다. 저장을 막지 않는다.
        if (value.View().ByteCount() > PackageMaxStringBytes) {
            isComplete = false;
            continue;
        }

        if (auto added = walk.sink.Add(hook->key, value.View()); !added) {
            return added;
        }
    }

    return isComplete ? Result<void>::Success()
                      : walk.sink.Add(hook->unreadableKey, LevelRecordUnreadableTagValue);
}

// 등록된 모든 hook에 무엇인가를 보지 못했다고 남긴다.
Result<void> MarkUnreadable(Allocator& allocator, const AssetTypeHookTable& table,
                            LevelNodeTagSink& sink) noexcept {
    Array<const void*> hooks(allocator);
    auto done = table.CollectExtensions(LevelRecordTagsExtension, hooks);
    for (usize index = 0; done && index < hooks.Size(); ++index) {
        const auto& hook = *static_cast<const LevelRecordTagsHook*>(hooks[index]);
        done = sink.Add(hook.unreadableKey, LevelRecordUnreadableTagValue);
    }

    return done;
}

Result<bool> HasHooks(Allocator& allocator, const AssetTypeHookTable& table) noexcept {
    Array<const void*> hooks(allocator);
    const auto found = table.CollectExtensions(LevelRecordTagsExtension, hooks);
    return found ? Result<bool>::Success(!hooks.IsEmpty()) : Result<bool>::Failure(found.Error());
}

bool HasKey(const LevelNodeTagSink& sink, StringView key) noexcept {
    for (const LevelNodeTag& tag : sink.Tags()) {
        if (tag.key.View() == key) {
            return true;
        }
    }

    return false;
}

} // namespace level_record_tags

Result<AssetTypeHookRegistration>
RegisterLevelRecordTags(AssetTypeHookTable& table, TypeId structType,
                        const LevelRecordTagsHook& hook) noexcept {
    using level_record_tags::IsUsableKey;
    if (structType == TypeId{} || hook.collect == nullptr || hook.noneValue.IsEmpty() ||
        !IsUsableKey(hook.key) || !IsUsableKey(hook.unreadableKey)) {
        return Result<AssetTypeHookRegistration>::Failure(ErrorCode::InvalidArgument);
    }

    AssetTypeHooks hooks;
    hooks.extension = &hook;
    hooks.extensionKind = LevelRecordTagsExtension;
    return table.Register(structType, hooks);
}

Result<void> CollectLevelRecordTags(Allocator& allocator, const AssetTypeHookTable& table,
                                    uint32 wireType, Span<const uint8> payload,
                                    LevelNodeTagSink& sink) noexcept {
    level_record_tags::RecordWalk walk{allocator, table, sink};
    const auto scanned =
        ScanWireRecords(allocator, wireType, payload, &level_record_tags::VisitRecord, &walk,
                        &level_record_tags::HasRecordHook);
    if (!scanned) {
        return Result<void>::Failure(scanned.Error());
    }

    return scanned.Value().opaque == 0 ? Result<void>::Success()
                                       : level_record_tags::MarkUnreadable(allocator, table, sink);
}

Result<void> CollectLevelGraphRecordTags(Allocator& allocator, const AssetTypeHookTable& table,
                                         Span<const uint8> bytes, const ObjectGraphLimits& limits,
                                         LevelNodeTagSink& sink) noexcept {
    // 노드는 백만 개를 넘을 수 있으므로 낼 것이 없으면 걷지 않는다.
    const auto hasHooks = level_record_tags::HasHooks(allocator, table);
    if (!hasHooks || !hasHooks.Value()) {
        return hasHooks ? Result<void>::Success() : Result<void>::Failure(hasHooks.Error());
    }

    Array<GraphNodeTableEntry> nodes(allocator);
    auto done = ReadGraphNodeTable(allocator, bytes, limits, nodes);
    for (usize index = 0; done && index < nodes.Size(); ++index) {
        done = CollectLevelRecordTags(allocator, table, static_cast<uint32>(WireType::Record),
                                      nodes[index].record, sink);
    }

    return done;
}

Result<void> FinishLevelRecordTags(Allocator& allocator, const AssetTypeHookTable& table,
                                   LevelNodeTagSink& sink) noexcept {
    Array<const void*> hooks(allocator);
    auto done = table.CollectExtensions(LevelRecordTagsExtension, hooks);
    for (usize index = 0; done && index < hooks.Size(); ++index) {
        const auto& hook = *static_cast<const LevelRecordTagsHook*>(hooks[index]);
        if (!level_record_tags::HasKey(sink, hook.key)) {
            done = sink.Add(hook.key, hook.noneValue);
        }
    }

    return done;
}

Result<AssetTypeHookRegistration>
RegisterLevelPlacementRecordTags(AssetTypeHookTable& table, TypeId elementType,
                                 const LevelPlacementRecordTagsHook& hook) noexcept {
    if (elementType == TypeId{} || hook.collect == nullptr) {
        return Result<AssetTypeHookRegistration>::Failure(ErrorCode::InvalidArgument);
    }

    AssetTypeHooks hooks;
    hooks.extension = &hook;
    hooks.extensionKind = LevelPlacementRecordTagsExtension;
    return table.Register(elementType, hooks);
}

Result<void> CollectLevelPlacementRecordTags(Allocator& allocator, const AssetTypeHookTable& table,
                                             Span<const InstancedStruct<>> placements,
                                             LevelNodeTagSink& sink) noexcept {
    using level_record_tags::LogLevelRecordTags;
    const auto hasHooks = level_record_tags::HasHooks(allocator, table);
    if (!hasHooks || !hasHooks.Value()) {
        return hasHooks ? Result<void>::Success() : Result<void>::Failure(hasHooks.Error());
    }

    Array<TypeId> missing(allocator);
    for (const InstancedStruct<>& element : placements) {
        if (element.IsEmpty()) {
            continue;
        }

        const TypeId type = element.Type().Id();
        const auto* const hook = static_cast<const LevelPlacementRecordTagsHook*>(
            table.FindExtension(type, LevelPlacementRecordTagsExtension));
        if (hook == nullptr) {
            if (!missing.Contains(type)) {
                if (auto added = missing.TryPushBack(type); !added) {
                    return added;
                }
            }

            continue;
        }

        if (auto collected = hook->collect(allocator, table, element, sink); !collected) {
            Log::Error(LogLevelRecordTags,
                       "The record tag hook of level placement type {Type} failed: {Error}", type,
                       ErrorCodeName(collected.Error()));
            return collected;
        }
    }

    for (const TypeId& type : missing) {
        Log::Warning(LogLevelRecordTags,
                     "Level placements of type {Type} have no record tag hook; the values they "
                     "override are not tagged",
                     type);
    }

    return missing.IsEmpty() ? Result<void>::Success()
                             : level_record_tags::MarkUnreadable(allocator, table, sink);
}

} // namespace rocks
