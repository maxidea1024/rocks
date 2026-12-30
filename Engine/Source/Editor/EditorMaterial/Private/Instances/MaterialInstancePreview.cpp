#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstancePreview.h"

#include "../Functions/MaterialSubject.h"
#include "MaterialInstanceAssets.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

// 사슬의 한 마디다.
struct InstanceChainStep {
    // 다음 부모다.
    ObjectHandle parent{};
    AssetId mesh{};
};

Result<InstanceChainStep> ReadInstanceStep(EditorPackageSet& packages,
                                           ObjectHandle instance) noexcept {
    auto lease = packages.Registry().Resolve<MaterialInstance>(packages.Access(), instance);
    if (!lease) {
        return Result<InstanceChainStep>::Failure(lease.Error());
    }

    auto read = lease.Value().Get();
    if (!read) {
        return Result<InstanceChainStep>::Failure(read.Error());
    }

    return Result<InstanceChainStep>::Success(
        {.parent = read.Value()->parent.Handle(), .mesh = read.Value()->preview.mesh.assetId});
}

// target이 Material이면 그 도메인과 메시를 values에 쓴다(메시는 비었을 때만).
bool ReadRootMaterial(EditorPackageSet& packages, ObjectHandle target,
                      MaterialPreviewValues& values) noexcept {
    auto lease = packages.Registry().Resolve<Material>(packages.Access(), target);
    if (!lease) {
        return false;
    }

    auto read = lease.Value().Get();
    if (!read) {
        return false;
    }

    values.domain = read.Value()->traits.domain;
    values.hasStaticMeshInput =
        DeclaresStaticMeshInput(*read.Value(), *packages.Registry().Names());
    if (values.mesh.IsNull()) {
        values.mesh = read.Value()->preview.mesh.assetId;
    }

    return true;
}

} // namespace

MaterialPreviewValues ReadMaterialInstancePreview(EditorPackageSet& packages,
                                                  ObjectHandle instance) noexcept {
    MaterialPreviewValues values;
    ObjectHandle at = instance;
    for (usize depth = 0; depth < MaxMaterialInstanceChain; ++depth) {
        const Result<InstanceChainStep> step = ReadInstanceStep(packages, at);
        if (!step) {
            break;
        }

        if (values.mesh.IsNull()) {
            values.mesh = step.Value().mesh;
        }

        at = step.Value().parent;
        if (at.IsNull()) {
            values.problem = depth == 0 ? MaterialPreviewProblem::NoParent
                                        : MaterialPreviewProblem::MissingParent;
            return values;
        }

        if (ReadRootMaterial(packages, at, values)) {
            return values;
        }
    }

    // 사슬이 끊겼거나 너무 길다.
    values.problem = MaterialPreviewProblem::MissingParent;
    return values;
}

Result<AssetId> ReadMaterialInstanceParent(EditorPackageSet& packages,
                                           ObjectHandle instance) noexcept {
    const Result<InstanceChainStep> step = ReadInstanceStep(packages, instance);
    if (!step) {
        return Result<AssetId>::Failure(step.Error());
    }

    return MaterialAssetIdOf(packages, step.Value().parent);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
