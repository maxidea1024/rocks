// 지형 머티리얼의 grass 이름과 해시 읽기(Docs/Design/Terrain 6.8.2절).
#include "TerrainGatheredMaterial.h"
#include "TerrainGrassMaterialHash.h"
#include "TerrainMaterialGraphs.h"

#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Material/Material.h>
#include <Material/MaterialGraphReferences.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/ObjectRegistry.h>
#include <TerrainMaterial/Nodes/TerrainGrassInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainGrassOutputProperties.generated.h>
#include <TerrainMaterial/TerrainGrassMaterial.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>

namespace rocks {

namespace {

// 읽을 수 없는 노드는 grass가 없는 것과 같다. 번역이 그 노드를 진단한다.
Result<void> SkipGrassNode(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory ? Result<void>::Failure(error) : Result<void>::Success();
}

Result<void> AddGrassInput(nodegraph::NodePropertyReader& input, uint32 index,
                           Array<TerrainGrassMaterialOutput>& out) noexcept {
    auto name = input.ReadText("name");
    if (!name) {
        return SkipGrassNode(name.Error());
    }

    // 빈 이름과 None은 이름이 없는 입력이다.
    auto key = TryMakeNameKey(name.Value());
    if (!key || key.Value().IsNone()) {
        return Result<void>::Success();
    }

    for (const TerrainGrassMaterialOutput& existing : out) {
        auto existingKey = TryMakeNameKey(existing.name.View());
        if (existingKey && existingKey.Value() == key.Value()) {
            return Result<void>::Success();
        }
    }

    auto reference =
        input.OpenStruct("grassType", GeneratedType<material::MaterialAssetReference>::Schema());
    auto type = reference ? reference.Value().ReadGuid("assetId", Guid{})
                          : Result<Guid>::Failure(reference.Error());
    if (!type && type.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(type.Error());
    }

    TerrainGrassMaterialOutput output;
    output.grassType = type ? AssetId{type.Value()} : AssetId{};
    output.index = index;
    if (auto named = output.name.TryAssign(name.Value()); !named) {
        return named;
    }

    return out.TryPushBack(Move(output));
}

Result<void> ReadGrassNode(const nodegraph::GraphNode& node,
                           Array<TerrainGrassMaterialOutput>& out) noexcept {
    auto properties =
        nodegraph::NodePropertyReader::Open(TerrainAllocator(), node.properties.bytes.View(),
                                            GeneratedType<TerrainGrassOutputProperties>::Schema());
    if (!properties) {
        return SkipGrassNode(properties.Error());
    }

    auto inputs = properties.Value().OpenStructArray("grassTypes",
                                                     GeneratedType<TerrainGrassInput>::Schema());
    if (!inputs) {
        return SkipGrassNode(inputs.Error());
    }

    for (usize index = 0; index < inputs.Value().Count(); ++index) {
        auto input = inputs.Value().Element(index);
        auto added = input ? AddGrassInput(input.Value(), static_cast<uint32>(index), out)
                           : SkipGrassNode(input.Error());
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

const nodegraph::GraphNode* FindGrassNode(const nodegraph::GraphDocument& document,
                                          Name type) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type == type && node.enableState != nodegraph::NodeEnableState::Disabled) {
                return &node;
            }
        }
    }

    return nullptr;
}

// 번역이 이 머티리얼의 출력으로 보는 GrassOutput 노드를 찾는다: 루트 그래프와 거기서 함수로만
// 닿는 그래프다. MaterialSample로 닿는 머티리얼의 출력은 이 머티리얼의 것이 아니다. 번역은 이
// 노드를 하나만 받으므로 처음 찾은 것이 그것이다.
class GrassNodeFinder final {
public:
    GrassNodeFinder(const MaterialCookGatherContext& context,
                    const TerrainGatheredMaterial& gathered) noexcept
        : context_(context), gathered_(gathered), functions_(TerrainAllocator()) {
    }

    // 없으면 null이다. 오류: 할당 실패.
    Result<const nodegraph::GraphNode*> Find() noexcept {
        using Found = Result<const nodegraph::GraphNode*>;
        const NamePool& names = *context_.registry->Names();
        const auto type = names.TryFind(TerrainGrassOutputNodeType);
        if (!type) {
            // 없는 이름의 노드는 없다.
            return type.Error() == ErrorCode::NotFound ? Found::Success(nullptr)
                                                       : Found::Failure(type.Error());
        }

        const nodegraph::GraphDocument& root = gathered_.root->graph;
        const nodegraph::GraphNode* node = FindGrassNode(root, type.Value());
        if (node != nullptr) {
            return Found::Success(node);
        }

        auto added = AddFunctions(root, gathered_.inputs.overridesLayers);
        for (const material::MaterialLayerOverride& layer : gathered_.inputs.layers) {
            // 덮지 않은 목록은 루트 노드의 것과 같다.
            for (const Guid& function : {layer.layer, layer.blend}) {
                if (added) {
                    added = AddFunction(function);
                }
            }
        }

        for (usize index = 0; added && index < functions_.Size(); ++index) {
            const material::MaterialGraphSnapshot* function =
                gathered_.sources.FindFunction(functions_[index]);
            if (function == nullptr) {
                continue;
            }

            node = FindGrassNode(*function->document, type.Value());
            if (node != nullptr) {
                return Found::Success(node);
            }

            added = AddFunctions(*function->document, false);
        }

        return added ? Found::Success(nullptr) : Found::Failure(added.Error());
    }

private:
    Result<void> AddFunction(Guid function) noexcept {
        if (function == Guid{}) {
            return Result<void>::Success();
        }

        for (const Guid& existing : functions_) {
            if (existing == function) {
                return Result<void>::Success();
            }
        }

        return functions_.TryPushBack(function);
    }

    // document가 부르는 함수를 더한다. skipLayers면 layer 노드의 기본 목록은 뺀다: instance가 덮은
    // 목록이 그것을 대신한다.
    Result<void> AddFunctions(const nodegraph::GraphDocument& document, bool skipLayers) noexcept {
        Array<MaterialGraphReference> references(TerrainAllocator());
        if (auto collected = CollectMaterialGraphReferences(
                *context_.nodes, *context_.registry->Names(), document, references);
            !collected) {
            return collected;
        }

        for (const MaterialGraphReference& reference : references) {
            // 고를 수 있는 layer의 목록은 부르는 것이 아니다.
            const bool isChoice =
                reference.field == "availableLayers" || reference.field == "availableBlends";
            const bool isDefaultLayer = reference.field == "layer" || reference.field == "blend";
            if (reference.role != material::MaterialAssetReferenceRole::Function || isChoice ||
                (skipLayers && isDefaultLayer)) {
                continue;
            }

            if (auto added = AddFunction(reference.asset.value); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    const MaterialCookGatherContext& context_;
    const TerrainGatheredMaterial& gathered_;
    Array<Guid> functions_;
};

} // namespace

Result<TerrainGrassMaterial> TerrainGrassMaterial::Read(const MaterialCookGatherContext& context,
                                                        ObjectHandle material) noexcept {
    TerrainGrassMaterial result;
    const auto read = [&](const TerrainGatheredMaterial& gathered) noexcept -> Result<void> {
        auto hash = TerrainGrassMaterialHash(context, material, gathered);
        if (!hash) {
            return Result<void>::Failure(hash.Error());
        }

        result.hash = hash.Value();
        auto node = GrassNodeFinder(context, gathered).Find();
        if (!node) {
            return Result<void>::Failure(node.Error());
        }

        return node.Value() != nullptr ? ReadGrassNode(*node.Value(), result.outputs)
                                       : Result<void>::Success();
    };
    if (auto done =
            WithTerrainMaterial(context, material, TerrainMaterialVisitor::CreateLambda(read));
        !done) {
        return Result<TerrainGrassMaterial>::Failure(done.Error());
    }

    return Result<TerrainGrassMaterial>::Success(Move(result));
}

} // namespace rocks
