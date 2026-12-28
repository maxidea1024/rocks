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

// 값의 kind가 쓰는 성분이 모두 유한한지다.
// 해석한 값을 보일 수 있는지다(유한 성분, Enum은 서술 항목에 있는 값 — 아니면 망가진 값).
bool ContentPinValueValid(const nodegraph::GraphPinValue& value,
                          const nodegraph::GraphPinValueInfo& info) noexcept {
    const uint32 count = nodegraph::GraphPinValueComponentCount(value.kind);
    for (uint32 index = 0; index < count; ++index) {
        if (!math::IsFinite(value.components[index])) {
            return false;
        }
    }

    if (value.kind != nodegraph::GraphPinValueKind::Enum) {
        return true;
    }

    for (const nodegraph::GraphPinEnumEntry& entry : info.enumEntries) {
        if (entry.value == value.enumValue) {
            return true;
        }
    }

    return false;
}

// 입력 핀의 저장 값 Record다(없으면 null).
const nodegraph::PropertyRecord* FindStoredValue(const nodegraph::GraphNode& node,
                                                 Name pin) noexcept {
    const nodegraph::PinValueEntry* entry = nodegraph::FindInputDefault(node, pin);
    return entry != nullptr ? &entry->value : nullptr;
}

// 입력 핀 하나의 값 편집기 내용을 채운다(11.4.7절 GD-V51·GD-V52). descriptor가 null이면 고아 핀이다
// (type은 lastType). stored가 null이면 저장 값이 없다. 서술 실패는 kind None과 error, 해석 실패는
// corrupt와 기본값이다 — 오류로 올리는 것은 할당 실패뿐이다.
Result<void> FillPinValue(const GraphNodeContentInput& input, const nodegraph::GraphSchema& schema,
                          Allocator& allocator, const nodegraph::PinDescriptor* descriptor,
                          Name key, nodegraph::PinTypeId type,
                          const nodegraph::PropertyRecord* stored, bool editable,
                          GraphNodePinValue& out) noexcept {
    nodegraph::GraphPinValueQuery query;
    query.view = &input.view;
    query.graph = input.graph.id;
    query.node = &input.node;
    query.pin = key;
    query.descriptor = descriptor;
    query.type = type;
    query.allocator = &allocator;

    nodegraph::GraphPinValueInfo info;
    if (auto described = schema.DescribePinValue(query, info); !described) {
        if (described.Error() == ErrorCode::OutOfMemory) {
            return described;
        }

        out.error = described.Error();
        return Result<void>::Success();
    }

    if (info.kind == nodegraph::GraphPinValueKind::None) {
        return Result<void>::Success();
    }

    nodegraph::GraphPinValue value = info.defaultValue;
    if (stored != nullptr) {
        nodegraph::GraphPinValue decoded;
        decoded.kind = info.kind;
        auto read = schema.DecodePinValue(query, stored->bytes.View(), decoded);
        if (!read && read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        if (read && decoded.kind == info.kind && ContentPinValueValid(decoded, info)) {
            value = decoded;
        } else {
            out.corrupt = true;
            out.error = read ? ErrorCode::CorruptData : read.Error();
        }
    }

    // 글은 Text가 쥔다(Decode의 StringView는 저장 byte를 빌린다 — 이 호출 동안만 유효).
    if (info.kind == nodegraph::GraphPinValueKind::Text) {
        out.text = Text::FromValue(value.text);
    }

    value.text = StringView();
    out.info = info;
    out.value = value;
    out.stored = stored != nullptr;
    out.editable = editable;
    return Result<void>::Success();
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
            if (auto filled =
                    FillPinValue(input, *schema, allocator, nullptr, pin.key,
                                 pin.retained->lastType, &pin.retained->value, false, row.value);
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
    out.issue = GraphNodeIssue::None;
    out.pinsError = ErrorCode::None;
    out.advancedArrow = false;
    out.showAdvanced = input.layout != nullptr && input.layout->showAdvanced;
    out.bodyArrow = false;
    out.previewButton = false;
    out.bodyShown = false;
    out.bodyLive = false;
    out.bodySize = Vec2{};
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
        const nodegraph::GraphSchema* schema = registry.FindSchema(domain);
        bool hasAdvanced = false;
        for (const nodegraph::PinDescriptor& pin : pins.View()) {
            const bool inputSide = pin.direction == nodegraph::PinDirection::Input;
            const bool connected =
                HasEdgeAt(inputSide ? input.edgesIn : input.edgesOut, pin.key, inputSide);
            GraphPinPresentation presentation;
            if (input.presenter != nullptr) {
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

            hasAdvanced = hasAdvanced || pin.advanced;
            if (!PinShown(pin, connected, out.showAdvanced, input.visibility)) {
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
            if (schema != nullptr && inputSide && !connected && !row.inactive &&
                pin.kind == nodegraph::PinKind::Data &&
                pin.valuePolicy != nodegraph::PinValuePolicy::Hidden) {
                const bool editable =
                    pin.valuePolicy == nodegraph::PinValuePolicy::Editable && !input.readOnly;
                if (auto filled = FillPinValue(input, *schema, allocator, &pin, pin.key, pin.type,
                                               FindStoredValue(node, pin.key), editable, row.value);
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
        if (registry.IsReroute(node.type) && out.inputs.Size() == 1 && out.outputs.Size() == 1) {
            out.reroute = true;
            out.inputs[0].name = Text();
            out.outputs[0].name = Text();
        }

        if (input.bodies != nullptr && !out.reroute && input.bodies->HasBody(node)) {
            out.bodyArrow = true;
            out.previewButton = input.previewsNodes;
            out.bodyShown = input.layout != nullptr && !input.layout->collapsed;
            out.bodyLive = input.layout != nullptr && input.layout->bodyLive;
            out.bodySize = out.bodyShown ? input.bodies->BodySize() : Vec2{};
        }

        if (input.controls != nullptr && !out.reroute && !input.readOnly) {
            out.controls = input.controls->ControlsOf(input.view, node);
        }

        if (!out.reroute) {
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
