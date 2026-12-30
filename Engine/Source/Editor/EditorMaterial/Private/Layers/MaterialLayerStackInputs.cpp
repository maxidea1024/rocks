#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialLayerStackInputs.h"

#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/Nodes/Functions/FunctionInputPinType.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackInput.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks::editor {

namespace {

using material::LayerStackInput;
using nodegraph::NodePropertyReader;
using nodegraph::NodePropertyWriter;

constexpr StringView LayerStackNodeType = "Material.LayerStack";
constexpr StringView LayerStackFunctionFields[] = {"availableLayers", "availableBlends"};
constexpr StringView LayerStackInputsField = "layerInputs";
constexpr StringView LayerStackInputNameField = "inputName";
constexpr StringView LayerStackInputTypeField = "inputType";

// 순서를 정할 입력 하나다.
struct SortedInput {
    LayerStackInput input;
    NameLease text;
};

const TypeSchema& StackSchema() noexcept {
    return GeneratedType<material::LayerStackProperties>::Schema();
}

bool HasInput(Span<const LayerStackInput> inputs, const LayerStackInput& input) noexcept {
    for (const LayerStackInput& other : inputs) {
        if (other.inputType == input.inputType && other.inputName == input.inputName) {
            return true;
        }
    }

    return false;
}

// 저장된 입력을 읽는다.
Result<void> ReadStackInputs(NamePool& names, NodePropertyReader& reader,
                             Array<LayerStackInput>& out) noexcept {
    auto list =
        reader.OpenStructArray(LayerStackInputsField, GeneratedType<LayerStackInput>::Schema());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    const int64 defaultType = static_cast<int64>(LayerStackInput().inputType);
    for (usize index = 0; index < list.Value().Count(); ++index) {
        auto item = list.Value().Element(index);
        if (!item) {
            return Result<void>::Failure(item.Error());
        }

        auto text = item.Value().ReadText(LayerStackInputNameField);
        auto type = item.Value().ReadInteger(LayerStackInputTypeField, defaultType);
        if (!text || !type) {
            return Result<void>::Failure(!text ? text.Error() : type.Error());
        }

        // 모르는 종류는 맞는 함수 입력이 없으므로 없어진 것으로 센다.
        auto name = names.TryIntern(text.Value());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        LayerStackInput input;
        input.inputName = name.Value();
        input.inputType = material::IsKnownFunctionInputType(type.Value())
                              ? static_cast<material::FunctionInputType>(type.Value())
                              : material::FunctionInputType::StaticBool;
        if (auto added = out.TryPushBack(input); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 종류, 이름(대소문자 무시) 순으로 둔다.
Result<void> SortInputs(NamePool& names, Span<const LayerStackInput> inputs,
                        Array<SortedInput>& out) noexcept {
    out.Clear();
    for (const LayerStackInput& input : inputs) {
        SortedInput sorted;
        sorted.input = input;
        if (!input.inputName.IsNone()) {
            auto text = names.Acquire(input.inputName);
            if (!text) {
                return Result<void>::Failure(text.Error());
            }

            sorted.text = Move(text.Value());
        }

        if (auto added = out.TryPushBack(Move(sorted)); !added) {
            return added;
        }
    }

    out.Sort([](const SortedInput& left, const SortedInput& right) noexcept {
        return left.input.inputType != right.input.inputType
                   ? left.input.inputType < right.input.inputType
                   : CompareIgnoringAsciiCase(left.text.View(), right.text.View()) < 0;
    });
    return Result<void>::Success();
}

Result<void> WriteStackInputs(Allocator& allocator, Span<const SortedInput> inputs,
                              NodePropertyWriter& writer) noexcept {
    const TypeSchema& schema = GeneratedType<LayerStackInput>::Schema();
    Array<Array<uint8>> records(allocator);
    for (const SortedInput& input : inputs) {
        NodePropertyWriter record(allocator, schema);
        if (auto written = record.WriteText(LayerStackInputNameField, input.text.View());
            !written) {
            return written;
        }

        if (auto written = record.WriteEnum(LayerStackInputTypeField, input.input.inputType);
            !written) {
            return written;
        }

        auto bytes = record.Finish();
        if (!bytes) {
            return Result<void>::Failure(bytes.Error());
        }

        if (auto added = records.TryPushBack(Move(bytes.Value())); !added) {
            return added;
        }
    }

    return writer.WriteRecordArray(LayerStackInputsField, schema, records.View());
}

} // namespace

bool IsLayerStackNode(const material::MaterialNodeDefinition& definition) noexcept {
    return definition.type == LayerStackNodeType;
}

Result<void> ReadLayerStackFunctions(Allocator& allocator, Span<const uint8> properties,
                                     Array<AssetId>& out) noexcept {
    out.Clear();
    auto reader = NodePropertyReader::Open(allocator, properties, StackSchema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    for (const StringView field : LayerStackFunctionFields) {
        auto list = reader.Value().OpenStructArray(
            field, GeneratedType<material::MaterialAssetReference>::Schema());
        if (!list) {
            return Result<void>::Failure(list.Error());
        }

        for (usize index = 0; index < list.Value().Count(); ++index) {
            auto item = list.Value().Element(index);
            if (!item) {
                return Result<void>::Failure(item.Error());
            }

            auto id = item.Value().ReadGuid("assetId", Guid{});
            if (!id) {
                return Result<void>::Failure(id.Error());
            }

            const AssetId function{id.Value()};
            if (function.IsNull() || out.Contains(function)) {
                continue;
            }

            if (auto added = out.TryPushBack(function); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<bool> UpdateLayerStackInputs(Allocator& allocator, NamePool& names,
                                    Span<const LayerStackInput> available,
                                    Array<uint8>& properties) noexcept {
    using Out = Result<bool>;
    auto reader = NodePropertyReader::Open(allocator, properties.View(), StackSchema());
    if (!reader) {
        return Out::Failure(reader.Error());
    }

    Array<LayerStackInput> stored(allocator);
    if (auto read = ReadStackInputs(names, reader.Value(), stored); !read) {
        return Out::Failure(read.Error());
    }

    Array<LayerStackInput> kept(allocator);
    for (const LayerStackInput& input : stored) {
        if (!HasInput(available, input) || HasInput(kept.View(), input)) {
            continue;
        }

        if (auto added = kept.TryPushBack(input); !added) {
            return Out::Failure(added.Error());
        }
    }

    const usize keptCount = kept.Size();
    for (const LayerStackInput& input : available) {
        if (HasInput(kept.View(), input)) {
            continue;
        }

        if (auto added = kept.TryPushBack(input); !added) {
            return Out::Failure(added.Error());
        }
    }

    if (keptCount == stored.Size() && keptCount == kept.Size()) {
        return Out::Success(false);
    }

    Array<SortedInput> sorted(allocator);
    if (auto made = SortInputs(names, kept.View(), sorted); !made) {
        return Out::Failure(made.Error());
    }

    NodePropertyWriter writer(allocator, StackSchema());
    if (auto written = WriteStackInputs(allocator, sorted.View(), writer); !written) {
        return Out::Failure(written.Error());
    }

    const StringView replaced[] = {LayerStackInputsField};
    if (auto copied = writer.CopyFieldsExcept(reader.Value(), replaced); !copied) {
        return Out::Failure(copied.Error());
    }

    auto record = writer.Finish();
    if (!record) {
        return Out::Failure(record.Error());
    }

    properties = Move(record.Value());
    return Out::Success(true);
}

Result<void> AppendLostLayerStackEdges(Allocator& allocator, NamePool& names,
                                       const material::MaterialNodeDefinition& definition,
                                       Span<const uint8> properties,
                                       Span<const nodegraph::GraphEdge> incoming,
                                       Array<nodegraph::GraphEdge>& out) noexcept {
    if (incoming.IsEmpty() || definition.dynamicPins == nullptr) {
        return Result<void>::Success();
    }

    // 입력 핀은 속성만으로 정해진다.
    const nodegraph::GraphDocument document(allocator);
    const nodegraph::Graph graph(allocator);
    nodegraph::GraphNode node(allocator);
    if (auto copied = node.properties.bytes.TryAppend(properties); !copied) {
        return copied;
    }

    nodegraph::PinList pins(allocator);
    if (auto made =
            definition.dynamicPins(nodegraph::DynamicPinsInput{document, graph, node, names}, pins);
        !made) {
        return made;
    }

    for (const nodegraph::GraphEdge& edge : incoming) {
        if (pins.Find(edge.toPin) != nullptr) {
            continue;
        }

        if (auto added = out.TryPushBack(edge); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
