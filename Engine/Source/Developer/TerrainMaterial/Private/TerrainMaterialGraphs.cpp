// 지형 머티리얼이 쓰는 그래프 모으기(Docs/Design/Terrain 7.9.6절과 8.9.6절).
#include "TerrainMaterialGraphs.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialInstance.generated.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialCookReference.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialCook/MaterialStaticVariant.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

namespace {

// instance가 덮은 머티리얼 layer의 함수다(루트 그래프에는 없다).
Result<void> AddTerrainLayerFunctions(const MaterialStaticVariantInputs& inputs,
                                      Array<MaterialCookReference>& out) noexcept {
    if (!inputs.overridesLayers) {
        return Result<void>::Success();
    }

    for (const material::MaterialLayerOverride& layer : inputs.layers) {
        for (const Guid& function : {layer.layer, layer.blend}) {
            if (function == Guid{}) {
                continue;
            }

            if (auto added = out.TryPushBack(MaterialCookReference{
                    material::MaterialAssetReferenceRole::Function, AssetId{function}, {}});
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> VisitTerrainMaterialGraphs(EditorPackageSet& packages, ObjectHandle material,
                                        const TerrainGraphVisitor& visit) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    auto type = registry.AcquireType(access, material);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    MaterialStaticVariantInputs inputs(TerrainAllocator());
    if (type.Value().IsNativeA(NativeTypeKey<Material>())) {
        inputs.root = material;
    } else if (!type.Value().IsNativeA(NativeTypeKey<MaterialInstance>())) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    } else if (auto resolved =
                   ResolveMaterialStaticVariantInputs(registry, access, material, inputs);
               !resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    Array<MaterialCookReference> layerFunctions(TerrainAllocator());
    if (auto added = AddTerrainLayerFunctions(inputs, layerFunctions); !added) {
        return added;
    }

    auto nodes = material::MaterialNodeLibrary::Get().Current();
    if (!nodes) {
        return Result<void>::Failure(nodes.Error());
    }

    auto borrow = registry.Resolve<Material>(access, inputs.root);
    auto root = borrow ? borrow.Value().Get() : Result<Material*>::Failure(borrow.Error());
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    // 함수 instance는 기반 함수의 그래프로 모인다.
    uint64 opens = 0;
    EditorDependencyOpener opener(packages, opens);
    const MaterialCookGatherContext context{&registry, access, &opener, nodes.Value().Get()};
    const nodegraph::GraphDocument& graph = root.Value()->graph;
    MaterialCookSources sources(TerrainAllocator());
    if (auto gathered = sources.Gather(context, graph, layerFunctions.View()); !gathered) {
        return gathered;
    }

    auto visited = visit.Execute(graph);
    for (usize index = 0; visited && index < sources.GraphCount(); ++index) {
        visited = visit.Execute(*sources.Graph(index).document);
    }

    return visited;
}

} // namespace rocks
