#include <Core/Text/NamePool.h>
#include <GraphView/GraphNodeContentBuilder.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {

namespace {

Result<Text> NameText(NamePool& names, Name name) noexcept {
    auto lease = names.Acquire(name);
    if (!lease) {
        return Result<Text>::Failure(lease.Error());
    }

    return Result<Text>::Success(Text::FromValue(lease.Value().View()));
}

bool HasEdgeAt(Span<const nodegraph::GraphEdge> edges, Name pin, bool input) noexcept {
    for (const nodegraph::GraphEdge& edge : edges) {
        if ((input ? edge.toPin : edge.fromPin) == pin) {
            return true;
        }
    }

    return false;
}

// 핀이 보이는지다(고급 핀 규칙 → 흐름 핀은 늘 → 표시 방식).
bool PinShown(const nodegraph::PinDescriptor& pin, bool connected, bool showAdvanced,
              GraphPinVisibility visibility) noexcept {
    if (pin.advanced && !showAdvanced && !connected) {
        return false;
    }

    if (pin.kind == nodegraph::PinKind::Flow || connected) {
        return true;
    }

    switch (visibility) {
    case GraphPinVisibility::All:
        return true;
    case GraphPinVisibility::HideNoConnection:
        return false;
    case GraphPinVisibility::HideNoConnectionNoDefault:
        return pin.direction == nodegraph::PinDirection::Input &&
               pin.kind == nodegraph::PinKind::Data &&
               pin.valuePolicy != nodegraph::PinValuePolicy::Hidden;
    }

    return true;
}

// 서술 밖 핀 키 하나다(방향별로 모은다).
struct LoosePin {
    Name key;
    bool connected = false;
};

Result<void> AddLoose(Array<LoosePin>& pins, Name key, bool connected) noexcept {
    for (LoosePin& pin : pins) {
        if (pin.key == key) {
            pin.connected = pin.connected || connected;
            return Result<void>::Success();
        }
    }

    return pins.TryPushBack(LoosePin{key, connected});
}

// 키 순(Name 원문 정규 순서 — GraphNameOrder)으로 정렬한다(작은 목록 삽입 정렬).
Result<void> SortLoose(NamePool& names, Array<LoosePin>& pins) noexcept {
    for (usize index = 1; index < pins.Size(); ++index) {
        usize at = index;
        while (at > 0) {
            auto order = nodegraph::CompareNames(names, pins[at - 1].key, pins[at].key);
            if (!order) {
                return Result<void>::Failure(order.Error());
            }

            if (order.Value() <= 0) {
                break;
            }

            const LoosePin moved = pins[at];
            pins[at] = pins[at - 1];
            pins[at - 1] = moved;
            --at;
        }
    }

    return Result<void>::Success();
}

// key가 통과 쌍의 inputSide 쪽에 있는지다.
bool InPassThrough(Span<const nodegraph::PassThroughPair> pairs, Name key,
                   bool inputSide) noexcept {
    for (const nodegraph::PassThroughPair& pair : pairs) {
        if ((inputSide ? pair.input : pair.output) == key) {
            return true;
        }
    }

    return false;
}

// current에 key인 direction 방향 핀이 있는지다(같은 키가 반대 방향에 있어도 고아다).
bool Described(const nodegraph::PinList* current, Name key,
               nodegraph::PinDirection direction) noexcept {
    if (current == nullptr) {
        return false;
    }

    const nodegraph::PinDescriptor* found = current->Find(key);
    return found != nullptr && found->direction == direction;
}

// 서술 밖 핀(고아 핀 또는 자리 노드 핀)을 방향 하나에 붙인다.
Result<void> AppendLoose(const GraphNodeContentInput& input, const nodegraph::PinList* current,
                         bool inputSide, bool orphan, Name domain, Array<GraphNodePinContent>& out,
                         Allocator& allocator) noexcept {
    NamePool& names = input.view.Registry().Names();
    Array<LoosePin> loose(allocator);
    const nodegraph::PinDirection direction =
        inputSide ? nodegraph::PinDirection::Input : nodegraph::PinDirection::Output;
    const Span<const nodegraph::GraphEdge> edges = inputSide ? input.edgesIn : input.edgesOut;
    for (const nodegraph::GraphEdge& edge : edges) {
        const Name key = inputSide ? edge.toPin : edge.fromPin;
        if (Described(current, key, direction)) {
            continue;
        }

        if (auto added = AddLoose(loose, key, true); !added) {
            return added;
        }
    }

    for (const nodegraph::RetainedPin& retained : input.node.retainedPins) {
        if (retained.direction != direction || Described(current, retained.key, direction)) {
            continue;
        }

        if (auto added = AddLoose(loose, retained.key, false); !added) {
            return added;
        }
    }

    if (auto sorted = SortLoose(names, loose); !sorted) {
        return sorted;
    }

    for (const LoosePin& pin : loose) {
        auto name = NameText(names, pin.key);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        GraphNodePinContent row;
        row.key = pin.key;
        row.direction = direction;
        row.kind = nodegraph::PinKind::Data;
        row.color = orphan ? GraphErrorColor : input.visuals.DefaultPinColor(domain);
        row.name = Move(name.Value());
        row.connected = pin.connected;
        row.orphan = orphan;
        if (auto pushed = out.TryPushBack(Move(row)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> BuildGraphNodeContent(Allocator& allocator, const GraphNodeContentInput& input,
                                   GraphNodeContent& out) noexcept {
    const nodegraph::GraphDocument& document = input.view.Document();
    const nodegraph::NodeTypeRegistry& registry = input.view.Registry();
    NamePool& names = registry.Names();
    const Name domain = document.domain;
    const nodegraph::GraphNode& node = input.node;

    out.node = node.id;
    out.type = node.type;
    out.inputs.Clear();
    out.outputs.Clear();
    out.disabled = node.enableState == nodegraph::NodeEnableState::Disabled;
    out.issue = GraphNodeIssue::None;
    out.pinsError = ErrorCode::None;
    out.advancedArrow = false;
    out.showAdvanced = input.layout != nullptr && input.layout->showAdvanced;
    out.bubbleVisible = false;
    out.bubble = Text();
    out.typeText = Text();
    out.marked = input.markSeverity != nodegraph::GraphDiagnosticSeverity::Info;
    out.markSeverity = input.markSeverity;
    out.markMessage = out.marked ? Text::FromValue(input.markMessage) : Text();

    auto typeText = NameText(names, node.type);
    if (!typeText) {
        return Result<void>::Failure(typeText.Error());
    }

    const nodegraph::RegisteredNodeType* registered = registry.FindNodeType(domain, node.type);
    nodegraph::PinList pins(allocator);
    if (registered == nullptr) {
        out.issue = GraphNodeIssue::UnknownType;
    } else if (auto collected = input.view.CollectPins(input.graph, node, pins); !collected) {
        out.issue = GraphNodeIssue::PinsFailed;
        out.pinsError = collected.Error();
    }

    if (registered != nullptr && !registered->descriptor.menu.displayName.IsEmpty()) {
        out.title = Text::FromValue(registered->descriptor.menu.displayName);
    } else {
        out.title = typeText.Value().Clone();
    }

    if (out.issue != GraphNodeIssue::None) {
        // 자리 노드·핀 목록 실패: 간선 끝·retainedPins로 핀 줄을 만든다.
        out.titleColor = GraphErrorColor;
        out.typeText = Move(typeText.Value());
        if (auto added = AppendLoose(input, nullptr, true, false, domain, out.inputs, allocator);
            !added) {
            return added;
        }

        if (auto added = AppendLoose(input, nullptr, false, false, domain, out.outputs, allocator);
            !added) {
            return added;
        }
    } else {
        out.titleColor = input.visuals.NodeTitleColor(domain, node.type);
        bool hasAdvanced = false;
        for (const nodegraph::PinDescriptor& pin : pins.View()) {
            const bool inputSide = pin.direction == nodegraph::PinDirection::Input;
            const bool connected =
                HasEdgeAt(inputSide ? input.edgesIn : input.edgesOut, pin.key, inputSide);
            hasAdvanced = hasAdvanced || pin.advanced;
            if (!PinShown(pin, connected, out.showAdvanced, input.visibility)) {
                continue;
            }

            GraphNodePinContent row;
            row.key = pin.key;
            row.direction = pin.direction;
            row.kind = pin.kind;
            row.type = pin.type;
            row.color = input.visuals.PinColor(domain, pin.kind, pin.type);
            row.connected = connected;
            row.passThrough = InPassThrough(registered->descriptor.passThrough, pin.key, inputSide);
            if (!pin.displayName.IsEmpty()) {
                row.name = Text::FromValue(pin.displayName);
            } else if (pin.kind != nodegraph::PinKind::Flow) {
                auto keyText = NameText(names, pin.key);
                if (!keyText) {
                    return Result<void>::Failure(keyText.Error());
                }

                row.name = Move(keyText.Value());
            }

            Array<GraphNodePinContent>& side = inputSide ? out.inputs : out.outputs;
            if (auto pushed = side.TryPushBack(Move(row)); !pushed) {
                return pushed;
            }
        }

        out.advancedArrow = hasAdvanced && input.visibility == GraphPinVisibility::All;
        if (auto added = AppendLoose(input, &pins, true, true, domain, out.inputs, allocator);
            !added) {
            return added;
        }

        if (auto added = AppendLoose(input, &pins, false, true, domain, out.outputs, allocator);
            !added) {
            return added;
        }
    }

    if (input.layout != nullptr && input.layout->bubbleVisible && !input.layout->bubble.IsEmpty()) {
        out.bubble = Text::FromValue(input.layout->bubble.View());
        out.bubbleVisible = true;
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
