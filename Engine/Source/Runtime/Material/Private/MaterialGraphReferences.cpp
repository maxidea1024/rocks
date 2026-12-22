#include <Core/Memory/SystemAllocator.h>
#include <Material/MaterialGraphReferences.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <NodeGraph/NodePropertyReader.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AttributeLayersProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.generated.h>

// 그래프 에셋 참조 수집이다(Docs/Design/MaterialSystem 19.4.3절 "참조 선언").
namespace rocks {

namespace {

using material::MaterialAssetReferenceRole;

Result<void> Add(Array<MaterialGraphReference>& out, MaterialAssetReferenceRole role, Guid id,
                 Guid node, StringView field, bool parameterDefault = false) noexcept {
    if (id == Guid{}) {
        return Result<void>::Success();
    }

    return out.TryPushBack(
        MaterialGraphReference{role, AssetId{id}, node, field, parameterDefault});
}

// 그래프 노드 하나가 참조하는 에셋 id다(field는 MaterialAssetReference 칸 — 읽지 못하면 null,
// 번역이 진단한다). 오류: 할당 실패.
Result<AssetId> NodeAssetReference(const nodegraph::GraphNode& node, const TypeSchema& schema,
                                   StringView field) noexcept {
    SystemAllocator scratch;
    auto reader =
        nodegraph::NodePropertyReader::Open(scratch, node.properties.bytes.View(), schema);
    auto reference = reader ? reader.Value().OpenStruct(
                                  field, GeneratedType<material::MaterialAssetReference>::Schema())
                            : Result<nodegraph::NodePropertyReader>::Failure(reader.Error());
    auto id = reference ? reference.Value().ReadGuid("assetId", Guid{})
                        : Result<Guid>::Failure(reference.Error());
    if (!id) {
        return id.Error() == ErrorCode::OutOfMemory ? Result<AssetId>::Failure(id.Error())
                                                    : Result<AssetId>::Success(AssetId{});
    }

    return Result<AssetId>::Success(AssetId{id.Value()});
}

// 파라미터 노드가 이름(parameterName)을 가졌는가(이름이 빈 파라미터 샘플은 보통 샘플이다 — UE
// TextureSampleParameter의 이름 없는 경로). 읽지 못하면 거짓이다(번역이 진단한다). 오류: 할당 실패.
Result<bool> HasParameterName(const nodegraph::GraphNode& node, const TypeSchema& schema) noexcept {
    SystemAllocator scratch;
    auto reader =
        nodegraph::NodePropertyReader::Open(scratch, node.properties.bytes.View(), schema);
    auto name = reader ? reader.Value().ReadText("parameterName")
                       : Result<StringView>::Failure(reader.Error());
    if (!name) {
        return name.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(name.Error())
                                                      : Result<bool>::Success(false);
    }

    return Result<bool>::Success(!name.Value().IsEmpty());
}

// 레이어 노드(AttributeLayers·LayerStack)의 레이어·혼합 함수와 LayerStack 쓸 수 있는 목록의 에셋
// id를 out에 더한다(읽지 못하는 칸은 건너뛴다 — 번역이 진단한다). 오류: 할당 실패.
Result<void> LayerReferences(const nodegraph::GraphNode& node, const TypeSchema& schema, bool stack,
                             Array<MaterialGraphReference>& out) noexcept {
    SystemAllocator scratch;
    auto reader =
        nodegraph::NodePropertyReader::Open(scratch, node.properties.bytes.View(), schema);
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(reader.Error())
                                                        : Result<void>::Success();
    }

    const auto add = [&](nodegraph::NodePropertyReader& element, StringView field) noexcept {
        auto reference =
            element.OpenStruct(field, GeneratedType<material::MaterialAssetReference>::Schema());
        auto id = reference ? reference.Value().ReadGuid("assetId", Guid{})
                            : Result<Guid>::Failure(reference.Error());
        if (!id) {
            return id.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(id.Error())
                                                        : Result<void>::Success();
        }

        return Add(out, MaterialAssetReferenceRole::Function, id.Value(), node.id, field);
    };

    auto defaults = reader.Value().OpenStruct(
        "defaultLayers", GeneratedType<material::LayerStackDefaults>::Schema());
    auto layers = defaults ? defaults.Value().OpenStructArray(
                                 "layers", GeneratedType<material::LayerStackLayer>::Schema())
                           : Result<nodegraph::NodePropertyList>::Failure(defaults.Error());
    for (usize at = 0; layers && at < layers.Value().Count(); ++at) {
        auto element = layers.Value().Element(at);
        if (!element) {
            break;
        }

        const StringView fields[] = {"layer", "blend"};
        for (StringView field : fields) {
            if (auto added = add(element.Value(), field); !added) {
                return added;
            }
        }
    }

    if (!stack) {
        return Result<void>::Success();
    }

    const StringView lists[] = {"availableLayers", "availableBlends"};
    for (StringView list : lists) {
        auto entries = reader.Value().OpenStructArray(
            list, GeneratedType<material::MaterialAssetReference>::Schema());
        for (usize at = 0; entries && at < entries.Value().Count(); ++at) {
            auto element = entries.Value().Element(at);
            auto id = element ? element.Value().ReadGuid("assetId", Guid{})
                              : Result<Guid>::Failure(element.Error());
            if (id) {
                if (auto added =
                        Add(out, MaterialAssetReferenceRole::Function, id.Value(), node.id, list);
                    !added) {
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

// 참조를 선언한 노드 정의와 그 종류 Name이다.
struct DeclaredNode {
    Name type;
    const material::MaterialNodeDefinition* definition = nullptr;
};

} // namespace

Result<void> CollectMaterialGraphReferences(const material::MaterialNodeSnapshot& nodes,
                                            const NamePool& names,
                                            const nodegraph::GraphDocument& document,
                                            Array<MaterialGraphReference>& out) noexcept {
    auto layers = names.TryFind("Material.AttributeLayers");
    auto stack = names.TryFind("Material.LayerStack");
    // 참조를 선언한 노드 정의와 그 Name이다(풀에 없는 이름은 문서에도 없다).
    SystemAllocator scratch;
    Array<DeclaredNode> declaredNodes(scratch);
    for (const material::MaterialNodeGroup& group : nodes.Groups()) {
        for (const Span<const material::MaterialNodeDefinition> list : group.definitions) {
            for (const material::MaterialNodeDefinition& definition : list) {
                if (definition.assetReferences.IsEmpty() ||
                    definition.propertiesSchema == nullptr) {
                    continue;
                }

                auto type = names.TryFind(definition.type);
                if (type) {
                    if (auto pushed =
                            declaredNodes.TryPushBack(DeclaredNode{type.Value(), &definition});
                        !pushed) {
                        return pushed;
                    }
                }
            }
        }
    }

    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const bool stacked = stack && node.type == stack.Value();
            if (stacked || (layers && node.type == layers.Value())) {
                if (auto read = LayerReferences(
                        node,
                        stacked ? GeneratedType<material::LayerStackProperties>::Schema()
                                : GeneratedType<material::AttributeLayersProperties>::Schema(),
                        stacked, out);
                    !read) {
                    return read;
                }

                continue;
            }

            // 노드 정의의 참조 선언이다(선언한 정의의 이름은 호출마다 한 번 찾는다).
            for (const DeclaredNode& declared : declaredNodes) {
                if (!(node.type == declared.type)) {
                    continue;
                }

                const material::MaterialNodeDefinition& definition = *declared.definition;
                for (const material::MaterialAssetReferenceField& field :
                     definition.assetReferences) {
                    auto asset =
                        NodeAssetReference(node, definition.propertiesSchema(), field.field);
                    if (!asset) {
                        return Result<void>::Failure(asset.Error());
                    }

                    bool parameterDefault = false;
                    if (material::HasNodeFlag(definition.flags,
                                              material::MaterialNodeFlags::Parameter)) {
                        for (StringView nonSemantic : definition.nonSemanticFields) {
                            parameterDefault = parameterDefault || nonSemantic == field.field;
                        }
                    }

                    if (parameterDefault) {
                        auto named = HasParameterName(node, definition.propertiesSchema());
                        if (!named) {
                            return Result<void>::Failure(named.Error());
                        }

                        parameterDefault = named.Value();
                    }

                    if (auto added = Add(out, field.role, asset.Value().value, node.id, field.field,
                                         parameterDefault);
                        !added) {
                        return added;
                    }
                }
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
