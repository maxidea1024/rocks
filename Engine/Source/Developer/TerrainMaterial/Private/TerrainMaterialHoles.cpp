#include "TerrainMaterialGraphs.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Error.h>
#include <Core/Text/NamePool.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialCook/MaterialStaticVariant.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainMaterial/TerrainMaterialHoles.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>

namespace rocks {

namespace {

bool HasNodeOfType(const nodegraph::GraphDocument& document, Name type) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type == type) {
                return true;
            }
        }
    }

    return false;
}

} // namespace

Result<TerrainHoleMasking> ResolveTerrainHoleMasking(ObjectRegistry& registry,
                                                     const ObjectAccessContext& access,
                                                     ObjectHandle material) noexcept {
    if (material.IsNull()) {
        return Result<TerrainHoleMasking>::Failure(ErrorCode::InvalidArgument);
    }

    auto type = registry.AcquireType(access, material);
    if (!type) {
        return Result<TerrainHoleMasking>::Failure(type.Error());
    }

    // 루트 머티리얼은 자기 값이고, instance는 사슬을 합친 값이다.
    ObjectHandle rootHandle = material;
    MaterialStaticVariantInputs inputs(TerrainAllocator());
    const bool isInstance = !type.Value().IsNativeA(NativeTypeKey<Material>());
    if (isInstance) {
        if (auto resolved = ResolveMaterialStaticVariantInputs(registry, access, material, inputs);
            !resolved) {
            return Result<TerrainHoleMasking>::Failure(resolved.Error());
        }

        rootHandle = inputs.root;
    }

    auto borrow = registry.Resolve<Material>(access, rootHandle);
    auto root = borrow ? borrow.Value().Get() : Result<Material*>::Failure(borrow.Error());
    if (!root) {
        return Result<TerrainHoleMasking>::Failure(root.Error());
    }

    const material::MaterialTraitsDesc& rootTraits = root.Value()->traits;
    const BlendMode blendMode = isInstance ? inputs.traits.blendMode : rootTraits.blendMode;
    if (blendMode != BlendMode::Opaque) {
        return Result<TerrainHoleMasking>::Success(TerrainHoleMasking::Unchanged);
    }

    // 합친 traits는 엔진 기본 표시를 끄므로 루트에서 읽는다.
    return Result<TerrainHoleMasking>::Success(rootTraits.engineDefaultMaterial
                                                   ? TerrainHoleMasking::Impossible
                                                   : TerrainHoleMasking::OverrideToMasked);
}

Result<bool> HasTerrainVisibilityMask(EditorPackageSet& packages, ObjectHandle material) noexcept {
    if (material.IsNull()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const NamePool& names = *packages.Registry().Names();
    bool hasMask = false;
    const auto look = [&](const nodegraph::GraphDocument& document) noexcept -> Result<void> {
        // 그래프를 여는 동안 이름이 새로 생기므로 볼 때마다 찾는다. 없는 이름의 노드는 없다.
        const auto type = names.TryFind(TerrainVisibilityMaskNodeType);
        hasMask = hasMask || (type && HasNodeOfType(document, type.Value()));
        return Result<void>::Success();
    };
    if (auto visited =
            VisitTerrainMaterialGraphs(packages, material, TerrainGraphVisitor::CreateLambda(look));
        !visited) {
        return Result<bool>::Failure(visited.Error());
    }

    return Result<bool>::Success(hasMask);
}

} // namespace rocks
