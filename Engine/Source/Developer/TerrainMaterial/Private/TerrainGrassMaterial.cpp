// 지형 머티리얼의 grass 이름, 물리 머티리얼과 해시 읽기(Docs/Design/Terrain 6.8.2절·4.7절).
#include "TerrainGatheredMaterial.h"
#include "TerrainGrassMaterialHash.h"
#include "TerrainMaterialGraphs.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Material/Material.h>
#include <Material/MaterialGraphReferences.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialLayerResolve.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <TerrainMaterial/Nodes/TerrainGrassInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainGrassOutputProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialOutputProperties.generated.h>
#include <TerrainMaterial/TerrainGrassMaterial.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>

namespace rocks {

namespace {

// 충돌 데이터는 번역이 허용하는 수만큼 담는다.
static_assert(MaxTerrainPhysicalMaterialOutputInputs == TerrainCollisionMaxOutputMaterials);

// 읽을 수 없는 노드는 없는 것과 같다. 번역이 그 노드를 진단한다.
Result<void> SkipOutputNode(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory ? Result<void>::Failure(error) : Result<void>::Success();
}

Result<void> AddGrassInput(nodegraph::NodePropertyReader& input, uint32 index,
                           Array<TerrainGrassMaterialOutput>& out) noexcept {
    auto name = input.ReadText("name");
    if (!name) {
        return SkipOutputNode(name.Error());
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
        return SkipOutputNode(properties.Error());
    }

    auto inputs = properties.Value().OpenStructArray("grassTypes",
                                                     GeneratedType<TerrainGrassInput>::Schema());
    if (!inputs) {
        return SkipOutputNode(inputs.Error());
    }

    for (usize index = 0; index < inputs.Value().Count(); ++index) {
        auto input = inputs.Value().Element(index);
        auto added = input ? AddGrassInput(input.Value(), static_cast<uint32>(index), out)
                           : SkipOutputNode(input.Error());
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 노드의 물리 머티리얼을 차례대로 out에 더한다. 쓸 수 없는 노드면 out이 비어 있다.
Result<void> ReadPhysicalMaterialNode(const nodegraph::GraphNode& node,
                                      Array<AssetId>& out) noexcept {
    auto properties = nodegraph::NodePropertyReader::Open(
        TerrainAllocator(), node.properties.bytes.View(),
        GeneratedType<TerrainPhysicalMaterialOutputProperties>::Schema());
    if (!properties) {
        return SkipOutputNode(properties.Error());
    }

    auto inputs = properties.Value().OpenStructArray(
        "inputs", GeneratedType<TerrainPhysicalMaterialInput>::Schema());
    if (!inputs) {
        return SkipOutputNode(inputs.Error());
    }

    // 상한을 넘은 노드는 번역이 거부한다.
    if (inputs.Value().Count() > MaxTerrainPhysicalMaterialOutputInputs) {
        return Result<void>::Success();
    }

    bool hasMaterial = false;
    for (usize index = 0; index < inputs.Value().Count(); ++index) {
        auto input = inputs.Value().Element(index);
        auto reference = input ? input.Value().OpenStruct(
                                     "physicalMaterial",
                                     GeneratedType<material::MaterialAssetReference>::Schema())
                               : Result<nodegraph::NodePropertyReader>::Failure(input.Error());
        auto id = reference ? reference.Value().ReadGuid("assetId", Guid{})
                            : Result<Guid>::Failure(reference.Error());
        if (!id && id.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(id.Error());
        }

        const AssetId material = id ? AssetId{id.Value()} : AssetId{};
        hasMaterial = hasMaterial || !material.IsNull();
        if (auto added = out.TryPushBack(material); !added) {
            return added;
        }
    }

    if (!hasMaterial) {
        out.Clear();
    }

    return Result<void>::Success();
}

const nodegraph::GraphNode* FindNodeOfType(const nodegraph::GraphDocument& document,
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

const nodegraph::GraphNode* FindGraphNode(const nodegraph::GraphDocument& document,
                                          const Guid& id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return &node;
            }
        }
    }

    return nullptr;
}

// instance의 부모 사슬이 머티리얼에 닿는지다. 너무 긴 사슬은 참이다: 모으기가 그 오류를 낸다.
Result<bool> ReachesRootMaterial(const MaterialCookGatherContext& context,
                                 ObjectHandle material) noexcept {
    ObjectHandle current = material;
    for (usize step = 0; step < MaxMaterialInstanceChain; ++step) {
        auto borrow = context.registry->Resolve<MaterialInstance>(context.access, current);
        auto instance =
            borrow ? borrow.Value().Get() : Result<MaterialInstance*>::Failure(borrow.Error());
        if (!instance) {
            return instance.Error() == ErrorCode::TypeMismatch
                       ? Result<bool>::Success(true)
                       : Result<bool>::Failure(instance.Error());
        }

        current = instance.Value()->parent.Handle();
        if (current.IsNull()) {
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

// 번역이 이 머티리얼의 출력으로 보는 노드(종류마다 하나)를 찾는다: 루트 그래프와 거기서 부르는
// 함수의 그래프다. 번역이 부르지 않는 함수는 보지 않는다: 꺼진 노드의 것, 숨긴 머티리얼 layer의 것,
// 맨 아래 layer의 혼합, 고를 수 있는 layer의 목록. MaterialSample로 닿는 머티리얼의 출력은 이
// 머티리얼의 것이 아니다. 번역은 종류마다 노드를 하나만 받으므로 처음 찾은 것이 그것이다.
class TerrainOutputNodeFinder final {
public:
    TerrainOutputNodeFinder(const MaterialCookGatherContext& context,
                            const TerrainGatheredMaterial& gathered) noexcept
        : context_(context), gathered_(gathered), functions_(TerrainAllocator()) {
    }

    // 종류가 nodeType인 노드다. 없으면 null이다. 오류: 할당 실패.
    Result<const nodegraph::GraphNode*> Find(StringView nodeType) noexcept {
        using Found = Result<const nodegraph::GraphNode*>;
        functions_.Clear();
        const NamePool& names = *context_.registry->Names();
        const auto type = names.TryFind(nodeType);
        if (!type) {
            // 없는 이름의 노드는 없다.
            return type.Error() == ErrorCode::NotFound ? Found::Success(nullptr)
                                                       : Found::Failure(type.Error());
        }

        const nodegraph::GraphDocument& root = gathered_.root->graph;
        const nodegraph::GraphNode* node = FindNodeOfType(root, type.Value());
        if (node != nullptr) {
            return Found::Success(node);
        }

        auto added = AddRootLayers(root);
        if (added) {
            added = AddFunctions(root);
        }

        for (usize index = 0; added && index < functions_.Size(); ++index) {
            const material::MaterialGraphSnapshot* function =
                gathered_.sources.FindFunction(functions_[index]);
            if (function == nullptr) {
                continue;
            }

            node = FindNodeOfType(*function->document, type.Value());
            if (node != nullptr) {
                return Found::Success(node);
            }

            added = AddFunctions(*function->document);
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

    // 켜진 layer 노드가 부르는 함수를 더한다. instance가 덮었으면 덮은 목록이다. 함수 안의 layer
    // 노드는 번역 오류라 루트만 본다.
    Result<void> AddRootLayers(const nodegraph::GraphDocument& root) noexcept {
        Array<material::MaterialLayerOverride> defaults(TerrainAllocator());
        for (const nodegraph::Graph& graph : root.graphs) {
            for (const nodegraph::GraphNode& node : graph.nodes) {
                if (node.enableState == nodegraph::NodeEnableState::Disabled) {
                    continue;
                }

                defaults.Clear();
                auto isLayers = ReadMaterialLayerNode(*context_.registry->Names(), node, defaults);
                if (!isLayers) {
                    // 읽을 수 없는 노드는 번역이 진단한다.
                    if (auto skipped = SkipOutputNode(isLayers.Error()); !skipped) {
                        return skipped;
                    }

                    continue;
                }

                if (!isLayers.Value()) {
                    continue;
                }

                const Array<material::MaterialLayerOverride>& layers =
                    gathered_.inputs.overridesLayers ? gathered_.inputs.layers : defaults;
                if (auto added = AddVisibleLayers(layers.View()); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddVisibleLayers(Span<const material::MaterialLayerOverride> layers) noexcept {
        for (usize index = 0; index < layers.Size(); ++index) {
            const material::MaterialLayerOverride& layer = layers[index];
            if (layer.layer == Guid{} || !layer.visible) {
                continue;
            }

            auto added = AddFunction(layer.layer);
            if (added && index != 0) {
                added = AddFunction(layer.blend);
            }

            if (!added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // document의 켜진 노드가 부르는 함수를 더한다. layer 노드의 것은 뺀다.
    Result<void> AddFunctions(const nodegraph::GraphDocument& document) noexcept {
        Array<MaterialGraphReference> references(TerrainAllocator());
        if (auto collected = CollectMaterialGraphReferences(
                *context_.nodes, *context_.registry->Names(), document, references);
            !collected) {
            return collected;
        }

        for (const MaterialGraphReference& reference : references) {
            const bool isLayerField = reference.field == "layer" || reference.field == "blend" ||
                                      reference.field == "availableLayers" ||
                                      reference.field == "availableBlends";
            if (reference.role != material::MaterialAssetReferenceRole::Function || isLayerField) {
                continue;
            }

            const nodegraph::GraphNode* owner = FindGraphNode(document, reference.node);
            if (owner == nullptr || owner->enableState == nodegraph::NodeEnableState::Disabled) {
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
    if (context.registry == nullptr) {
        return Result<TerrainGrassMaterial>::Failure(ErrorCode::InvalidArgument);
    }

    TerrainGrassMaterial result;
    auto hasRoot = ReachesRootMaterial(context, material);
    if (!hasRoot) {
        return Result<TerrainGrassMaterial>::Failure(hasRoot.Error());
    }

    if (!hasRoot.Value()) {
        return Result<TerrainGrassMaterial>::Success(Move(result));
    }

    const auto read = [&](const TerrainGatheredMaterial& gathered) noexcept -> Result<void> {
        auto hash = TerrainGrassMaterialHash(context, material, gathered);
        if (!hash) {
            return Result<void>::Failure(hash.Error());
        }

        result.hash = hash.Value();
        TerrainOutputNodeFinder finder(context, gathered);
        auto grass = finder.Find(TerrainGrassOutputNodeType);
        if (!grass) {
            return Result<void>::Failure(grass.Error());
        }

        if (grass.Value() != nullptr) {
            if (auto done = ReadGrassNode(*grass.Value(), result.outputs); !done) {
                return done;
            }
        }

        auto physical = finder.Find(TerrainPhysicalMaterialOutputNodeType);
        if (!physical) {
            return Result<void>::Failure(physical.Error());
        }

        return physical.Value() != nullptr
                   ? ReadPhysicalMaterialNode(*physical.Value(), result.physicalMaterials)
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
