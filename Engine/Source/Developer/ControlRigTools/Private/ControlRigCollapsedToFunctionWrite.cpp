#include "ControlRigCollapsedToFunction.h"
#include "ControlRigFunctionNames.h"
#include "ControlRigNodeBuilder.h"

#include <ControlRigTools/ControlRigFunctionPinRecord.h>
#include <Base/InitializerList.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigFunctionInputProperties.generated.h>
#include <ControlRigTools/ControlRigFunctionNodes.h>
#include <ControlRigTools/ControlRigFunctionOutputProperties.generated.h>
#include <ControlRigTools/ControlRigFunctionPin.generated.h>
#include <ControlRigTools/ControlRigFunctionPinKey.h>
#include <ControlRigTools/ControlRigNodeFactory.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 정한 핀으로 함수와 부르는 노드를 만드는 명령이다.
namespace rocks {

namespace {

// 노드를 접을 때 저절로 붙은 이름인지다(prefix와 번호). 사용자가 지은 이름이 아니다.
bool IsNumbered(StringView text, StringView prefix) noexcept {
    const usize size = text.ByteCount();
    if (size <= prefix.ByteCount() || StringView(text.Data(), prefix.ByteCount()) != prefix) {
        return false;
    }

    for (usize index = prefix.ByteCount(); index < size; ++index) {
        if (text.Data()[index] < '0' || text.Data()[index] > '9') {
            return false;
        }
    }

    return true;
}

} // namespace

Result<void> ControlRigCollapsedToFunction::NamePins(Array<Pin>& pins, StringView prefix) noexcept {
    NamePool& names = catalog_.Names();
    ControlRigUniqueNames used(allocator_);
    for (Pin& pin : pins) {
        if (!pin.isKept) {
            continue;
        }

        auto id = ids_.Next();
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        pin.id = id.Value();
        auto key = names.TryIntern(ControlRigFunctionPinKey(pin.id).View());
        auto boundary = names.Acquire(pin.boundary);
        if (!key || !boundary) {
            return Result<void>::Failure(!key ? key.Error() : boundary.Error());
        }

        pin.key = key.Value();
        StringView base = boundary.Value().View();
        nodegraph::PinList inner(allocator_);
        if (IsNumbered(base, prefix) && !pin.inner.IsNone()) {
            if (auto collected = view_.CollectPins(*pin.inner.graph, *pin.inner.node, inner);
                !collected) {
                return collected;
            }

            const nodegraph::PinDescriptor* const found = inner.Find(pin.inner.pin);
            if (found != nullptr && !found->displayName.IsEmpty()) {
                base = found->displayName;
            }
        }

        StringBuilder<> chosen(allocator_);
        if (auto made = used.Choose(base, "Value", chosen); !made) {
            return made;
        }

        auto name = names.TryIntern(chosen.View());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        pin.name = name.Value();
    }

    return Result<void>::Success();
}

Result<void> ControlRigCollapsedToFunction::ChooseName(StringView name,
                                                       StringBuilder<>& out) noexcept {
    ControlRigUniqueNames names(allocator_);
    if (auto added = names.AddFunctions(view_.Document(), catalog_, Guid{}); !added) {
        return added;
    }

    // 접을 때 붙는 제목이다.
    constexpr StringView Untitled = "Collapsed";
    const nodegraph::GraphLayout* const placed =
        FindControlRigGraphLayout(layout_, source_.child.id);
    if (name.IsEmpty() && placed != nullptr && placed->title.View() != Untitled) {
        name = placed->title.View();
    }

    return names.Choose(name, ControlRigDefaultFunctionName, out);
}

Result<Array<Array<uint8>>>
ControlRigCollapsedToFunction::PinRecords(const Array<Pin>& pins) noexcept {
    using Written = Result<Array<Array<uint8>>>;
    Array<Array<uint8>> records(allocator_);
    for (const Pin& pin : pins) {
        if (!pin.isKept) {
            continue;
        }

        auto name = catalog_.Names().Acquire(pin.name);
        if (!name) {
            return Written::Failure(name.Error());
        }

        auto record = WriteControlRigFunctionPin(catalog_.PinTypes(), pin.id, name.Value().View(),
                                                 pin.type, pin.preset.View(), allocator_);
        if (!record) {
            return Written::Failure(record.Error());
        }

        if (auto added = records.TryPushBack(Move(record.Value())); !added) {
            return Written::Failure(added.Error());
        }
    }

    return Written::Success(Move(records));
}

Result<nodegraph::GraphNode> ControlRigCollapsedToFunction::MakeInput(StringView name) noexcept {
    using Made = Result<nodegraph::GraphNode>;
    auto records = PinRecords(inputs_);
    if (!records) {
        return Made::Failure(records.Error());
    }

    nodegraph::NodePropertyWriter writer(
        allocator_, GeneratedType<ControlRigFunctionInputProperties>::Schema());
    if (auto written = writer.WriteText("name", name); !written) {
        return Made::Failure(written.Error());
    }

    if (auto written = writer.WriteBool("isPure", executeBoundary_.IsNone()); !written) {
        return Made::Failure(written.Error());
    }

    if (auto written = writer.WriteRecordArray(
            "inputs", GeneratedType<ControlRigFunctionPin>::Schema(), records.Value().View());
        !written) {
        return Made::Failure(written.Error());
    }

    auto properties = writer.Finish();
    return properties ? MakeControlRigNode(catalog_, ControlRigFunctionInputNodeKey, input_,
                                           properties.Value().View(), allocator_)
                      : Made::Failure(properties.Error());
}

Result<nodegraph::GraphNode> ControlRigCollapsedToFunction::MakeOutput() noexcept {
    using Made = Result<nodegraph::GraphNode>;
    auto records = PinRecords(outputs_);
    if (!records) {
        return Made::Failure(records.Error());
    }

    nodegraph::NodePropertyWriter writer(
        allocator_, GeneratedType<ControlRigFunctionOutputProperties>::Schema());
    if (auto written = writer.WriteBool("isPure", executeBoundary_.IsNone()); !written) {
        return Made::Failure(written.Error());
    }

    if (auto written = writer.WriteRecordArray(
            "outputs", GeneratedType<ControlRigFunctionPin>::Schema(), records.Value().View());
        !written) {
        return Made::Failure(written.Error());
    }

    auto properties = writer.Finish();
    if (!properties) {
        return Made::Failure(properties.Error());
    }

    auto node = MakeControlRigNode(catalog_, ControlRigFunctionOutputNodeKey, output_,
                                   properties.Value().View(), allocator_);
    for (const Pin& pin : outputs_) {
        if (!node || !pin.isKept || pin.written.IsEmpty()) {
            continue;
        }

        if (auto added = AddControlRigPinValue(node.Value(), pin.key, pin.written.View()); !added) {
            return Made::Failure(added.Error());
        }
    }

    return node;
}

Result<nodegraph::GraphNode>
ControlRigCollapsedToFunction::MakeCall(const nodegraph::GraphNode& input,
                                        const nodegraph::GraphNode& output) noexcept {
    using Made = Result<nodegraph::GraphNode>;
    auto id = ids_.Next();
    if (!id) {
        return Made::Failure(id.Error());
    }

    // 문서에 아직 없는 함수다. 속성을 쓰는 데에는 이만큼이면 된다.
    nodegraph::Graph function(allocator_);
    function.id = result_.graph;
    auto properties =
        WriteControlRigFunctionCall(Guid{}, {&function, &input, &output, true}, allocator_);
    if (!properties) {
        return Made::Failure(properties.Error());
    }

    result_.node = id.Value();
    auto node = MakeControlRigNode(catalog_, ControlRigCallFunctionNodeKey, id.Value(),
                                   properties.Value().View(), allocator_);
    for (const Pin& pin : inputs_) {
        if (!node || !pin.isKept || pin.written.IsEmpty()) {
            continue;
        }

        if (auto added = AddControlRigPinValue(node.Value(), pin.key, pin.written.View()); !added) {
            return Made::Failure(added.Error());
        }
    }

    return node;
}

Result<void> ControlRigCollapsedToFunction::MoveContents(StringView title) noexcept {
    const nodegraph::Graph& child = source_.child;
    for (const nodegraph::GraphEdge& edge : child.edges) {
        if (edge.fromNode != source_.input.id && edge.toNode != source_.output.id) {
            continue;
        }

        if (auto cut = out_.Disconnect(child.id, edge); !cut) {
            return cut;
        }
    }

    if (auto added = out_.AddGraph(result_.graph, nodegraph::GraphRole::DomainDefined,
                                   ControlRigFunctionGraphRole, title);
        !added) {
        return added;
    }

    if (const nodegraph::GraphLayout* const placed = FindControlRigGraphLayout(layout_, child.id)) {
        for (const nodegraph::CommentBox& comment : placed->comments) {
            if (auto removed = out_.RemoveComment(child.id, comment.id); !removed) {
                return removed;
            }

            if (auto added = out_.AddComment(result_.graph, comment); !added) {
                return added;
            }
        }
    }

    Array<Guid> moved(allocator_);
    for (const nodegraph::GraphNode& node : child.nodes) {
        if (view_.Registry().IsBoundary(node.type)) {
            continue;
        }

        if (auto added = moved.TryPushBack(node.id); !added) {
            return added;
        }
    }

    if (!moved.IsEmpty()) {
        if (auto added = out_.MoveNodesToGraph(child.id, moved.View(), result_.graph); !added) {
            return added;
        }
    }

    // 접힌 그래프와 경계 노드도 함께 지워진다.
    return out_.RemoveNodes(source_.graph.id, Span<const Guid>(&source_.collapsed.id, 1));
}

Name ControlRigCollapsedToFunction::InputPin(Name boundary) const noexcept {
    const Pin* const pin = FindPin(inputs_, boundary);
    return pin != nullptr && pin->isKept ? pin->key : Name();
}

Name ControlRigCollapsedToFunction::OutputPin(Name boundary) const noexcept {
    const Pin* const pin = FindPin(outputs_, boundary);
    return pin != nullptr && pin->isKept ? pin->key : Name();
}

Result<void> ControlRigCollapsedToFunction::Connect(Guid graph, Guid from, Name fromPin, Guid to,
                                                    Name toPin) noexcept {
    if (fromPin.IsNone() || toPin.IsNone()) {
        return Result<void>::Success();
    }

    nodegraph::GraphEdge edge;
    edge.fromNode = from;
    edge.fromPin = fromPin;
    edge.toNode = to;
    edge.toPin = toPin;
    return out_.InsertEdge(graph, edge);
}

Result<void> ControlRigCollapsedToFunction::ConnectInside() noexcept {
    const bool runs = !executeBoundary_.IsNone();
    for (const nodegraph::GraphEdge& edge : source_.child.edges) {
        const bool isIn = edge.fromNode == source_.input.id;
        const bool isOut = edge.toNode == source_.output.id;
        if (!isIn && !isOut) {
            continue;
        }

        const bool isExecuteIn = runs && isIn && edge.fromPin == executeBoundary_;
        const bool isExecuteOut = runs && isOut && edge.toPin == thenBoundary_;
        const Name from = !isIn ? edge.fromPin : isExecuteIn ? then_ : InputPin(edge.fromPin);
        const Name to = !isOut ? edge.toPin : isExecuteOut ? execute_ : OutputPin(edge.toPin);
        if (auto connected = Connect(result_.graph, isIn ? input_ : edge.fromNode, from,
                                     isOut ? output_ : edge.toNode, to);
            !connected) {
            return connected;
        }
    }

    // 나가는 실행이 없던 그래프다. 줄의 끝에서 출력을 정한다.
    if (!runs || !thenBoundary_.IsNone() || end_.graph != &source_.child || end_.pin.IsNone()) {
        return Result<void>::Success();
    }

    const bool isStart = end_.node == &source_.input;
    return Connect(result_.graph, isStart ? input_ : end_.node->id, isStart ? then_ : end_.pin,
                   output_, execute_);
}

Result<void> ControlRigCollapsedToFunction::ConnectOutside() noexcept {
    const bool runs = !executeBoundary_.IsNone();
    const Guid old = source_.collapsed.id;
    for (const nodegraph::GraphEdge& edge : source_.graph.edges) {
        const bool isIn = edge.toNode == old;
        const bool isOut = edge.fromNode == old;
        if (!isIn && !isOut) {
            continue;
        }

        const bool isExecuteIn = runs && isIn && edge.toPin == executeBoundary_;
        const bool isExecuteOut = runs && isOut && edge.fromPin == thenBoundary_;
        const Name from = !isOut ? edge.fromPin : isExecuteOut ? then_ : OutputPin(edge.fromPin);
        const Name to = !isIn ? edge.toPin : isExecuteIn ? execute_ : InputPin(edge.toPin);
        if (auto connected = Connect(source_.graph.id, isOut ? result_.node : edge.fromNode, from,
                                     isIn ? result_.node : edge.toNode, to);
            !connected) {
            return connected;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCollapsedToFunction::Write(StringView name) noexcept {
    StringBuilder<> chosen(allocator_);
    if (auto made = ChooseName(name, chosen); !made) {
        return made;
    }

    for (Guid* const id : {&result_.graph, &input_, &output_}) {
        auto next = ids_.Next();
        if (!next) {
            return Result<void>::Failure(next.Error());
        }

        *id = next.Value();
    }

    if (auto named = NamePins(inputs_, "In"); !named) {
        return named;
    }

    if (auto named = NamePins(outputs_, "Out"); !named) {
        return named;
    }

    auto input = MakeInput(chosen.View());
    if (!input) {
        return Result<void>::Failure(input.Error());
    }

    auto output = MakeOutput();
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    auto call = MakeCall(input.Value(), output.Value());
    if (!call) {
        return Result<void>::Failure(call.Error());
    }

    if (auto moved = MoveContents(chosen.View()); !moved) {
        return moved;
    }

    const nodegraph::GraphLayout* const inner =
        FindControlRigGraphLayout(layout_, source_.child.id);
    const nodegraph::GraphLayout* const outer =
        FindControlRigGraphLayout(layout_, source_.graph.id);
    if (auto added = InsertControlRigNode(result_.graph, input.Value(),
                                          FindControlRigNodeLayout(inner, source_.input.id), out_);
        !added) {
        return added;
    }

    if (auto added = InsertControlRigNode(result_.graph, output.Value(),
                                          FindControlRigNodeLayout(inner, source_.output.id), out_);
        !added) {
        return added;
    }

    if (auto added =
            InsertControlRigNode(source_.graph.id, call.Value(),
                                 FindControlRigNodeLayout(outer, source_.collapsed.id), out_);
        !added) {
        return added;
    }

    auto connected = ConnectInside();
    return connected ? ConnectOutside() : Move(connected);
}

} // namespace rocks
