// 지형 머티리얼이 쓰는 그래프 모으기(Docs/Design/Terrain 7.9.6절과 8.9.6절).
#include "TerrainMaterialGraphs.h"

#include "TerrainGatheredMaterial.h"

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

Result<void> WithTerrainMaterial(const MaterialCookGatherContext& context, ObjectHandle material,
                                 const TerrainMaterialVisitor& visit) noexcept {
    if (context.registry == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectRegistry& registry = *context.registry;
    auto type = registry.AcquireType(context.access, material);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    TerrainGatheredMaterial gathered;
    if (type.Value().IsNativeA(NativeTypeKey<Material>())) {
        gathered.inputs.root = material;
    } else if (!type.Value().IsNativeA(NativeTypeKey<MaterialInstance>())) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    } else if (auto resolved = ResolveMaterialStaticVariantInputs(registry, context.access,
                                                                  material, gathered.inputs);
               !resolved) {
        return resolved;
    }

    Array<MaterialCookReference> layerFunctions(TerrainAllocator());
    if (auto added = AddTerrainLayerFunctions(gathered.inputs, layerFunctions); !added) {
        return added;
    }

    auto borrow = registry.Resolve<Material>(context.access, gathered.inputs.root);
    auto root = borrow ? borrow.Value().Get() : Result<Material*>::Failure(borrow.Error());
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    // 함수 instance는 기반 함수의 그래프로 모인다.
    gathered.root = root.Value();
    if (auto done = gathered.sources.Gather(context, gathered.root->graph, layerFunctions.View());
        !done) {
        return done;
    }

    return visit.Execute(gathered);
}

Result<void> VisitTerrainMaterialGraphs(EditorPackageSet& packages, ObjectHandle material,
                                        const TerrainGraphVisitor& visit) noexcept {
    auto nodes = material::MaterialNodeLibrary::Get().Current();
    if (!nodes) {
        return Result<void>::Failure(nodes.Error());
    }

    uint64 opens = 0;
    EditorDependencyOpener opener(packages, opens);
    const MaterialCookGatherContext context{&packages.Registry(), packages.Access(), &opener,
                                            nodes.Value().Get()};
    const auto visitGraphs = [&visit](const TerrainGatheredMaterial& gathered) noexcept {
        auto visited = visit.Execute(gathered.root->graph);
        for (usize index = 0; visited && index < gathered.sources.GraphCount(); ++index) {
            visited = visit.Execute(*gathered.sources.Graph(index).document);
        }

        return visited;
    };
    return WithTerrainMaterial(context, material,
                               TerrainMaterialVisitor::CreateLambda(visitGraphs));
}

} // namespace rocks
