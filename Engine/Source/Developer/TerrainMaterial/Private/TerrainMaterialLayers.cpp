#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Text/NamePool.h>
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
#include <NodeGraph/NodePropertyReader.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainMaterial/Nodes/TerrainBlendLayer.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerBlendProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerSampleProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerSwitchProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerWeightProperties.generated.h>
#include <TerrainMaterial/TerrainMaterialLayers.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>

namespace rocks {

namespace {

// 그래프의 노드에서 칠 layer 이름을 모은다. 읽지 못한 노드는 건너뛴다.
class TerrainLayerNameCollector final {
public:
    TerrainLayerNameCollector(const NamePool& graphNames, NamePool& names,
                              Array<Name>& out) noexcept
        : names_(names), out_(out), blend_(Find(graphNames, TerrainLayerBlendNodeType)),
          weight_(Find(graphNames, TerrainLayerWeightNodeType)),
          sample_(Find(graphNames, TerrainLayerSampleNodeType)),
          switch_(Find(graphNames, TerrainLayerSwitchNodeType)) {
    }

    Result<void> AddDocument(const nodegraph::GraphDocument& document) noexcept {
        for (const nodegraph::Graph& graph : document.graphs) {
            for (const nodegraph::GraphNode& node : graph.nodes) {
                if (auto added = AddNode(node); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

private:
    // pool에 없는 이름은 None이다. 그 타입의 노드도 없다.
    static Name Find(const NamePool& pool, StringView text) noexcept {
        auto found = pool.TryFind(text);
        return found ? found.Value() : Name{};
    }

    Result<void> AddNode(const nodegraph::GraphNode& node) noexcept {
        if (node.type.IsNone()) {
            return Result<void>::Success();
        }

        if (node.type == blend_) {
            return AddBlendLayers(node);
        }

        if (node.type == weight_) {
            return AddParameter(node, GeneratedType<TerrainLayerWeightProperties>::Schema());
        }

        if (node.type == sample_) {
            return AddParameter(node, GeneratedType<TerrainLayerSampleProperties>::Schema());
        }

        return node.type == switch_
                   ? AddParameter(node, GeneratedType<TerrainLayerSwitchProperties>::Schema())
                   : Result<void>::Success();
    }

    Result<void> AddBlendLayers(const nodegraph::GraphNode& node) noexcept {
        auto properties = nodegraph::NodePropertyReader::Open(
            TerrainAllocator(), node.properties.bytes.View(),
            GeneratedType<TerrainLayerBlendProperties>::Schema());
        if (!properties) {
            return Skip(properties.Error());
        }

        auto layers = properties.Value().OpenStructArray(
            "layers", GeneratedType<TerrainBlendLayer>::Schema());
        if (!layers) {
            return Skip(layers.Error());
        }

        for (usize index = 0; index < layers.Value().Count(); ++index) {
            auto layer = layers.Value().Element(index);
            auto added = layer ? AddText(layer.Value(), "layerName") : Skip(layer.Error());
            if (!added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddParameter(const nodegraph::GraphNode& node, const TypeSchema& schema) noexcept {
        auto properties = nodegraph::NodePropertyReader::Open(TerrainAllocator(),
                                                              node.properties.bytes.View(), schema);
        return properties ? AddText(properties.Value(), "parameterName") : Skip(properties.Error());
    }

    Result<void> AddText(nodegraph::NodePropertyReader& reader, StringView field) noexcept {
        auto text = reader.ReadText(field);
        if (!text) {
            return Skip(text.Error());
        }

        if (text.Value().IsEmpty()) {
            return Result<void>::Success();
        }

        auto name = names_.TryIntern(text.Value());
        if (!name) {
            return Skip(name.Error());
        }

        // pool의 이름은 대소문자를 구분하지 않는다.
        for (const Name existing : out_) {
            if (existing == name.Value()) {
                return Result<void>::Success();
            }
        }

        return name.Value().IsNone() ? Result<void>::Success() : out_.TryPushBack(name.Value());
    }

    static Result<void> Skip(ErrorCode error) noexcept {
        return error == ErrorCode::OutOfMemory ? Result<void>::Failure(error)
                                               : Result<void>::Success();
    }

    NamePool& names_;
    Array<Name>& out_;
    Name blend_;
    Name weight_;
    Name sample_;
    Name switch_;
};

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

Result<void> CollectLayerNames(EditorPackageSet& packages, ObjectHandle material, NamePool& names,
                               Array<Name>& out) noexcept {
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

    TerrainLayerNameCollector collector(*registry.Names(), names, out);
    auto added = collector.AddDocument(graph);
    for (usize index = 0; added && index < sources.GraphCount(); ++index) {
        added = collector.AddDocument(*sources.Graph(index).document);
    }

    return added;
}

} // namespace

Result<void> CollectTerrainMaterialLayers(EditorPackageSet& packages, ObjectHandle material,
                                          NamePool& names, Array<Name>& out) noexcept {
    out.Clear();
    if (material.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto collected = CollectLayerNames(packages, material, names, out);
    if (!collected) {
        out.Clear();
    }

    return collected;
}

} // namespace rocks
