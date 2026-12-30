#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialConvertEdit.h"

#include "MaterialNodeDraft.h"
#include "MaterialOperatorEdit.h"
#include "MaterialRecordItems.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Core/Math/Color.h>
#include <Core/Move.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/Nodes/Math/ConvertInput.generated.h>
#include <MaterialSchema/Nodes/Math/ConvertInput.h>
#include <MaterialSchema/Nodes/Math/ConvertMapping.generated.h>
#include <MaterialSchema/Nodes/Math/ConvertMapping.h>
#include <MaterialSchema/Nodes/Math/ConvertOutput.generated.h>
#include <MaterialSchema/Nodes/Math/ConvertOutput.h>
#include <MaterialSchema/Nodes/Math/MathNodeEnums.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyList.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks::editor {

namespace {

using material::ConvertValueType;
using nodegraph::NodePropertyReader;
using nodegraph::NodePropertyWriter;
using nodegraph::PinDirection;

constexpr StringView MappingsField = "convertMappings";
constexpr StringView PinTypeField = "type";
constexpr StringView PinValueField = "defaultValue";
constexpr StringView ColorChannels[MaxGraphInnerPins] = {"r", "g", "b", "a"};
// 적지 않은 값이다(LinearColor의 기본값).
constexpr float ChannelDefaults[MaxGraphInnerPins] = {0.0f, 0.0f, 0.0f, 1.0f};

// Convert의 한쪽 핀 배열이다.
struct ConvertPinArray {
    StringView field;
    const TypeSchema& element;
};

ConvertPinArray PinArrayOf(PinDirection direction) noexcept {
    return direction == PinDirection::Input
               ? ConvertPinArray{"convertInputs", GeneratedType<material::ConvertInput>::Schema()}
               : ConvertPinArray{"convertOutputs",
                                 GeneratedType<material::ConvertOutput>::Schema()};
}

uint32 ComponentsOf(int64 type) noexcept {
    switch (static_cast<ConvertValueType>(type)) {
    case ConvertValueType::Scalar:
        return 1;
    case ConvertValueType::Vector2:
        return 2;
    case ConvertValueType::Vector3:
        return 3;
    case ConvertValueType::Vector4:
        return 4;
    }

    return 0;
}

// convertMappings의 원소 하나다.
struct Mapping {
    int64 input = 0;
    int64 inputComponent = 0;
    int64 output = 0;
    int64 outputComponent = 0;

    bool operator==(const Mapping&) const noexcept = default;

    bool HasOutput(const Mapping& other) const noexcept {
        return output == other.output && outputComponent == other.outputComponent;
    }
};

Result<void> ReadMappings(NodePropertyReader& reader, Array<Mapping>& out) noexcept {
    auto items =
        reader.OpenStructArray(MappingsField, GeneratedType<material::ConvertMapping>::Schema());
    if (!items) {
        return Result<void>::Failure(items.Error());
    }

    for (usize index = 0; index < items.Value().Count(); ++index) {
        auto item = items.Value().Element(index);
        if (!item) {
            return Result<void>::Failure(item.Error());
        }

        const Result<int64> input = item.Value().ReadInteger("inputIndex", 0);
        const Result<int64> inputComponent = item.Value().ReadInteger("inputComponentIndex", 0);
        const Result<int64> output = item.Value().ReadInteger("outputIndex", 0);
        const Result<int64> outputComponent = item.Value().ReadInteger("outputComponentIndex", 0);
        if (!input || !inputComponent || !output || !outputComponent) {
            return Result<void>::Failure(!input            ? input.Error()
                                         : !inputComponent ? inputComponent.Error()
                                         : !output         ? output.Error()
                                                           : outputComponent.Error());
        }

        if (auto added = out.TryPushBack(
                {input.Value(), inputComponent.Value(), output.Value(), outputComponent.Value()});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> WriteMappings(Allocator& allocator, Span<const Mapping> mappings,
                           NodePropertyWriter& writer) noexcept {
    const TypeSchema& schema = GeneratedType<material::ConvertMapping>::Schema();
    Array<Array<uint8>> items(allocator);
    for (const Mapping& mapping : mappings) {
        NodePropertyWriter item(allocator, schema);
        const struct {
            StringView field;
            int64 value;
        } parts[] = {{"inputIndex", mapping.input},
                     {"inputComponentIndex", mapping.inputComponent},
                     {"outputIndex", mapping.output},
                     {"outputComponentIndex", mapping.outputComponent}};
        for (const auto& part : parts) {
            if (auto written = item.WriteInteger(part.field, part.value); !written) {
                return written;
            }
        }

        if (auto added = AddRecordItem(item, items); !added) {
            return added;
        }
    }

    return writer.WriteRecordArray(MappingsField, schema, items.View());
}

// 한 핀의 값 넷이다.
Result<void> ReadPinValue(NodePropertyReader& pin, float (&out)[MaxGraphInnerPins]) noexcept {
    auto color = pin.OpenStruct(PinValueField, GeneratedType<LinearColor>::Schema());
    if (!color) {
        return Result<void>::Failure(color.Error());
    }

    for (usize index = 0; index < MaxGraphInnerPins; ++index) {
        const Result<float> channel =
            color.Value().ReadFloat(ColorChannels[index], ChannelDefaults[index]);
        if (!channel) {
            return Result<void>::Failure(channel.Error());
        }

        out[index] = channel.Value();
    }

    return Result<void>::Success();
}

// direction 쪽의 안쪽 핀을 out에 더한다. 핀의 차례가 배열의 차례다.
Result<void> ReadRows(NodePropertyReader& reader, Span<const nodegraph::PinDescriptor> pins,
                      PinDirection direction, Array<GraphInnerPinRow>& out) noexcept {
    const ConvertPinArray array = PinArrayOf(direction);
    auto items = reader.OpenStructArray(array.field, array.element);
    if (!items) {
        return Result<void>::Failure(items.Error());
    }

    usize index = 0;
    for (const nodegraph::PinDescriptor& pin : pins) {
        if (pin.direction != direction || index >= items.Value().Count()) {
            continue;
        }

        auto item = items.Value().Element(index);
        const Result<int64> type =
            item ? item.Value().ReadInteger(PinTypeField, 0) : Result<int64>::Failure(item.Error());
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        GraphInnerPinRow row;
        row.pin = pin.key;
        row.direction = direction;
        row.count = ComponentsOf(type.Value());
        if (auto read = ReadPinValue(item.Value(), row.values); !read) {
            return read;
        }

        if (auto added = out.TryPushBack(row); !added) {
            return added;
        }

        ++index;
    }

    return Result<void>::Success();
}

// rows에서 direction 쪽 pin의 차례다. component가 없는 성분이면 못 찾은 것이다.
Optional<int64> PlaceOf(Span<const GraphInnerPinRow> rows, const GraphInnerPinRef& pin) noexcept {
    int64 index = 0;
    for (const GraphInnerPinRow& row : rows) {
        if (row.direction != pin.direction) {
            continue;
        }

        if (row.pin == pin.pin) {
            return pin.component < row.count ? Optional<int64>(index) : Optional<int64>();
        }

        ++index;
    }

    return {};
}

const GraphInnerPinRow* RowAt(Span<const GraphInnerPinRow> rows, PinDirection direction,
                              int64 place) noexcept {
    int64 index = 0;
    for (const GraphInnerPinRow& row : rows) {
        if (row.direction == direction && index++ == place) {
            return &row;
        }
    }

    return nullptr;
}

// 고칠 Convert 노드 하나다.
struct ConvertNode {
    explicit ConvertNode(Allocator& allocator) noexcept : pins(allocator), mappings(allocator) {
    }

    const nodegraph::GraphNode* node = nullptr;
    const TypeSchema* schema = nullptr;
    GraphInnerPinSet pins;
    Array<Mapping> mappings;
};

Result<void> OpenConvert(const MaterialGraphEditContext& context, Guid id,
                         ConvertNode& out) noexcept {
    const nodegraph::Graph* graph = context.view.FindGraph(context.graph);
    out.node = FindMaterialNode(context, id);
    if (graph == nullptr || out.node == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto read = ReadMaterialConvertPins(context.allocator, context.catalog, context.view,
                                            *graph, *out.node, out.pins);
        !read) {
        return read;
    }

    out.schema = &context.catalog.Find(out.node->type)->propertiesSchema();
    auto reader =
        NodePropertyReader::Open(context.allocator, out.node->properties.bytes.View(), *out.schema);
    return reader ? ReadMappings(reader.Value(), out.mappings)
                  : Result<void>::Failure(reader.Error());
}

// field를 write로 바꾼 속성을 쓰는 명령을 더한다.
template <typename Write>
Result<void> SetConvertField(const MaterialGraphEditContext& context, const ConvertNode& convert,
                             StringView field, nodegraph::GraphCommandList& commands,
                             Write&& write) noexcept {
    auto source = NodePropertyReader::Open(context.allocator, convert.node->properties.bytes.View(),
                                           *convert.schema);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    NodePropertyWriter writer(context.allocator, *convert.schema);
    Result<void> written = write(source.Value(), writer);
    if (written) {
        const StringView replaced[] = {field};
        written = writer.CopyFieldsExcept(source.Value(), replaced);
    }

    if (!written) {
        return written;
    }

    auto properties = writer.Finish();
    return properties ? commands.SetNodeProperties(context.graph, convert.node->id,
                                                   properties.Value().View())
                      : Result<void>::Failure(properties.Error());
}

Result<void> SetMappings(const MaterialGraphEditContext& context, const ConvertNode& convert,
                         Span<const Mapping> mappings,
                         nodegraph::GraphCommandList& commands) noexcept {
    return SetConvertField(context, convert, MappingsField, commands,
                           [&](NodePropertyReader&, NodePropertyWriter& writer) noexcept {
                               return WriteMappings(context.allocator, mappings, writer);
                           });
}

} // namespace

Result<void>
ReadMaterialConvertPins(Allocator& allocator, const material::MaterialNodeCatalog& catalog,
                        const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                        const nodegraph::GraphNode& node, GraphInnerPinSet& out) noexcept {
    const material::MaterialNodeDefinition* definition = catalog.Find(node.type);
    if (definition == nullptr || !(definition->type == MaterialConvertNodeType)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    nodegraph::PinList pins(allocator);
    if (auto collected = view.CollectPins(graph, node, pins); !collected) {
        return collected;
    }

    auto reader = NodePropertyReader::Open(allocator, node.properties.bytes.View(),
                                           definition->propertiesSchema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    for (const PinDirection direction : {PinDirection::Input, PinDirection::Output}) {
        if (auto read = ReadRows(reader.Value(), pins.View(), direction, out.rows); !read) {
            return read;
        }
    }

    Array<Mapping> mappings(allocator);
    if (auto read = ReadMappings(reader.Value(), mappings); !read) {
        return read;
    }

    for (const Mapping& mapping : mappings) {
        const GraphInnerPinRow* input = RowAt(out.rows.View(), PinDirection::Input, mapping.input);
        const GraphInnerPinRow* output =
            RowAt(out.rows.View(), PinDirection::Output, mapping.output);
        if (input == nullptr || output == nullptr || mapping.inputComponent < 0 ||
            mapping.outputComponent < 0 || mapping.inputComponent >= input->count ||
            mapping.outputComponent >= output->count) {
            continue;
        }

        if (auto added =
                out.links.TryPushBack({input->pin, static_cast<uint8>(mapping.inputComponent),
                                       output->pin, static_cast<uint8>(mapping.outputComponent)});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> BuildConnectMaterialConvert(const MaterialGraphEditContext& context, Guid node,
                                         const GraphInnerLink& link,
                                         nodegraph::GraphCommandList& commands) noexcept {
    ConvertNode convert(context.allocator);
    if (auto opened = OpenConvert(context, node, convert); !opened) {
        return opened;
    }

    const Optional<int64> input =
        PlaceOf(convert.pins.rows.View(), {link.input, PinDirection::Input, link.inputComponent});
    const Optional<int64> output = PlaceOf(
        convert.pins.rows.View(), {link.output, PinDirection::Output, link.outputComponent});
    if (!input || !output) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const Mapping added{*input, link.inputComponent, *output, link.outputComponent};
    Array<Mapping> next(context.allocator);
    for (const Mapping& mapping : convert.mappings) {
        if (mapping == added) {
            return Result<void>::Success();
        }

        if (mapping.HasOutput(added)) {
            continue;
        }

        if (auto kept = next.TryPushBack(mapping); !kept) {
            return kept;
        }
    }

    if (auto pushed = next.TryPushBack(added); !pushed) {
        return pushed;
    }

    return SetMappings(context, convert, next.View(), commands);
}

Result<void> BuildBreakMaterialConvert(const MaterialGraphEditContext& context, Guid node,
                                       const GraphInnerPinRef& pin,
                                       nodegraph::GraphCommandList& commands) noexcept {
    ConvertNode convert(context.allocator);
    if (auto opened = OpenConvert(context, node, convert); !opened) {
        return opened;
    }

    const Optional<int64> place = PlaceOf(convert.pins.rows.View(), pin);
    if (!place) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const bool isInput = pin.direction == PinDirection::Input;
    Array<Mapping> next(context.allocator);
    for (const Mapping& mapping : convert.mappings) {
        const bool isTouched =
            isInput ? mapping.input == *place && mapping.inputComponent == pin.component
                    : mapping.output == *place && mapping.outputComponent == pin.component;
        if (isTouched) {
            continue;
        }

        if (auto kept = next.TryPushBack(mapping); !kept) {
            return kept;
        }
    }

    return next.Size() == convert.mappings.Size()
               ? Result<void>::Success()
               : SetMappings(context, convert, next.View(), commands);
}

Result<void> BuildMaterialConvertValue(const MaterialGraphEditContext& context, Guid node,
                                       const GraphInnerPinRef& pin, float value,
                                       nodegraph::GraphCommandList& commands) noexcept {
    Allocator& allocator = context.allocator;
    ConvertNode convert(allocator);
    if (auto opened = OpenConvert(context, node, convert); !opened) {
        return opened;
    }

    const Optional<int64> place = PlaceOf(convert.pins.rows.View(), pin);
    if (!place) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const GraphInnerPinRow& row = *RowAt(convert.pins.rows.View(), pin.direction, *place);
    if (row.values[pin.component] == value) {
        return Result<void>::Success();
    }

    const auto makePin = [&](NodePropertyReader& source) noexcept {
        NodePropertyWriter color(allocator, GeneratedType<LinearColor>::Schema());
        Result<void> written = Result<void>::Success();
        for (usize index = 0; written && index < MaxGraphInnerPins; ++index) {
            written = color.WriteFloat(ColorChannels[index],
                                       index == pin.component ? value : row.values[index]);
        }

        auto record = written ? color.Finish() : Result<Array<uint8>>::Failure(written.Error());
        if (!record) {
            return record;
        }

        NodePropertyWriter item(allocator, PinArrayOf(pin.direction).element);
        written = item.WriteRecord(PinValueField, GeneratedType<LinearColor>::Schema(),
                                   record.Value().View());
        if (written) {
            const StringView replaced[] = {PinValueField};
            written = item.CopyFieldsExcept(source, replaced);
        }

        return written ? item.Finish() : Result<Array<uint8>>::Failure(written.Error());
    };

    const ConvertPinArray array = PinArrayOf(pin.direction);
    return SetConvertField(
        context, convert, array.field, commands,
        [&](NodePropertyReader& source, NodePropertyWriter& writer) noexcept {
            Array<Array<uint8>> items(allocator);
            Result<void> written = CopyRecordItems(allocator, source, array.field, array.element,
                                                   nodegraph::MaxPinsPerNode, items);
            if (!written) {
                return written;
            }

            const usize index = static_cast<usize>(*place);
            auto item = NodePropertyReader::Open(allocator, items[index].View(), array.element);
            auto edited =
                item ? makePin(item.Value()) : Result<Array<uint8>>::Failure(item.Error());
            if (!edited) {
                return Result<void>::Failure(edited.Error());
            }

            items[index] = Move(edited.Value());
            return writer.WriteRecordArray(array.field, array.element, items.View());
        });
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
