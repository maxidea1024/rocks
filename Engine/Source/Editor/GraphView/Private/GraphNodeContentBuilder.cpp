#include "GraphPinValueRead.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <GraphView/GraphNodeContentBuilder.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphSchema.h>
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

// 서술 밖 핀 키 하나다(방향별로 모은다 — retained는 그 키의 retainedPins 칸, 없으면 null).
struct LoosePin {
    Name key;
    bool connected = false;
    const nodegraph::RetainedPin* retained = nullptr;
};

Result<void> AddLoose(Array<LoosePin>& pins, Name key, bool connected,
                      const nodegraph::RetainedPin* retained) noexcept {
    for (LoosePin& pin : pins) {
        if (pin.key == key) {
            pin.connected = pin.connected || connected;
            if (retained != nullptr) {
                pin.retained = retained;
            }

            return Result<void>::Success();
        }
    }

    return pins.TryPushBack(LoosePin{key, connected, retained});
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

        if (auto added = AddLoose(loose, key, true, nullptr); !added) {
            return added;
        }
    }

    for (const nodegraph::RetainedPin& retained : input.node.retainedPins) {
        if (retained.direction != direction || Described(current, retained.key, direction)) {
            continue;
        }

        if (auto added = AddLoose(loose, retained.key, false, &retained); !added) {
            return added;
        }
    }

    const nodegraph::GraphSchema* schema =
        orphan && inputSide ? input.view.Registry().FindSchema(domain) : nullptr;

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
        if (schema != nullptr && !pin.connected && pin.retained != nullptr &&
            !pin.retained->value.bytes.IsEmpty()) {
            // 고아 입력 핀의 저장 값은 lastType 서술로 읽기 전용 편집기에 보인다(GD-V52).
            if (auto filled = FillGraphPinValue({input.view, input.graph.id, input.node}, *schema,
                                                allocator, nullptr, pin.key, pin.retained->lastType,
                                                &pin.retained->value, false, row.value);
                !filled) {
                return filled;
            }
        }

        if (auto pushed = out.TryPushBack(Move(row)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 서술에 없는 핀이 남았는가다(AppendLoose가 붙일 것 — 간선의 끝과 retainedPins).
bool HasLoosePins(const GraphNodeContentInput& input, const nodegraph::PinList& pins) noexcept {
    for (const nodegraph::GraphEdge& edge : input.edgesIn) {
        if (!Described(&pins, edge.toPin, nodegraph::PinDirection::Input)) {
            return true;
        }
    }

    for (const nodegraph::GraphEdge& edge : input.edgesOut) {
        if (!Described(&pins, edge.fromPin, nodegraph::PinDirection::Output)) {
            return true;
        }
    }

    for (const nodegraph::RetainedPin& retained : input.node.retainedPins) {
        if (!Described(&pins, retained.key, retained.direction)) {
            return true;
        }
    }

    return false;
}

// 핀의 수가 꼴과 맞는가다(GD-V167).
bool PinsFitForm(const GraphNodeContentInput& input, const nodegraph::PinList& pins,
                 GraphNodeForm form) noexcept {
    usize inputs = 0;
    usize outputs = 0;
    for (const nodegraph::PinDescriptor& pin : pins.View()) {
        ++(pin.direction == nodegraph::PinDirection::Input ? inputs : outputs);
    }

    const bool counts =
        form == GraphNodeForm::Link ? inputs == 1 && outputs == 1 : inputs <= 1 && outputs == 1;
    return counts && !HasLoosePins(input, pins);
}

// 화살표의 끝이 될 수 있는 노드인가다. 다른 연결 노드는 될 수 없다.
bool EndsLink(const GraphNodeContentInput& input, Name domain, Guid node) noexcept {
    const nodegraph::GraphNode* found = input.view.FindNode(input.graph, node);
    return found != nullptr &&
           input.visuals.NodeShape(domain, found->type).form != GraphNodeForm::Link;
}

// 보일 꼴을 정한다. 등록한 꼴을 쓸 수 없으면 상자다.
GraphNodeForm ChooseForm(const GraphNodeContentInput& input, const nodegraph::PinList& pins,
                         Name domain, GraphNodeForm form, bool& mismatch) noexcept {
    if (form == GraphNodeForm::Box) {
        return form;
    }

    if (!PinsFitForm(input, pins, form)) {
        mismatch = true;
        return GraphNodeForm::Box;
    }

    const bool placed =
        form != GraphNodeForm::Link || (input.edgesIn.Size() == 1 && input.edgesOut.Size() == 1 &&
                                        EndsLink(input, domain, input.edgesIn[0].fromNode) &&
                                        EndsLink(input, domain, input.edgesOut[0].toNode));
    return placed ? form : GraphNodeForm::Box;
}

// 처리기가 답한 안쪽 핀을 보이는 핀에 붙인다.
void FillInnerPins(const GraphNodeContentInput& input, Allocator& allocator,
                   GraphNodeContent& out) noexcept {
    if (input.innerPins == nullptr || !input.innerPins->HasInnerPins(input.node)) {
        return;
    }

    GraphInnerPinSet found(allocator);
    if (auto read = input.innerPins->ReadInnerPins(input.view, input.graph, input.node, found);
        !read) {
        Log::Warning(LogGraphView, "Graph node {Node} inner pins could not be read ({Error})",
                     input.node.id, ErrorCodeName(read.Error()));
        return;
    }

    for (const GraphInnerPinRow& row : found.rows) {
        Array<GraphNodePinContent>& pins =
            row.direction == nodegraph::PinDirection::Input ? out.inputs : out.outputs;
        for (GraphNodePinContent& pin : pins) {
            if (!(pin.key == row.pin) || pin.orphan) {
                continue;
            }

            pin.innerCount = math::Min(row.count, MaxGraphInnerPins);
            for (uint32 component = 0; component < pin.innerCount; ++component) {
                pin.innerValues[component] = row.values[component];
            }
        }
    }

    out.innerLinks = Move(found.links);
    out.innerEditable = !input.readOnly;
}

} // namespace

Vec2 ReadGraphNodeLiveSize(const GraphNodeLiveContentSource& source,
                           const nodegraph::GraphNode& node,
                           const GraphNodeContent& content) noexcept {
    if (content.form != GraphNodeForm::Box || content.reroute ||
        content.issue != GraphNodeIssue::None) {
        return {};
    }

    const Optional<Vec2> size = source.LiveContentSize(node);
    return size && size->IsFinite() && size->x > 0.0f && size->y > 0.0f ? *size : Vec2{};
}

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
    out.hiddenInputs.Clear();
    out.hiddenOutputs.Clear();
    out.disabledBanner = node.enableState == nodegraph::NodeEnableState::Disabled;
    out.disabled = out.disabledBanner || input.unused;
    out.reroute = false;
    out.form = GraphNodeForm::Box;
    out.formMismatch = false;
    out.cornerRadius = 0.0f;
    out.presentation = {};
    out.issue = GraphNodeIssue::None;
    out.pinsError = ErrorCode::None;
    out.advancedArrow = false;
    out.showAdvanced = input.layout != nullptr && input.layout->showAdvanced;
    out.bodyArrow = false;
    out.previewButton = false;
    out.bodyShown = false;
    out.bodyLive = false;
    out.bodySize = Vec2{};
    out.liveSize = Vec2{};
    out.controls = {};
    out.innerLinks.Clear();
    out.innerEditable = false;
    out.bubbleVisible = false;
    out.bubble = Text();
    out.typeText = Text();
    out.marked = input.markSeverity != nodegraph::GraphDiagnosticSeverity::Info;
    out.markSeverity = input.markSeverity;
    out.markMessage = out.marked ? Text::FromValue(input.markMessage) : Text();
    out.nestedIssueCount = input.nestedIssueCount;
    out.nestedIssueSeverity = input.nestedIssueSeverity;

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

    nodegraph::GraphNodeTitle title(allocator);
    if (auto described = nodegraph::ReadGraphNodeTitle(input.view, node, allocator, title);
        !described) {
        return described;
    }

    if (input.presenter != nullptr && registered != nullptr) {
        if (auto adjusted = input.presenter->AdjustTitle(input.view, node, title); !adjusted) {
            return adjusted;
        }
    }

    if (!input.graphTitle.IsEmpty()) {
        if (auto titled = title.name.TryAssign(input.graphTitle); !titled) {
            return titled;
        }
    }

    out.title = Text::FromValue(title.name.View());
    out.titleDetails = title.details.IsEmpty() ? Text() : Text::FromValue(title.details.View());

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
        const Optional<LinearColor> ownColor = input.presenter != nullptr
                                                   ? input.presenter->TitleColor(node)
                                                   : Optional<LinearColor>();
        out.titleColor = ownColor ? *ownColor : input.visuals.NodeTitleColor(domain, node.type);
        const GraphNodeShape shape = input.visuals.NodeShape(domain, node.type);
        out.form = ChooseForm(input, pins, domain, shape.form, out.formMismatch);
        const bool box = out.form == GraphNodeForm::Box;
        if (!box) {
            out.cornerRadius = shape.cornerRadius;
            out.presentation.icon = shape.icon;
            if (input.presenter != nullptr) {
                input.presenter->PresentNode(input.view, node, out.presentation);
            }
        }

        const nodegraph::GraphSchema* schema = registry.FindSchema(domain);
        bool hasAdvanced = false;
        for (const nodegraph::PinDescriptor& pin : pins.View()) {
            const bool inputSide = pin.direction == nodegraph::PinDirection::Input;
            const bool connected =
                HasEdgeAt(inputSide ? input.edgesIn : input.edgesOut, pin.key, inputSide);
            GraphPinPresentation presentation;
            if (!box) {
                // 핀이 줄이 아니라 노드의 모양이라 숨기거나 이름을 붙일 수 없다.
                presentation.unnamed = true;
            } else if (input.presenter != nullptr) {
                input.presenter->Present({node, pin}, presentation);
            }

            if (presentation.hidden && !connected) {
                continue;
            }

            Text name = presentation.unnamed ? Text() : Move(presentation.name);
            if (presentation.unnamed || !name.IsEmpty()) {
                // 처리기가 정한 이름이다.
            } else if (!pin.displayName.IsEmpty()) {
                name = Text::FromValue(pin.displayName);
            } else if (pin.kind != nodegraph::PinKind::Flow) {
                auto keyText = NameText(names, pin.key);
                if (!keyText) {
                    return Result<void>::Failure(keyText.Error());
                }

                name = Move(keyText.Value());
            }

            if (presentation.hidden) {
                Array<GraphHiddenPin>& hidden = inputSide ? out.hiddenInputs : out.hiddenOutputs;
                if (auto pushed = hidden.TryPushBack(GraphHiddenPin{pin.key, Move(name)});
                    !pushed) {
                    return pushed;
                }

                continue;
            }

            hasAdvanced = hasAdvanced || (box && pin.advanced);
            if (box && !PinShown(pin, connected, out.showAdvanced, input.visibility)) {
                continue;
            }

            GraphNodePinContent row;
            row.key = pin.key;
            row.direction = pin.direction;
            row.kind = pin.kind;
            row.type = pin.type;
            row.color =
                input.visuals.PinColor(domain, node.type, pin.key, pin.kind, pin.type, connected);
            row.connected = connected;
            row.passThrough = InPassThrough(registered->descriptor.passThrough, pin.key, inputSide);
            row.inactive = presentation.inactive;
            row.toolTip = Move(presentation.toolTip);
            row.name = Move(name);

            // 값 편집기는 연결 없는 입력 Data 핀이고 정책이 Hidden이 아닐 때만이다(GD-V52 — UE
            // GetDefaultValueVisibility). 비활성 노드도 편집한다(UE). 쓰이지 않는 핀에는 두지
            // 않는다(UE FMaterialEditorGraphPanelPinFactory).
            if (box && schema != nullptr && inputSide && !connected && !row.inactive &&
                pin.kind == nodegraph::PinKind::Data &&
                pin.valuePolicy != nodegraph::PinValuePolicy::Hidden) {
                const bool editable =
                    pin.valuePolicy == nodegraph::PinValuePolicy::Editable && !input.readOnly;
                if (auto filled = FillGraphPinValue(
                        {input.view, input.graph.id, input.node}, *schema, allocator, &pin, pin.key,
                        pin.type, FindStoredGraphPinValue(node, pin.key), editable, row.value);
                    !filled) {
                    return filled;
                }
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

        // 입력 하나와 출력 하나만 있을 때 점이다(GD-V121).
        if (box && registry.IsReroute(node.type) && out.inputs.Size() == 1 &&
            out.outputs.Size() == 1) {
            out.reroute = true;
            out.inputs[0].name = Text();
            out.outputs[0].name = Text();
        }

        const bool rows = box && !out.reroute;
        if (input.bodies != nullptr && rows && input.bodies->HasBody(node)) {
            out.bodyArrow = true;
            out.previewButton = input.previewsNodes;
            out.bodyShown = input.layout != nullptr && !input.layout->collapsed;
            out.bodyLive = input.layout != nullptr && input.layout->bodyLive;
            out.bodySize = out.bodyShown ? input.bodies->BodySize() : Vec2{};
        }

        if (input.controls != nullptr && rows && !input.readOnly) {
            out.controls = input.controls->ControlsOf(input.view, node);
        }

        if (rows) {
            if (input.liveContents != nullptr) {
                out.liveSize = ReadGraphNodeLiveSize(*input.liveContents, node, out);
            }

            FillInnerPins(input, allocator, out);
        }
    }

    if (input.layout != nullptr && input.layout->bubbleVisible && !input.layout->bubble.IsEmpty()) {
        out.bubble = Text::FromValue(input.layout->bubble.View());
        out.bubbleVisible = true;
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
