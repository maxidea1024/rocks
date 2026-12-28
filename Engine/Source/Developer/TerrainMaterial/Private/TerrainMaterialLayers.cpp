#include "TerrainMaterialGraphs.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Error.h>
#include <Core/Text/NamePool.h>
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

Result<void> CollectLayerNames(EditorPackageSet& packages, ObjectHandle material, NamePool& names,
                               Array<Name>& out) noexcept {
    TerrainLayerNameCollector collector(*packages.Registry().Names(), names, out);
    return VisitTerrainMaterialGraphs(
        packages, material,
        TerrainGraphVisitor::CreateLambda(
            [&collector](const nodegraph::GraphDocument& document) noexcept {
                return collector.AddDocument(document);
            }));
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
