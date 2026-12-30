#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialLayerPicks.h"

#include "../Functions/MaterialFunctionInstanceSettings.h"
#include "../Instances/MaterialHierarchy.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialFunctionLibraryTags.h>
#include <Material/MaterialInstanceParameters.h>
#include <Object/NativeClass.h>

namespace rocks::editor {

namespace {

using material::MaterialFunctionUsage;

// 저장한 파일의 쓰임이다. 일반 함수에는 태그가 없다.
MaterialFunctionUsage SavedUsageOf(const AssetIndexEntry& entry) noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() != MaterialFunctionUsageTagKey) {
            continue;
        }

        return tag.value.View() == MaterialFunctionLayerUsageTagValue
                   ? MaterialFunctionUsage::Layer
                   : MaterialFunctionUsage::LayerBlend;
    }

    return MaterialFunctionUsage::General;
}

Result<MaterialFunctionRoot> ReadRoot(EditorPackageSet& packages,
                                      const AssetIndexEntry& entry) noexcept {
    using RootResult = Result<MaterialFunctionRoot>;
    if (entry.type != ObjectTypeIdOf<MaterialFunction>()) {
        return RootResult::Failure(ErrorCode::TypeMismatch);
    }

    const AssetId function = entry.id;
    if (packages.Find(function) == nullptr) {
        return RootResult::Success({.function = function, .usage = SavedUsageOf(entry)});
    }

    // 저장하지 않은 쓰임을 본다.
    const auto usage = ReadMaterialFunctionUsage(packages, function);
    if (!usage) {
        return RootResult::Failure(usage.Error());
    }

    return RootResult::Success(
        {.function = function, .usage = usage.Value().ValueOr(MaterialFunctionUsage::General)});
}

} // namespace

Result<MaterialFunctionRoot> FindMaterialFunctionRoot(EditorPackageSet& packages,
                                                      const AssetIndex& index,
                                                      AssetId function) noexcept {
    using RootResult = Result<MaterialFunctionRoot>;
    AssetId at = function;
    for (usize depth = 0; depth <= MaxMaterialInstanceChain; ++depth) {
        const Result<const AssetIndexEntry*> entry = index.FindById(at);
        if (!entry) {
            return RootResult::Failure(entry.Error());
        }

        if (entry.Value()->type != ObjectTypeIdOf<MaterialFunctionInstance>()) {
            return ReadRoot(packages, *entry.Value());
        }

        const Result<AssetId> parent = ReadMaterialParentOf(packages, *entry.Value());
        if (!parent) {
            return RootResult::Failure(parent.Error());
        }

        if (parent.Value().IsNull()) {
            return RootResult::Failure(ErrorCode::NotFound);
        }

        at = parent.Value();
    }

    return RootResult::Failure(ErrorCode::CycleDetected);
}

bool CanPickMaterialLayerFunction(EditorPackageSet& packages, const AssetIndex& index,
                                  MaterialLayerSlot slot, AssetId related,
                                  AssetId candidate) noexcept {
    const Result<MaterialFunctionRoot> root = FindMaterialFunctionRoot(packages, index, candidate);
    if (!root) {
        return false;
    }

    const bool isBlend = root.Value().usage == MaterialFunctionUsage::LayerBlend;
    return isBlend == (slot == MaterialLayerSlot::Blend) &&
           (related.IsNull() || root.Value().function == related);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
