#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceLayers.h"

#include "MaterialInstanceAssets.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <EditorFramework/Shell/AppliedDependencyOpener.h>
#include <Material/MaterialFunctionBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCook/MaterialLayerResolve.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

// 레이어마다 여는 에셋의 수다(레이어 함수, 혼합 함수).
constexpr usize AssetsPerLayer = 2;

constexpr StringView LayerFields[] = {"overridesLayerStack", "layers", "deletedParentLayerIds"};

bool SameStackViews(const MaterialLayerStackView& left,
                    const MaterialLayerStackView& right) noexcept {
    if (left.layers.Size() != right.layers.Size() ||
        left.deletedParentLayerIds.Size() != right.deletedParentLayerIds.Size()) {
        return false;
    }

    for (usize index = 0; index < left.layers.Size(); ++index) {
        const MaterialLayerView& a = left.layers[index];
        const MaterialLayerView& b = right.layers[index];
        if (!(a.value.layerId == b.value.layerId) || !(a.value.layer == b.value.layer) ||
            !(a.value.blend == b.value.blend) || a.value.visible != b.value.visible ||
            !(a.displayName.View() == b.displayName.View()) ||
            a.restrictsLayer != b.restrictsLayer || a.restrictsBlend != b.restrictsBlend ||
            a.linkState != b.linkState) {
            return false;
        }
    }

    for (usize index = 0; index < left.deletedParentLayerIds.Size(); ++index) {
        if (!(left.deletedParentLayerIds[index] == right.deletedParentLayerIds[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

bool SameMaterialInstanceLayers(const MaterialInstanceLayers& left,
                                const MaterialInstanceLayers& right) noexcept {
    return left.hasStack == right.hasStack && left.isOverridden == right.isOverridden &&
           left.error == right.error && SameStackViews(left.own, right.own) &&
           SameStackViews(left.parent, right.parent) &&
           left.choices.isLimited == right.choices.isLimited &&
           left.choices.layers == right.choices.layers &&
           left.choices.blends == right.choices.blends;
}

Result<void> ReadMaterialInstanceLayers(EditorPackageSet& packages, ObjectHandle instance,
                                        MaterialInstanceLayers& out,
                                        AppliedAssetReader* applied) noexcept {
    out = MaterialInstanceLayers(out.own.layers.GetAllocator());
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    {
        auto lease = registry.Resolve<MaterialInstance>(access, instance);
        auto source =
            lease ? lease.Value().Get() : Result<MaterialInstance*>::Failure(lease.Error());
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        out.isOverridden = source.Value()->overridesLayerStack;
    }

    uint64 opens = 0;
    AppliedDependencyOpener opener(packages, opens, applied, AssetId{});
    auto read = ReadMaterialLayerStack(registry, access, instance, out.own, &out.parent, &opener);
    if (read && read.Value()) {
        const auto choices =
            ReadMaterialLayerChoices(registry, access, instance, out.choices, &opener);
        if (!choices) {
            read = Result<bool>::Failure(choices.Error());
        }
    }

    if (read) {
        out.hasStack = read.Value();
        return Result<void>::Success();
    }

    if (read.Error() == ErrorCode::Busy || read.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(read.Error());
    }

    out.own.layers.Clear();
    out.own.deletedParentLayerIds.Clear();
    // 부모가 없는 것은 스택의 잘못이 아니다. 줄의 목록이 따로 알린다.
    out.error = read.Error() == ErrorCode::NotFound ? ErrorCode::None : read.Error();
    return Result<void>::Success();
}

Result<void> OpenMaterialLayerAssets(EditorPackageSet& packages,
                                     const MaterialLayerStackView& stack,
                                     Array<ObjectHandle>& out) noexcept {
    out.Clear();
    for (const MaterialLayerView& layer : stack.layers) {
        for (const Guid function : {layer.value.layer, layer.value.blend}) {
            auto opened = OpenMaterialAsset(packages, AssetId{function});
            const bool isOptional = layer.linkState == MaterialLayerLinkState::LinkedToParent &&
                                    opened.Error() != ErrorCode::OutOfMemory;
            if (!opened && !isOptional) {
                return Result<void>::Failure(opened.Error());
            }

            if (auto added = out.TryPushBack(opened ? opened.Value() : ObjectHandle{}); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<bool> WriteMaterialInstanceLayers(EditorPackageSet& packages, ObjectHandle instance,
                                         const MaterialLayerStackView& stack,
                                         Span<const ObjectHandle> assets) noexcept {
    if (assets.Size() != stack.layers.Size() * AssetsPerLayer) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    auto lease = registry.ResolveForWrite<MaterialInstance>(access, instance);
    auto target = lease ? lease.Value().Get() : Result<MaterialInstance*>::Failure(lease.Error());
    if (!target) {
        return Result<bool>::Failure(target.Error());
    }

    MaterialInstance& value = *target.Value();
    if (auto cleared = registry.ClearElements(access, instance, value.layers); !cleared) {
        return Result<bool>::Failure(cleared.Error());
    }

    for (usize index = 0; index < stack.layers.Size(); ++index) {
        auto at = registry.AddElement(access, instance, value.layers);
        if (!at) {
            return Result<bool>::Failure(at.Error());
        }

        const MaterialLayerView& from = stack.layers[index];
        MaterialLayerEntry& entry = value.layers[at.Value()];
        entry.layerId = from.value.layerId;
        entry.visible = from.value.visible;
        entry.restrictToLayerRelatives = from.restrictsLayer;
        entry.restrictToBlendRelatives = from.restrictsBlend;
        entry.linkState = from.linkState;
        Result<void> written = entry.displayName.TryAssign(from.displayName.View());
        if (written) {
            written = registry.SetElementReference(access, instance, value.layers, at.Value(),
                                                   entry.layer, assets[index * AssetsPerLayer]);
        }

        if (written) {
            written = registry.SetElementReference(access, instance, value.layers, at.Value(),
                                                   entry.blend, assets[index * AssetsPerLayer + 1]);
        }

        if (!written) {
            return Result<bool>::Failure(written.Error());
        }
    }

    value.deletedParentLayerIds.Clear();
    if (auto kept = value.deletedParentLayerIds.TryAppend(stack.deletedParentLayerIds.View());
        !kept) {
        return Result<bool>::Failure(kept.Error());
    }

    value.overridesLayerStack = true;
    return Result<bool>::Success(true);
}

Result<bool> ClearMaterialInstanceLayers(EditorPackageSet& packages,
                                         ObjectHandle instance) noexcept {
    ObjectRegistry& registry = packages.Registry();
    auto lease = registry.ResolveForWrite<MaterialInstance>(packages.Access(), instance);
    auto target = lease ? lease.Value().Get() : Result<MaterialInstance*>::Failure(lease.Error());
    if (!target) {
        return Result<bool>::Failure(target.Error());
    }

    MaterialInstance& value = *target.Value();
    if (!value.overridesLayerStack && value.layers.Size() == 0 &&
        value.deletedParentLayerIds.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    if (auto cleared = registry.ClearElements(packages.Access(), instance, value.layers);
        !cleared) {
        return Result<bool>::Failure(cleared.Error());
    }

    value.deletedParentLayerIds.Clear();
    value.overridesLayerStack = false;
    return Result<bool>::Success(true);
}

Span<const StringView> MaterialInstanceLayerFields() noexcept {
    return LayerFields;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
