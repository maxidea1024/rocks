#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <WorldBodyEditor/WorldBodyClassUses.h>

// 레벨 배치 원소가 더하는 노드 타입 수집이다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B5).
namespace rocks {

namespace level_placement_types {

constexpr LogCategory LogLevelPlacementTypes{"LevelAssets"};

// hook이 없는 원소 타입과 그 원소 수다(타입마다 경고 하나).
struct MissingTypesHook {
    TypeId type;
    usize count = 0;
};

Result<void> CountMissingTypesHook(Array<MissingTypesHook>& missing, TypeId type) noexcept {
    for (MissingTypesHook& entry : missing) {
        if (entry.type == type) {
            ++entry.count;
            return Result<void>::Success();
        }
    }

    return missing.TryPushBack(MissingTypesHook{type, 1});
}

} // namespace level_placement_types

Result<AssetTypeHookRegistration>
RegisterLevelPlacementTypes(AssetTypeHookTable& table, TypeId elementType,
                            const LevelPlacementTypesHook& hook) noexcept {
    if (elementType == TypeId{} || hook.collect == nullptr) {
        return Result<AssetTypeHookRegistration>::Failure(ErrorCode::InvalidArgument);
    }

    AssetTypeHooks hooks;
    hooks.extension = &hook;
    hooks.extensionKind = LevelPlacementTypesExtension;
    return table.Register(elementType, hooks);
}

Result<void> CollectLevelPlacementTypes(Allocator& allocator, const AssetTypeHookTable* table,
                                        Span<const InstancedStruct<>> placements,
                                        Array<TypeId>& out) noexcept {
    using level_placement_types::LogLevelPlacementTypes;
    out.Clear();
    Array<level_placement_types::MissingTypesHook> missing(allocator);
    for (const InstancedStruct<>& element : placements) {
        if (element.IsEmpty()) {
            continue;
        }

        const TypeId type = element.Type().Id();
        const auto* hook = table != nullptr
                               ? static_cast<const LevelPlacementTypesHook*>(
                                     table->FindExtension(type, LevelPlacementTypesExtension))
                               : nullptr;
        if (hook == nullptr) {
            if (auto counted = level_placement_types::CountMissingTypesHook(missing, type);
                !counted) {
                return counted;
            }

            continue;
        }

        if (auto collected = hook->collect(element, out); !collected) {
            Log::Error(LogLevelPlacementTypes,
                       "Level placement node type hook for type {Type} failed: {Error}", type,
                       ErrorCodeName(collected.Error()));
            return collected;
        }
    }

    SortLevelTypes(out);

    // hook이 없으면 그 원소가 더하는 타입이 쿠킹 키에서 빠질 수 있다(조용히 넘기지 않는다).
    for (const level_placement_types::MissingTypesHook& entry : missing) {
        Log::Warning(LogLevelPlacementTypes,
                     "{Count} level placements of type {Type} have no node type hook; the types "
                     "they add are not part of the level cook key",
                     entry.count, entry.type);
    }

    return Result<void>::Success();
}

void SortLevelTypes(Array<TypeId>& types) noexcept {
    algo::Sort(types.View(), [](const TypeId& left, const TypeId& right) noexcept {
        return GuidLess(left, right);
    });
    usize kept = 0;
    for (usize index = 0; index < types.Size(); ++index) {
        if (kept == 0 || !(types[kept - 1] == types[index])) {
            types[kept++] = types[index];
        }
    }

    // 축소는 실패하지 않는다.
    (void)types.TryResize(kept);
}

Result<void> CollectLevelPlacementClassUses(Allocator& allocator, const AssetTypeHookTable* table,
                                            TypeRegistry& types,
                                            Span<const InstancedStruct<>> placements,
                                            Array<TypeId>& out) noexcept {
    Array<Guid> values(allocator);
    for (const InstancedStruct<>& element : placements) {
        if (element.IsEmpty()) {
            continue;
        }

        const TypeId type = element.Type().Id();
        const auto* hook = table != nullptr
                               ? static_cast<const LevelPlacementTypesHook*>(
                                     table->FindExtension(type, LevelPlacementTypesExtension))
                               : nullptr;
        if (hook == nullptr || hook->collectClassUses == nullptr) {
            continue;
        }

        if (auto collected = hook->collectClassUses(allocator, element, values); !collected) {
            Log::Error(level_placement_types::LogLevelPlacementTypes,
                       "Level placement class use hook for type {Type} failed: {Error}", type,
                       ErrorCodeName(collected.Error()));
            return collected;
        }
    }

    return AddRegisteredClasses(types, values, out);
}

Result<void> CollectLevelPlacementSources(const AssetTypeHookTable* table,
                                          Span<const InstancedStruct<>> placements,
                                          Array<AssetId>& out) noexcept {
    for (const InstancedStruct<>& element : placements) {
        if (element.IsEmpty() || table == nullptr) {
            continue;
        }

        const TypeId type = element.Type().Id();
        const auto* hook = static_cast<const LevelPlacementTypesHook*>(
            table->FindExtension(type, LevelPlacementTypesExtension));
        if (hook == nullptr || hook->collectSources == nullptr) {
            continue;
        }

        if (auto collected = hook->collectSources(element, out); !collected) {
            Log::Error(level_placement_types::LogLevelPlacementTypes,
                       "Level placement source hook for type {Type} failed: {Error}", type,
                       ErrorCodeName(collected.Error()));
            return collected;
        }
    }

    algo::Sort(out.View(), [](const AssetId& left, const AssetId& right) noexcept {
        return GuidLess(left.value, right.value);
    });
    usize kept = 0;
    for (usize index = 0; index < out.Size(); ++index) {
        if (kept == 0 || !(out[kept - 1] == out[index])) {
            out[kept++] = out[index];
        }
    }

    // 축소는 실패하지 않는다.
    (void)out.TryResize(kept);
    return Result<void>::Success();
}

} // namespace rocks
