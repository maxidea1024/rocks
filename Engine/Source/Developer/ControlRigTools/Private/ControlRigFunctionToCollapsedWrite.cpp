#include "ControlRigConversion.h"
#include "ControlRigFunctionToCollapsed.h"
#include "ControlRigNodeBuilder.h"
#include <ControlRigTools/ControlRigTypeRecord.h>

#include <Base/InitializerList.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigNodeFactory.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 정한 경계로 접은 그래프를 만드는 명령이다.
namespace rocks {

namespace {

// 경계 노드와 접은 노드의 판이다.
constexpr uint32 BoundaryVersion = 1;
// Constant 노드를 놓는 간격이다(캔버스 단위).
constexpr float ConstantOffset = 200.0f;
constexpr float ConstantSpacing = 80.0f;

} // namespace

Result<nodegraph::GraphBoundaryPin>
ControlRigFunctionToCollapsed::BoundaryPin(Name key, nodegraph::PinTypeId type) noexcept {
    using Made = Result<nodegraph::GraphBoundaryPin>;
    String stored(allocator_);
    if (auto named = catalog_.Schema().PinTypeStoredName(type, stored); !named) {
        return Made::Failure(named.Error());
    }

    auto name = catalog_.Names().TryIntern(stored.View());
    if (!name) {
        return Made::Failure(name.Error());
    }

    nodegraph::GraphBoundaryPin pin;
    pin.key = key;
    pin.kind = type == RigExecutionPinType ? nodegraph::PinKind::Flow : nodegraph::PinKind::Data;
    pin.type = name.Value();
    return Made::Success(pin);
}

Result<Array<nodegraph::GraphBoundaryPin>>
ControlRigFunctionToCollapsed::Boundary(const Array<Pin>& pins, bool isInput) noexcept {
    using Made = Result<Array<nodegraph::GraphBoundaryPin>>;
    Array<nodegraph::GraphBoundaryPin> boundary(allocator_);
    if (!isPure_) {
        auto execution =
            BoundaryPin(isInput ? executeBoundary_ : thenBoundary_, RigExecutionPinType);
        if (!execution) {
            return Made::Failure(execution.Error());
        }

        if (auto added = boundary.TryPushBack(execution.Value()); !added) {
            return Made::Failure(added.Error());
        }
    }

    for (const Pin& pin : pins) {
        auto made = BoundaryPin(pin.boundary, pin.type);
        if (!made) {
            return Made::Failure(made.Error());
        }

        if (auto added = boundary.TryPushBack(made.Value()); !added) {
            return Made::Failure(added.Error());
        }
    }

    return Made::Success(Move(boundary));
}

Result<nodegraph::GraphNode>
ControlRigFunctionToCollapsed::MakeBoundaryNode(Name type, Guid id, const Array<Pin>& pins,
                                                bool isInside) noexcept {
    using Made = Result<nodegraph::GraphNode>;
    nodegraph::GraphNode node(allocator_);
    node.id = id;
    node.type = type;
    node.typeSchemaVersion = BoundaryVersion;
    for (const Pin& pin : pins) {
        if (isInside ? pin.isInsideConnected : pin.isOutsideConnected) {
            continue;
        }

        if (auto added = AddControlRigPinValue(node, pin.boundary, pin.value.View()); !added) {
            return Made::Failure(added.Error());
        }
    }

    return Made::Success(Move(node));
}

Result<void> ControlRigFunctionToCollapsed::AddConstants(const Array<Pin>& pins, bool isInside,
                                                         bool holdsValue, Vec2 position) noexcept {
    for (const Pin& pin : pins) {
        const Guid id = isInside ? pin.inside : pin.outside;
        if (id == Guid{}) {
            continue;
        }

        auto properties = WriteControlRigConstant(catalog_.PinTypes(), pin.type, allocator_);
        if (!properties) {
            return Result<void>::Failure(properties.Error());
        }

        auto node = MakeControlRigNode(catalog_, ControlRigConstantNodeKey, id,
                                       properties.Value().View(), allocator_);
        if (!node) {
            return Result<void>::Failure(node.Error());
        }

        if (holdsValue) {
            if (auto added = AddControlRigPinValue(node.Value(), value_, pin.value.View());
                !added) {
                return added;
            }
        }

        nodegraph::NodeLayout layout(allocator_);
        layout.position = position;
        if (auto added =
                out_.InsertNode(isInside ? result_.graph : source_.graph.id, node.Value(), layout);
            !added) {
            return added;
        }

        position.y += ConstantSpacing;
    }

    return Result<void>::Success();
}

Result<void> ControlRigFunctionToCollapsed::Connect(Guid graph, Guid from, Name fromPin, Guid to,
                                                    Name toPin) noexcept {
    nodegraph::GraphEdge edge;
    edge.fromNode = from;
    edge.fromPin = fromPin;
    edge.toNode = to;
    edge.toPin = toPin;
    return out_.InsertEdge(graph, edge);
}

Result<void> ControlRigFunctionToCollapsed::ConnectInside() noexcept {
    const ControlRigFunctionNodes& function = source_.function;
    for (const nodegraph::GraphEdge& edge : function.graph->edges) {
        const bool isIn = edge.fromNode == function.input->id;
        const bool isOut = function.output != nullptr && edge.toNode == function.output->id;
        if (!isIn && !isOut) {
            continue;
        }

        nodegraph::GraphEdge moved = edge;
        moved.fromNode = copy_.NodeOf(edge.fromNode);
        moved.toNode = copy_.NodeOf(edge.toNode);
        if (isIn && !isPure_ && edge.fromPin == then_) {
            moved.fromNode = input_;
            moved.fromPin = executeBoundary_;
        } else if (isIn) {
            auto use = Find(inputs_, edge.fromPin, "Result");
            if (!use) {
                return Result<void>::Failure(use.Error());
            }

            const Pin* const pin = use.Value().pin;
            if (pin == nullptr) {
                continue;
            }

            const bool isPart = !use.Value().part.IsNone();
            moved.fromNode = isPart ? pin->inside : input_;
            moved.fromPin = isPart ? use.Value().part : pin->boundary;
        }

        if (isOut && !isPure_ && edge.toPin == execute_) {
            // 줄의 끝이 아니면 출력을 읽는 곳이 없다.
            if (!endsAtOutput_) {
                continue;
            }

            moved.toNode = output_;
            moved.toPin = thenBoundary_;
        } else if (isOut) {
            // 값을 주는 것이 없는 연결이다. 경계에 적은 값을 쓴다.
            if (!HasInnerSource(edge)) {
                continue;
            }

            auto use = Find(outputs_, edge.toPin, "Value");
            if (!use) {
                return Result<void>::Failure(use.Error());
            }

            const Pin* const pin = use.Value().pin;
            if (pin == nullptr) {
                continue;
            }

            const bool isPart = !use.Value().part.IsNone();
            const bool hasConstant = pin->inside != Guid{};
            moved.toNode = hasConstant ? pin->inside : output_;
            moved.toPin = isPart ? use.Value().part : hasConstant ? value_ : pin->boundary;
        }

        if (auto connected = out_.InsertEdge(result_.graph, moved); !connected) {
            return connected;
        }
    }

    if (isPure_ || endsAtOutput_ || end_.graph != function.graph || end_.pin.IsNone()) {
        return Result<void>::Success();
    }

    // Function Output에 닿지 않고 끝나는 줄이다.
    const bool isStart = end_.node == function.input;
    return Connect(result_.graph, isStart ? input_ : copy_.NodeOf(end_.node->id),
                   isStart ? executeBoundary_ : end_.pin, output_, thenBoundary_);
}

Result<void> ControlRigFunctionToCollapsed::ConnectOutside() noexcept {
    const Guid call = source_.call.id;
    for (const nodegraph::GraphEdge& edge : source_.graph.edges) {
        const bool isIn = edge.toNode == call;
        if (!isIn && edge.fromNode != call) {
            continue;
        }

        nodegraph::GraphEdge moved = edge;
        Guid& node = isIn ? moved.toNode : moved.fromNode;
        Name& pin = isIn ? moved.toPin : moved.fromPin;
        if (!isPure_ && pin == (isIn ? execute_ : then_)) {
            node = result_.node;
            pin = isIn ? executeBoundary_ : thenBoundary_;
        } else if (isIn && !HasOuterSource(edge)) {
            continue;
        } else {
            auto use = Find(isIn ? inputs_ : outputs_, pin, isIn ? "Value" : "Result");
            if (!use) {
                return Result<void>::Failure(use.Error());
            }

            const Pin& found = *use.Value().pin;
            const bool isPart = !use.Value().part.IsNone();
            // 값이 들어오는 Constant는 핀 전체의 연결도 받는다. 나가는 것은 성분에만 쓴다.
            const bool hasConstant = isPart || (isIn && found.outside != Guid{});
            node = hasConstant ? found.outside : result_.node;
            pin = isPart ? use.Value().part : hasConstant ? value_ : found.boundary;
        }

        if (auto connected = out_.InsertEdge(source_.graph.id, moved); !connected) {
            return connected;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigFunctionToCollapsed::ConnectConstants() noexcept {
    const Guid graph = source_.graph.id;
    for (const Pin& pin : inputs_) {
        if (pin.inside != Guid{}) {
            if (auto connected = Connect(result_.graph, input_, pin.boundary, pin.inside, value_);
                !connected) {
                return connected;
            }
        }

        if (pin.outside != Guid{}) {
            if (auto connected =
                    Connect(graph, pin.outside, constantResult_, result_.node, pin.boundary);
                !connected) {
                return connected;
            }
        }
    }

    for (const Pin& pin : outputs_) {
        if (pin.inside != Guid{}) {
            if (auto connected =
                    Connect(result_.graph, pin.inside, constantResult_, output_, pin.boundary);
                !connected) {
                return connected;
            }
        }

        if (pin.outside != Guid{}) {
            if (auto connected = Connect(graph, result_.node, pin.boundary, pin.outside, value_);
                !connected) {
                return connected;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigFunctionToCollapsed::Write() noexcept {
    for (Guid* const id : {&result_.node, &input_, &output_}) {
        auto next = ids_.Next();
        if (!next) {
            return Result<void>::Failure(next.Error());
        }

        *id = next.Value();
    }

    const ControlRigFunctionNodes& function = source_.function;
    auto properties = OpenRigNodeProperties(catalog_.Find(function.input->type)->Properties()(),
                                            function.input->properties.bytes.View(), allocator_);
    auto title = properties ? properties.Value().ReadText("name")
                            : Result<StringView>::Failure(properties.Error());
    auto inputs = Boundary(inputs_, true);
    auto outputs = Boundary(outputs_, false);
    if (!title || !inputs || !outputs) {
        return Result<void>::Failure(!title    ? title.Error()
                                     : !inputs ? inputs.Error()
                                               : outputs.Error());
    }

    if (auto added = out_.AddGraph(result_.graph, nodegraph::GraphRole::Collapsed, 0, title.Value(),
                                   result_.node);
        !added) {
        return added;
    }

    if (auto set =
            out_.SetGraphBoundary(result_.graph, inputs.Value().View(), outputs.Value().View());
        !set) {
        return set;
    }

    const nodegraph::NodeTypeRegistry& registry = source_.view.Registry();
    const Array<Pin> none(allocator_);
    auto entry = MakeBoundaryNode(registry.GraphInputType(), input_, none, true);
    auto exit = MakeBoundaryNode(registry.GraphOutputType(), output_, outputs_, true);
    auto owner = MakeBoundaryNode(registry.CollapsedType(), result_.node, inputs_, false);
    if (!entry || !exit || !owner) {
        return Result<void>::Failure(!entry ? entry.Error() : !exit ? exit.Error() : owner.Error());
    }

    const nodegraph::GraphLayout* const inner =
        FindControlRigGraphLayout(source_.functionLayout, function.graph->id);
    const nodegraph::GraphLayout* const outer =
        FindControlRigGraphLayout(source_.layout, source_.graph.id);
    const nodegraph::NodeLayout* const start = FindControlRigNodeLayout(inner, function.input->id);
    const nodegraph::NodeLayout* const last =
        function.output != nullptr ? FindControlRigNodeLayout(inner, function.output->id) : nullptr;
    const nodegraph::NodeLayout* const call = FindControlRigNodeLayout(outer, source_.call.id);
    const auto at = [](const nodegraph::NodeLayout* placed, float offset) noexcept {
        const Vec2 position = placed != nullptr ? placed->position : Vec2(0.0f, 0.0f);
        return Vec2(position.x + offset, position.y);
    };
    if (auto added = InsertControlRigNode(result_.graph, entry.Value(), start, out_); !added) {
        return added;
    }

    if (auto added = InsertControlRigNode(result_.graph, exit.Value(), last, out_); !added) {
        return added;
    }

    if (auto copied = copy_.Write(out_); !copied) {
        return copied;
    }

    const Guid graph = source_.graph.id;
    if (auto removed = out_.RemoveNodes(graph, Span<const Guid>(&source_.call.id, 1)); !removed) {
        return removed;
    }

    if (auto added = InsertControlRigNode(graph, owner.Value(), call, out_); !added) {
        return added;
    }

    // Constant는 값이 가는 노드의 앞이나 오는 노드의 뒤에 놓는다.
    struct Constants {
        const Array<Pin>& pins;
        bool isInside;
        bool holdsValue;
        Vec2 position;
    };

    const Constants constants[] = {{inputs_, true, false, at(start, ConstantOffset)},
                                   {inputs_, false, true, at(call, -ConstantOffset)},
                                   {outputs_, true, true, at(last, -ConstantOffset)},
                                   {outputs_, false, false, at(call, ConstantOffset)}};
    for (const Constants& each : constants) {
        if (auto added = AddConstants(each.pins, each.isInside, each.holdsValue, each.position);
            !added) {
            return added;
        }
    }

    if (auto connected = ConnectConstants(); !connected) {
        return connected;
    }

    auto connected = ConnectInside();
    return connected ? ConnectOutside() : Move(connected);
}

} // namespace rocks
