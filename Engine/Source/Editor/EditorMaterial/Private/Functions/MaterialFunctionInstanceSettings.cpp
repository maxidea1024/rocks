#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialFunctionInstanceSettings.h"

#include "../Instances/MaterialInstanceAssets.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <EditorMaterial/MaterialInstanceObject.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionBase.generated.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <MaterialCook/MaterialFunctionChain.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

constexpr StringView SettingFields[] = {"parent", "preview"};

Result<ObjectHandle> ParentOf(EditorPackageSet& packages, ObjectHandle instance) noexcept {
    auto lease = packages.Registry().Resolve<MaterialFunctionInstance>(packages.Access(), instance);
    auto source =
        lease ? lease.Value().Get() : Result<MaterialFunctionInstance*>::Failure(lease.Error());
    return source ? Result<ObjectHandle>::Success(source.Value()->parent.Handle())
                  : Result<ObjectHandle>::Failure(source.Error());
}

} // namespace

Result<AssetId> ReadFunctionInstanceParent(EditorPackageSet& packages,
                                           ObjectHandle instance) noexcept {
    const Result<ObjectHandle> parent = ParentOf(packages, instance);
    return parent ? MaterialAssetIdOf(packages, parent.Value())
                  : Result<AssetId>::Failure(parent.Error());
}

Result<void> ReadFunctionInstanceSettings(EditorPackageSet& packages, ObjectHandle instance,
                                          bool showsParent, MaterialInstanceObject& out) noexcept {
    const Result<AssetId> parent = ReadFunctionInstanceParent(packages, instance);
    if (!parent) {
        return Result<void>::Failure(parent.Error());
    }

    auto lease = packages.Registry().Resolve<MaterialFunctionInstance>(packages.Access(), instance);
    auto source =
        lease ? lease.Value().Get() : Result<MaterialFunctionInstance*>::Failure(lease.Error());
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    out.showsFunctionParent = showsParent;
    out.functionParent = {};
    out.functionParent.assetId = parent.Value();
    out.previewMesh = source.Value()->preview.mesh;
    return Result<void>::Success();
}

Result<bool> WriteFunctionInstanceSettings(EditorPackageSet& packages, ObjectHandle instance,
                                           const MaterialInstanceObject& settings,
                                           ObjectHandle parent) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    auto lease = registry.ResolveForWrite<MaterialFunctionInstance>(access, instance);
    auto target =
        lease ? lease.Value().Get() : Result<MaterialFunctionInstance*>::Failure(lease.Error());
    if (!target) {
        return Result<bool>::Failure(target.Error());
    }

    MaterialFunctionInstance& value = *target.Value();
    bool changed = false;
    if (!(value.parent.Handle() == parent)) {
        if (!parent.IsNull()) {
            if (auto typed = registry.Resolve<MaterialFunctionBase>(access, parent); !typed) {
                return Result<bool>::Failure(typed.Error());
            }
        }

        if (auto set = registry.SetReference(access, instance, value.parent, parent); !set) {
            return Result<bool>::Failure(set.Error());
        }

        changed = true;
    }

    if (!(value.preview.mesh.assetId == settings.previewMesh.assetId)) {
        value.preview.mesh = settings.previewMesh;
        changed = true;
    }

    return Result<bool>::Success(changed);
}

Result<Optional<material::MaterialFunctionUsage>>
ReadMaterialFunctionUsage(EditorPackageSet& packages, AssetId asset) noexcept {
    using Out = Result<Optional<material::MaterialFunctionUsage>>;
    ObjectRegistry& registry = packages.Registry();
    Result<ObjectHandle> at = OpenMaterialAsset(packages, asset);
    for (usize step = 0; step <= MaterialFunctionChain::MaxInstances; ++step) {
        if (!at) {
            return Out::Failure(at.Error());
        }

        if (at.Value().IsNull()) {
            return Out::Success({});
        }

        const auto type = registry.AcquireType(packages.Access(), at.Value());
        if (!type) {
            return Out::Failure(type.Error());
        }

        if (!type.Value().IsA(GeneratedType<MaterialFunctionInstance>::Id())) {
            auto lease = registry.Resolve<MaterialFunction>(packages.Access(), at.Value());
            auto function =
                lease ? lease.Value().Get() : Result<MaterialFunction*>::Failure(lease.Error());
            return function ? Out::Success(function.Value()->usage)
                            : Out::Failure(function.Error());
        }

        at = ParentOf(packages, at.Value());
    }

    return Out::Failure(ErrorCode::CycleDetected);
}

Span<const StringView> FunctionInstanceSettingFields() noexcept {
    return SettingFields;
}

Result<void> CheckFunctionInstanceParent(EditorPackageSet& packages, ObjectHandle instance,
                                         ObjectHandle parent) noexcept {
    ObjectRegistry& registry = packages.Registry();
    ObjectHandle current = parent;
    // 자기 자신도 사슬의 한 자리다.
    for (usize step = 1; step <= MaterialFunctionChain::MaxInstances; ++step) {
        if (current == instance) {
            return Result<void>::Failure(ErrorCode::CycleDetected);
        }

        if (current.IsNull()) {
            return Result<void>::Success();
        }

        auto type = registry.AcquireType(packages.Access(), current);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (!type.Value().IsA(GeneratedType<MaterialFunctionInstance>::Id())) {
            return Result<void>::Success();
        }

        const Result<ObjectHandle> next = ParentOf(packages, current);
        if (!next) {
            return Result<void>::Failure(next.Error());
        }

        current = next.Value();
    }

    return Result<void>::Failure(ErrorCode::CapacityExceeded);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
