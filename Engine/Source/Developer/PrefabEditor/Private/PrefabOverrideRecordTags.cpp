// override 기록의 색인 태그다(Docs/Design/Prefab 16.44절).
#include "PrefabOverrideRecordTags.h"

#include <LevelAssetsEditor/LevelRecordTags.h>
#include <Object/InstancedStruct.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabPlacement.h>
#include <PrefabEditor/PrefabPlacementRecordTags.h>
#include <Serialization/Record.h>

namespace rocks {

namespace prefab_editor_detail {

Result<void> CollectPrefabOverrideRecordTags(Allocator& allocator, const AssetTypeHookTable& table,
                                             const PrefabOverrideSet& set,
                                             LevelNodeTagSink& sink) noexcept {
    for (const PrefabValueOverride& value : set.values) {
        if (auto done = CollectLevelRecordTags(allocator, table, value.wireType,
                                               value.payload.View(), sink);
            !done) {
            return done;
        }
    }

    // struct는 key가 될 수 없으므로 값만 본다. 지운 key에는 값이 없다.
    for (const PrefabKeyOverride& key : set.keys) {
        if (key.valueWireType == 0) {
            continue;
        }

        if (auto done =
                CollectLevelRecordTags(allocator, table, key.valueWireType, key.value.View(), sink);
            !done) {
            return done;
        }
    }

    for (const PrefabAddedNode& node : set.added) {
        if (node.record.IsEmpty()) {
            continue;
        }

        if (auto done = CollectLevelRecordTags(
                allocator, table, static_cast<uint32>(WireType::Record), node.record.View(), sink);
            !done) {
            return done;
        }
    }

    return Result<void>::Success();
}

} // namespace prefab_editor_detail

namespace prefab_placement_record_tags {

Result<void> CollectPlacementTags(Allocator& allocator, const AssetTypeHookTable& table,
                                  const InstancedStruct<>& element,
                                  LevelNodeTagSink& sink) noexcept {
    const PrefabPlacement* const placement = element.Get<PrefabPlacement>();
    return placement != nullptr ? prefab_editor_detail::CollectPrefabOverrideRecordTags(
                                      allocator, table, placement->overrides, sink)
                                : Result<void>::Failure(ErrorCode::TypeMismatch);
}

constexpr LevelPlacementRecordTagsHook PlacementTagsHook{&CollectPlacementTags};

} // namespace prefab_placement_record_tags

Result<AssetTypeHookRegistration>
RegisterPrefabPlacementRecordTags(AssetTypeHookTable& table) noexcept {
    return RegisterLevelPlacementRecordTags(table, GeneratedType<PrefabPlacement>::Id(),
                                            prefab_placement_record_tags::PlacementTagsHook);
}

} // namespace rocks
