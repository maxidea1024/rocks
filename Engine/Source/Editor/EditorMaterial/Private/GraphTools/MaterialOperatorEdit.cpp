#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialOperatorEdit.h"

#include "MaterialNodeDraft.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>
#include <MaterialCompiler/MaterialOperatorInputs.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/Nodes/Math/ConvertInput.generated.h>
#include <MaterialSchema/Nodes/Math/ConvertInput.h>
#include <MaterialSchema/Nodes/Math/ConvertOutput.generated.h>
#include <MaterialSchema/Nodes/Math/ConvertOutput.h>
#include <MaterialSchema/Nodes/Math/MathNodeEnums.h>
#include <MaterialSchema/Nodes/Math/OperatorInput.generated.h>
#include <MaterialSchema/Nodes/Math/OperatorInput.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/NodePropertyList.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks::editor {

namespace {

using material::ConvertValueType;
using material::MaterialNodeDefinition;
using material::MaterialOperatorInputs;
using material::MaterialOperatorInputsOf;
using material::OperatorKind;
using nodegraph::NodePropertyReader;
using nodegraph::NodePropertyWriter;
using nodegraph::PinDirection;

constexpr StringView OperatorKindField = "operatorKind";
constexpr StringView OperatorInputsField = "dynamicInputs";
constexpr StringView ConvertInputsField = "convertInputs";
constexpr StringView ConvertOutputsField = "convertOutputs";
constexpr StringView ConvertTypeField = "type";

const TypeSchema& OperatorInputSchema() noexcept {
    return GeneratedType<material::OperatorInput>::Schema();
}

Result<OperatorKind> ReadKind(NodePropertyReader& reader) noexcept {
    const Result<int64> kind =
        reader.ReadInteger(OperatorKindField, static_cast<int64>(OperatorKind::Add));
    return kind ? Result<OperatorKind>::Success(static_cast<OperatorKind>(kind.Value()))
                : Result<OperatorKind>::Failure(kind.Error());
}

Result<usize> CountItems(NodePropertyReader& reader, StringView field,
                         const TypeSchema& element) noexcept {
    auto items = reader.OpenStructArray(field, element);
    return items ? Result<usize>::Success(items.Value().Count())
                 : Result<usize>::Failure(items.Error());
}

// source의 field 배열에서 앞의 count개를 out에 복사한다(모자라면 있는 만큼).
Result<void> CopyItems(Allocator& allocator, NodePropertyReader& source, StringView field,
                       const TypeSchema& element, usize count, Array<Array<uint8>>& out) noexcept {
    auto items = source.OpenStructArray(field, element);
    if (!items) {
        return Result<void>::Failure(items.Error());
    }

    for (usize index = 0; index < items.Value().Count() && index < count; ++index) {
        auto item = items.Value().Element(index);
        if (!item) {
            return Result<void>::Failure(item.Error());
        }

        NodePropertyWriter copy(allocator, element);
        if (auto copied = copy.CopyFieldsExcept(item.Value(), {}); !copied) {
            return copied;
        }

        auto record = copy.Finish();
        if (!record) {
            return Result<void>::Failure(record.Error());
        }

        if (auto added = out.TryPushBack(Move(record.Value())); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AddItem(NodePropertyWriter& item, Array<Array<uint8>>& out) noexcept {
    auto record = item.Finish();
    return record ? out.TryPushBack(Move(record.Value())) : Result<void>::Failure(record.Error());
}

// 연산을 바꾼 뒤의 입력 수다(UE UMaterialExpressionOperator::PostEditChangeProperty). 모르는 연산은
// 건드리지 않는다.
usize InputCountAfter(OperatorKind before, OperatorKind after, usize count) noexcept {
    const MaterialOperatorInputs old = MaterialOperatorInputsOf(before);
    const MaterialOperatorInputs next = MaterialOperatorInputsOf(after);
    const bool isSame = old.minimum == next.minimum && old.isVariable == next.isVariable;
    return isSame || (old.isVariable && next.isVariable) || next.minimum == 0 ? count
                                                                              : next.minimum;
}

// source에서 연산과 입력 수만 바꾼 Operator 속성이다. 새 입력은 처음 값이다.
Result<Array<uint8>> MakeOperatorProperties(Allocator& allocator, const TypeSchema& schema,
                                            NodePropertyReader& source, OperatorKind kind,
                                            usize count) noexcept {
    using Made = Result<Array<uint8>>;
    Array<Array<uint8>> inputs(allocator);
    if (auto copied =
            CopyItems(allocator, source, OperatorInputsField, OperatorInputSchema(), count, inputs);
        !copied) {
        return Made::Failure(copied.Error());
    }

    while (inputs.Size() < count) {
        NodePropertyWriter fresh(allocator, OperatorInputSchema());
        if (auto added = AddItem(fresh, inputs); !added) {
            return Made::Failure(added.Error());
        }
    }

    NodePropertyWriter writer(allocator, schema);
    const StringView replaced[] = {OperatorKindField, OperatorInputsField};
    Result<void> written = writer.WriteEnum(OperatorKindField, kind);
    if (written) {
        written =
            writer.WriteRecordArray(OperatorInputsField, OperatorInputSchema(), inputs.View());
    }

    if (written) {
        written = writer.CopyFieldsExcept(source, replaced);
    }

    return written ? writer.Finish() : Made::Failure(written.Error());
}

// Convert의 direction 쪽 배열과 원소다.
struct ConvertSide {
    StringView field;
    const TypeSchema& element;
};

ConvertSide SideOf(PinDirection direction) noexcept {
    return direction == PinDirection::Input
               ? ConvertSide{ConvertInputsField, GeneratedType<material::ConvertInput>::Schema()}
               : ConvertSide{ConvertOutputsField, GeneratedType<material::ConvertOutput>::Schema()};
}

// source의 direction 쪽 끝에 type 핀을 더한 Convert 속성이다.
Result<Array<uint8>> MakeConvertProperties(Allocator& allocator, const TypeSchema& schema,
                                           NodePropertyReader& source, PinDirection direction,
                                           ConvertValueType type) noexcept {
    using Made = Result<Array<uint8>>;
    const ConvertSide side = SideOf(direction);
    Array<Array<uint8>> pins(allocator);
    Result<void> written =
        CopyItems(allocator, source, side.field, side.element, nodegraph::MaxPinsPerNode, pins);
    NodePropertyWriter added(allocator, side.element);
    if (written) {
        written = added.WriteEnum(ConvertTypeField, type);
    }

    if (written) {
        written = AddItem(added, pins);
    }

    NodePropertyWriter writer(allocator, schema);
    const StringView replaced[] = {side.field};
    if (written) {
        written = writer.WriteRecordArray(side.field, side.element, pins.View());
    }

    if (written) {
        written = writer.CopyFieldsExcept(source, replaced);
    }

    return written ? writer.Finish() : Made::Failure(written.Error());
}

// 핀 배열이 차지하는 수의 상한이다. Operator는 출력 하나가 더 있다.
Result<bool> HasPinRoom(NodePropertyReader& reader, const MaterialNodeDefinition& definition,
                        PinDirection direction) noexcept {
    if (definition.type == MaterialOperatorNodeType) {
        const Result<OperatorKind> kind = ReadKind(reader);
        const Result<usize> count = CountItems(reader, OperatorInputsField, OperatorInputSchema());
        if (!kind || !count) {
            return Result<bool>::Failure(!kind ? kind.Error() : count.Error());
        }

        return Result<bool>::Success(direction == PinDirection::Input &&
                                     MaterialOperatorInputsOf(kind.Value()).isVariable &&
                                     count.Value() + 1 < nodegraph::MaxPinsPerNode);
    }

    if (!(definition.type == MaterialConvertNodeType)) {
        return Result<bool>::Success(false);
    }

    const ConvertSide inputs = SideOf(PinDirection::Input);
    const ConvertSide outputs = SideOf(PinDirection::Output);
    const Result<usize> inputCount = CountItems(reader, inputs.field, inputs.element);
    const Result<usize> outputCount = CountItems(reader, outputs.field, outputs.element);
    if (!inputCount || !outputCount) {
        return Result<bool>::Failure(!inputCount ? inputCount.Error() : outputCount.Error());
    }

    return Result<bool>::Success(inputCount.Value() + outputCount.Value() <
                                 nodegraph::MaxPinsPerNode);
}

} // namespace

Result<OperatorKind> ReadMaterialOperatorKind(Allocator& allocator,
                                              const material::MaterialNodeCatalog& catalog,
                                              const nodegraph::GraphNode& node) noexcept {
    const MaterialNodeDefinition* definition = catalog.Find(node.type);
    if (definition == nullptr || !(definition->type == MaterialOperatorNodeType)) {
        return Result<OperatorKind>::Failure(ErrorCode::Unsupported);
    }

    auto reader = NodePropertyReader::Open(allocator, node.properties.bytes.View(),
                                           definition->propertiesSchema());
    return reader ? ReadKind(reader.Value()) : Result<OperatorKind>::Failure(reader.Error());
}

bool CanAddMaterialPin(Allocator& allocator, const material::MaterialNodeCatalog& catalog,
                       const nodegraph::GraphNode& node, PinDirection direction) noexcept {
    const MaterialNodeDefinition* definition = catalog.Find(node.type);
    if (definition == nullptr || (!(definition->type == MaterialOperatorNodeType) &&
                                  !(definition->type == MaterialConvertNodeType))) {
        return false;
    }

    auto reader = NodePropertyReader::Open(allocator, node.properties.bytes.View(),
                                           definition->propertiesSchema());
    if (!reader) {
        return false;
    }

    const Result<bool> hasRoom = HasPinRoom(reader.Value(), *definition, direction);
    return hasRoom && hasRoom.Value();
}

Result<void> BuildAddMaterialPin(const MaterialGraphEditContext& context, Guid node,
                                 PinDirection direction, ConvertValueType type,
                                 nodegraph::GraphCommandList& commands) noexcept {
    Allocator& allocator = context.allocator;
    const nodegraph::GraphNode* found = FindMaterialNode(context, node);
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!CanAddMaterialPin(allocator, context.catalog, *found, direction)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const MaterialNodeDefinition& definition = *context.catalog.Find(found->type);
    const TypeSchema& schema = definition.propertiesSchema();
    auto source = NodePropertyReader::Open(allocator, found->properties.bytes.View(), schema);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    Result<Array<uint8>> properties = Result<Array<uint8>>::Failure(ErrorCode::Unsupported);
    if (definition.type == MaterialOperatorNodeType) {
        const Result<OperatorKind> kind = ReadKind(source.Value());
        const Result<usize> count =
            CountItems(source.Value(), OperatorInputsField, OperatorInputSchema());
        if (!kind || !count) {
            return Result<void>::Failure(!kind ? kind.Error() : count.Error());
        }

        properties = MakeOperatorProperties(allocator, schema, source.Value(), kind.Value(),
                                            count.Value() + 1);
    } else {
        properties = MakeConvertProperties(allocator, schema, source.Value(), direction, type);
    }

    return properties ? commands.SetNodeProperties(context.graph, node, properties.Value().View())
                      : Result<void>::Failure(properties.Error());
}

Result<void> BuildMaterialOperatorKind(const MaterialGraphEditContext& context, Guid node,
                                       OperatorKind kind,
                                       nodegraph::GraphCommandList& commands) noexcept {
    Allocator& allocator = context.allocator;
    const nodegraph::GraphNode* found = FindMaterialNode(context, node);
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const Result<OperatorKind> before =
        ReadMaterialOperatorKind(allocator, context.catalog, *found);
    if (!before || before.Value() == kind) {
        return before ? Result<void>::Success() : Result<void>::Failure(before.Error());
    }

    const TypeSchema& schema = context.catalog.Find(found->type)->propertiesSchema();
    auto source = NodePropertyReader::Open(allocator, found->properties.bytes.View(), schema);
    const Result<usize> count =
        source ? CountItems(source.Value(), OperatorInputsField, OperatorInputSchema())
               : Result<usize>::Failure(source.Error());
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    auto properties = MakeOperatorProperties(allocator, schema, source.Value(), kind,
                                             InputCountAfter(before.Value(), kind, count.Value()));
    return properties ? commands.SetNodeProperties(context.graph, node, properties.Value().View())
                      : Result<void>::Failure(properties.Error());
}

Result<void> FitMaterialOperatorInputs(Allocator& allocator,
                                       const material::MaterialNodeCatalog& catalog,
                                       GraphNodePropertyChange& change) noexcept {
    for (GraphNodePropertyEdit& edit : change.nodes) {
        const nodegraph::Graph* graph = change.view.FindGraph(edit.place.graph);
        const nodegraph::GraphNode* node =
            graph != nullptr ? change.view.FindNode(*graph, edit.place.node) : nullptr;
        const MaterialNodeDefinition* definition =
            node != nullptr ? catalog.Find(node->type) : nullptr;
        if (definition == nullptr || !(definition->type == MaterialOperatorNodeType)) {
            continue;
        }

        const TypeSchema& schema = definition->propertiesSchema();
        auto edited = NodePropertyReader::Open(allocator, edit.properties.View(), schema);
        if (!edited) {
            return Result<void>::Failure(edited.Error());
        }

        const Result<OperatorKind> after = ReadKind(edited.Value());
        const Result<usize> count =
            CountItems(edited.Value(), OperatorInputsField, OperatorInputSchema());
        if (!after || !count) {
            return Result<void>::Failure(!after ? after.Error() : count.Error());
        }

        // 옛 속성을 읽지 못하면 맞출 기준이 없다.
        const Result<OperatorKind> before = ReadMaterialOperatorKind(allocator, catalog, *node);
        if (!before) {
            continue;
        }

        const usize fitted = InputCountAfter(before.Value(), after.Value(), count.Value());
        if (before.Value() == after.Value() || fitted == count.Value()) {
            continue;
        }

        auto properties =
            MakeOperatorProperties(allocator, schema, edited.Value(), after.Value(), fitted);
        if (!properties) {
            return Result<void>::Failure(properties.Error());
        }

        edit.properties = Move(properties.Value());
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
