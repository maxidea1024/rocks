#include <NodeGraphTools/GraphActions.h>

#include "NodeGraphToolsLog.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <NodeGraph/GraphConnectCheck.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Serialization/Record.h>

// 노드 생성 메뉴 항목이다(Docs/Design/NodeGraph 11.4절 NG5e 세부 GD-V45·GD-V46·GD-V48).
namespace rocks::nodegraph {

namespace {

// schema 도메인 항목을 메뉴 항목으로 받는다.
class GraphActionCollector final : public GraphMenuSink {
public:
    explicit GraphActionCollector(Array<GraphActionEntry>& out) noexcept : out_(out) {
    }

    Result<void> Add(const GraphMenuAction& action) noexcept override {
        if (action.displayName.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        GraphActionEntry entry;
        entry.kind = GraphActionKind::Domain;
        entry.displayName = action.displayName;
        entry.category = action.category;
        entry.keywords = action.keywords;
        entry.tooltip = action.tooltip;
        entry.grouping = action.grouping;
        entry.domainAction = action.action;
        entry.order = static_cast<uint32>(out_.Size());
        return out_.TryPushBack(entry);
    }

private:
    Array<GraphActionEntry>& out_;
};

// 메뉴에 보일 수 있는 종류인가(이름이 있고 접기 명령이 만드는 경계·접기 종류가 아님).
bool IsMenuNodeType(const NodeTypeRegistry& registry, const RegisteredNodeType& type) noexcept {
    const Name name = type.descriptor.type;
    return !type.descriptor.menu.displayName.IsEmpty() && !registry.IsBoundary(name) &&
           !registry.IsCollapsed(name);
}

// 등록 종류의 항목을 out 끝에 더한다.
Result<void> AddNodeTypeAction(const NodeTypeDescriptor& descriptor,
                               Array<GraphActionEntry>& out) noexcept {
    GraphActionEntry entry;
    entry.kind = GraphActionKind::NodeType;
    entry.displayName = descriptor.menu.displayName;
    entry.category = descriptor.menu.category;
    entry.keywords = descriptor.menu.keywords;
    entry.tooltip = descriptor.menu.tooltip;
    entry.nodeType = descriptor.type;
    entry.order = static_cast<uint32>(out.Size());
    return out.TryPushBack(entry);
}

bool DocumentHasNodeType(const GraphDocument& document, Name type) noexcept {
    for (const Graph& graph : document.graphs) {
        for (const GraphNode& node : graph.nodes) {
            if (node.type == type) {
                return true;
            }
        }
    }

    return false;
}

// 할당 실패만 오류로 넘기고 나머지 판정 실패는 "잇지 못함"으로 본다(메뉴 거르기는 미리 보기다 —
// 실제 명령은 mutator가 다시 판정한다). 그렇게 뺀 종류는 모아서 Warning 하나로 남긴다.
bool GraphActionIsResourceError(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory;
}

// 자동 잇기가 판정 하나를 쓰는 방법이다(UE AutowireNewNode — MAKE는 잇고 BREAK_OTHERS_A는 끼운다).
enum class GraphAutowireStep : uint8 {
    // 바로 이을 수 없다(거부·변환 노드 판정).
    Skip,
    // 그대로 잇는다.
    Connect,
    // 끈 핀의 기존 간선 자리에 새 노드를 끼운다.
    Insert
};

// 끈 핀 방향과 판정으로 자동 잇기 방법을 정한다. 새 노드 쪽 핀의 기존 간선을 바꾸는 판정은 새
// 노드에 간선이 없으므로 그대로 잇기다. 끈 핀 쪽 간선을 바꾸는 판정이면 끼운다.
GraphAutowireStep GraphAutowireStepFor(PinDirection from, ConnectAction action) noexcept {
    switch (action) {
    case ConnectAction::Make:
        return GraphAutowireStep::Connect;
    case ConnectAction::MakeReplacingInput:
        return from == PinDirection::Input ? GraphAutowireStep::Insert : GraphAutowireStep::Connect;
    case ConnectAction::MakeReplacingOutput:
        return from == PinDirection::Output ? GraphAutowireStep::Insert
                                            : GraphAutowireStep::Connect;
    case ConnectAction::MakeReplacingBoth:
        return GraphAutowireStep::Insert;
    case ConnectAction::Deny:
    case ConnectAction::MakeWithConversion:
        return GraphAutowireStep::Skip;
    }

    return GraphAutowireStep::Skip;
}

// 이 판정으로 바로 이을 수 있는가(막힘 없음).
bool GraphAutowireAccepts(PinDirection from, const ConnectCheck& check) noexcept {
    return check.block == ConnectBlock::None &&
           GraphAutowireStepFor(from, check.verdict.action) != GraphAutowireStep::Skip;
}

// 사이에 변환 노드를 넣어 이을 수 있는가. 바로 이을 핀이 없을 때 쓰는 둘째 후보다(11.4.23절
// GD-V175 — UE AutowireNewNode의 BackupConnection).
bool GraphAutowireAcceptsConversion(const ConnectCheck& check) noexcept {
    return check.block == ConnectBlock::None &&
           check.verdict.action == ConnectAction::MakeWithConversion;
}

// 시험 노드 판정에서 뺀 종류다(Warning 하나로 남긴다).
struct GraphActionProbeFailures {
    uint32 count = 0;
    // 첫 종류의 메뉴 이름이다(Name 글은 pool 없이는 못 읽는다 — 서술 정적 data).
    StringView firstType;
    ErrorCode firstError = ErrorCode::None;

    void Note(StringView type, ErrorCode error) noexcept {
        if (count == 0) {
            firstType = type;
            firstError = error;
        }

        ++count;
    }
};

// 새 노드 속성을 out에 채운다(Docs/Design/NodeGraph 7장 개정 40 — schema WriteNewNodeProperties).
// 속성 struct가 없는 종류는 빈 바이트다. ids가 null이면 시험 노드다. from이 있으면 그 핀에 맞춘다
// (GD-V151). 오류: schema 없음 NotFound, schema 오류, 쓴 Record의 schema가 서술과 다르면
// InvalidArgument.
Result<void> WriteGraphNewNodeProperties(const GraphReadView& view,
                                         const NodeTypeDescriptor& descriptor, GraphIdSource* ids,
                                         const Optional<PinDescriptor>& from, Allocator& scratch,
                                         PropertyRecord& out) noexcept {
    out.bytes.Clear();
    if (descriptor.propertiesStruct.high == 0 && descriptor.propertiesStruct.low == 0) {
        return Result<void>::Success();
    }

    const GraphSchema* schema = view.Registry().FindSchema(view.Document().domain);
    if (schema == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto written = schema->WriteNewNodeProperties(view, descriptor, ids, scratch, out.bytes);
    if (written && from) {
        written = schema->FitNewNodeToPin(descriptor, *from, scratch, out.bytes);
    }

    if (!written) {
        out.bytes.Clear();
        return written;
    }

    auto header = ReadRecordHeader(out.bytes.View());
    if (!header || header.Value().schema != descriptor.propertiesStruct) {
        out.bytes.Clear();
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

// query의 첫 핀의 서술이다. 끈 핀이 없거나, 노드나 핀이 정의에서 사라졌으면 비었다. 오류: 할당
// 실패.
Result<Optional<PinDescriptor>> FindDraggedPin(const GraphMenuQuery& query, const Graph& graph,
                                               Allocator& scratch) noexcept {
    using Out = Result<Optional<PinDescriptor>>;
    if (query.fromPins.IsEmpty()) {
        return Out::Success({});
    }

    const GraphMenuPin& from = query.fromPins[0];
    const GraphNode* node = query.view->FindNode(graph, from.pin.node);
    if (node == nullptr) {
        return Out::Success({});
    }

    PinList pins(scratch);
    if (auto collected = query.view->CollectPins(graph, *node, pins); !collected) {
        // 읽지 못하는 노드의 핀은 연결 판정이 다룬다.
        return GraphActionIsResourceError(collected.Error()) ? Out::Failure(collected.Error())
                                                             : Out::Success({});
    }

    for (const PinDescriptor& pin : pins.View()) {
        if (pin.key == from.pin.pin && pin.direction == from.direction) {
            return Out::Success(pin);
        }
    }

    return Out::Success({});
}

// 호스트가 새 노드의 속성을 고친다(GD-V109). 속성이 없는 종류에는 부르지 않는다. 오류: 처리기의
// 오류, 고친 Record의 schema가 서술과 다르면 InvalidArgument.
Result<void> PrepareNewNode(const GraphNodePrepare* prepare, const GraphNodePrepareArgs& args,
                            PropertyRecord& properties) noexcept {
    if (prepare == nullptr || !prepare->IsBound() || properties.bytes.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto prepared = prepare->Execute(args, properties.bytes); !prepared) {
        return prepared;
    }

    auto header = ReadRecordHeader(properties.bytes.View());
    return header && header.Value().schema == args.type.propertiesStruct
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 시험 노드의 속성을 채우는 것이다. 호스트 처리기가 없으면 schema의 첫 값 그대로다.
struct GraphActionProbeHost {
    const GraphNodePrepare* prepare = nullptr;
    Guid hostItem;
    // 끈 핀의 서술이다.
    Optional<PinDescriptor> dragged;
    // 연결선에서 연 메뉴다. 선에 끼울 때는 변환 노드가 드는 핀을 쓰지 않는다(FindWireEndCheck).
    bool isOnWire = false;
};

// 시험 노드(문서에 없음)의 핀 가운데 끈 핀과 자동 잇기로 이을 수 있는 것이 있는지다. 할당 밖 판정
// 실패는 failures에 적고 "잇지 못함"으로 본다.
Result<bool> ProbeNodeConnects(const GraphReadView& view, const Graph& graph,
                               const GraphMenuPin& from, const RegisteredNodeType& type,
                               const GraphActionProbeHost& host, Allocator& scratch,
                               GraphActionProbeFailures& failures) noexcept {
    GraphNode probe(scratch);
    probe.id = GraphActionProbeNodeId;
    probe.type = type.descriptor.type;
    probe.typeSchemaVersion = type.descriptor.schemaVersion;
    // 동적 핀이 속성을 읽는 종류도 새 노드와 같은 핀을 내게 속성을 채운다(GD-V45a).
    auto filled = WriteGraphNewNodeProperties(view, type.descriptor, nullptr, host.dragged, scratch,
                                              probe.properties);
    if (filled) {
        filled = PrepareNewNode(
            host.prepare, {.type = type.descriptor, .hostItem = host.hostItem, .checking = true},
            probe.properties);
    }

    if (!filled) {
        if (GraphActionIsResourceError(filled.Error())) {
            return Result<bool>::Failure(filled.Error());
        }

        failures.Note(type.descriptor.menu.displayName, filled.Error());
        return Result<bool>::Success(false);
    }

    PinList pins(scratch);
    if (auto collected = view.CollectPins(graph, probe, pins); !collected) {
        if (GraphActionIsResourceError(collected.Error())) {
            return Result<bool>::Failure(collected.Error());
        }

        failures.Note(type.descriptor.menu.displayName, collected.Error());
        return Result<bool>::Success(false);
    }

    Optional<ErrorCode> failed;
    for (const PinDescriptor& pin : pins.View()) {
        if (pin.direction == from.direction) {
            continue;
        }

        auto check =
            CheckConnection(view, graph.id, ConnectEnd{from.pin, from.direction},
                            ConnectEnd{PinRef{probe.id, pin.key}, pin.direction}, scratch, &probe);
        if (!check) {
            if (GraphActionIsResourceError(check.Error())) {
                return Result<bool>::Failure(check.Error());
            }

            failed = check.Error();
            continue;
        }

        if (GraphAutowireAccepts(from.direction, check.Value()) ||
            (!host.isOnWire && GraphAutowireAcceptsConversion(check.Value()))) {
            return Result<bool>::Success(true);
        }
    }

    if (failed) {
        failures.Note(type.descriptor.menu.displayName, *failed);
    }

    return Result<bool>::Success(false);
}

// 항목 정렬 비교다(앞서면 음수).
int CompareGraphActions(const GraphActionEntry& left, const GraphActionEntry& right) noexcept {
    if (left.grouping != right.grouping) {
        return left.grouping > right.grouping ? -1 : 1;
    }

    const StringView texts[2][2] = {{left.category, right.category},
                                    {left.displayName, right.displayName}};
    for (const auto& pair : texts) {
        if (const int folded = CompareIgnoringAsciiCase(pair[0], pair[1]); folded != 0) {
            return folded;
        }

        if (const int exact = StringView::CompareBytes(pair[0], pair[1]); exact != 0) {
            return exact;
        }
    }

    if (left.order != right.order) {
        return left.order < right.order ? -1 : 1;
    }

    return 0;
}

// 새 노드 자리다(UE FEdGraphSchemaAction_NewNode::CreateNode — 입력 핀에서 끌었으면 밀기, 격자
// 맞춤).
Vec2 NewNodePosition(const GraphMenuQuery& query) noexcept {
    Vec2 position = query.position;
    if (!query.fromPins.IsEmpty() && query.fromPins[0].direction == PinDirection::Input) {
        const NodeLayout* from =
            query.layout != nullptr
                ? FindNodeLayout(*query.layout, query.graph, query.fromPins[0].pin.node)
                : nullptr;
        if (from != nullptr && math::Abs(from->position.x - position.x) < GraphActionPushDistance) {
            position.x = from->position.x - GraphActionPushDistance;
        }
    }

    return {math::GridSnap(position.x, GraphActionSnap),
            math::GridSnap(position.y, GraphActionSnap)};
}

// 새 노드 입력 핀에 이번 명령으로 이미 이은 간선 수다(명령은 아직 적용 전이라 판정이 보지 못한다 —
// UE는 잇는 즉시 적용되어 꽉 찬 핀을 건너뛴다).
uint32 UsedInputEdges(Span<const Name> used, Name pin) noexcept {
    uint32 count = 0;
    for (const Name& key : used) {
        count += key == pin ? 1u : 0u;
    }

    return count;
}

// 끈 핀의 기존 간선 반대쪽 끝을 새 노드에서 끈 핀과 같은 방향의 이을 수 있는 첫 핀에 잇는다(UE
// InsertNewNode — 끈 핀이 입력이면 기존 출처 → 새 노드 입력, 출력이면 새 노드 출력 → 기존 첫 대상).
// 기존 간선이나 이을 핀이 없으면 아무것도 더하지 않는다. 변환 노드가 드는 핀은 맞지 않는 핀이다:
// 이미 이어진 입구를 새 상태로 옮길 때 새 상태에서 옛 상태로 가는 전이가 생기지 않는다.
Result<void> ConnectOldEnd(const GraphReadView& view, const Graph& graph, const GraphMenuPin& from,
                           const GraphNode& node, const PinList& pins, Allocator& scratch,
                           Array<Name>& used, GraphCommandList& out) noexcept {
    Optional<ConnectEnd> old;
    if (from.direction == PinDirection::Input) {
        for (const GraphEdge& edge : view.EdgesInto(graph, from.pin.node)) {
            if (edge.toPin == from.pin.pin) {
                old = ConnectEnd{PinRef{edge.fromNode, edge.fromPin}, PinDirection::Output};
                break;
            }
        }
    } else {
        Array<GraphEdge> edges(scratch);
        if (auto collected = view.CollectEdgesFrom(graph, from.pin.node, from.pin.pin, edges);
            !collected) {
            return collected;
        }

        if (!edges.IsEmpty()) {
            old = ConnectEnd{PinRef{edges[0].toNode, edges[0].toPin}, PinDirection::Input};
        }
    }

    if (!old) {
        return Result<void>::Success();
    }

    for (const PinDescriptor& pin : pins.View()) {
        if (pin.direction != from.direction ||
            (pin.direction == PinDirection::Input && pin.maxEdges != UnlimitedEdges &&
             UsedInputEdges(used.View(), pin.key) >= pin.maxEdges)) {
            continue;
        }

        auto check =
            CheckConnection(view, graph.id, *old,
                            ConnectEnd{PinRef{node.id, pin.key}, pin.direction}, scratch, &node);
        if (!check) {
            return Result<void>::Failure(check.Error());
        }

        if (check.Value().Allowed() &&
            check.Value().verdict.action != ConnectAction::MakeWithConversion) {
            if (pin.direction == PinDirection::Input) {
                if (auto noted = used.TryPushBack(pin.key); !noted) {
                    return noted;
                }
            }

            return out.Connect(graph.id, check.Value().edge);
        }
    }

    return Result<void>::Success();
}

// 끈 핀 하나를 새 노드에 잇는다(UE AutowireNewNode). 바로 이을 수 있는 첫 핀을 쓰고, 없으면 변환
// 노드를 넣어 이을 수 있는 첫 핀을 쓴다. used는 새 노드 입력 핀에 이은 키 목록이다(이 함수가
// 더한다). 이었으면 참이다.
Result<bool> AutowirePin(const GraphReadView& view, const Graph& graph, const GraphMenuPin& from,
                         const GraphNode& node, const PinList& pins, Allocator& scratch,
                         Array<Name>& used, GraphCommandList& out) noexcept {
    // 이은 새 노드 핀을 적고 잇기를 더한다.
    const auto connect = [&](const PinDescriptor& pin, const GraphEdge& edge) noexcept {
        if (pin.direction == PinDirection::Input) {
            if (auto noted = used.TryPushBack(pin.key); !noted) {
                return Result<bool>::Failure(noted.Error());
            }
        }

        auto connected = out.Connect(graph.id, edge);
        return connected ? Result<bool>::Success(true) : Result<bool>::Failure(connected.Error());
    };

    const PinDescriptor* conversionPin = nullptr;
    GraphEdge conversionEdge;
    for (const PinDescriptor& pin : pins.View()) {
        if (pin.direction == from.direction) {
            continue;
        }

        if (pin.direction == PinDirection::Input && pin.maxEdges != UnlimitedEdges &&
            UsedInputEdges(used.View(), pin.key) >= pin.maxEdges) {
            continue;
        }

        auto check =
            CheckConnection(view, graph.id, ConnectEnd{from.pin, from.direction},
                            ConnectEnd{PinRef{node.id, pin.key}, pin.direction}, scratch, &node);
        if (!check) {
            return Result<bool>::Failure(check.Error());
        }

        const ConnectCheck& result = check.Value();
        if (conversionPin == nullptr && GraphAutowireAcceptsConversion(result)) {
            conversionPin = &pin;
            conversionEdge = result.edge;
        }

        if (!GraphAutowireAccepts(from.direction, result)) {
            continue;
        }

        // 끈 핀 쪽 기존 간선을 바꾸는 판정이면 사이에 끼운다: 기존 반대쪽 끝 ↔ 새 노드를 먼저 잇고,
        // 끈 핀 ↔ 새 노드(mutator가 같은 판정으로 기존 간선을 뺀다)를 잇는다.
        if (GraphAutowireStepFor(from.direction, result.verdict.action) ==
            GraphAutowireStep::Insert) {
            if (auto inserted = ConnectOldEnd(view, graph, from, node, pins, scratch, used, out);
                !inserted) {
                return Result<bool>::Failure(inserted.Error());
            }
        }

        return connect(pin, result.edge);
    }

    return conversionPin != nullptr ? connect(*conversionPin, conversionEdge)
                                    : Result<bool>::Success(false);
}

// 메뉴가 가진 두 핀을 잇는 간선이다(연결선에서 연 메뉴 — 출력, 입력 차례). 아니면 비었다.
Optional<GraphEdge> FindJoiningEdge(const GraphReadView& view, const Graph& graph,
                                    Span<const GraphMenuPin> pins) noexcept {
    if (pins.Size() != 2 || pins[0].direction != PinDirection::Output ||
        pins[1].direction != PinDirection::Input) {
        return {};
    }

    for (const GraphEdge& edge : view.EdgesInto(graph, pins[1].pin.node)) {
        if (edge.toPin == pins[1].pin.pin && edge.fromNode == pins[0].pin.node &&
            edge.fromPin == pins[0].pin.pin) {
            return edge;
        }
    }

    return {};
}

// 판정이 입력 핀의 기존 간선을 빼는가.
bool ReplacesInputEdge(ConnectAction action) noexcept {
    return action == ConnectAction::MakeReplacingInput ||
           action == ConnectAction::MakeReplacingBoth;
}

// 연결선의 한쪽 끝 end와 이을 새 노드 핀의 판정이다(핀 차례로 처음 맞는 것 — 없으면 비었다). 입력
// 끝은 끼울 간선이 자리를 비우므로 간선 수 한도를 보지 않는다. 변환 노드가 있어야 이어지는 핀은
// 맞지 않는 핀이다.
Result<Optional<ConnectCheck>> FindWireEndCheck(const GraphReadView& view, const Graph& graph,
                                                const ConnectEnd& end, const GraphNode& node,
                                                const PinList& pins, Allocator& scratch) noexcept {
    for (const PinDescriptor& pin : pins.View()) {
        if (pin.direction == end.direction) {
            continue;
        }

        auto check =
            CheckConnection(view, graph.id, end,
                            ConnectEnd{PinRef{node.id, pin.key}, pin.direction}, scratch, &node);
        if (!check) {
            return Result<Optional<ConnectCheck>>::Failure(check.Error());
        }

        const bool freed =
            end.direction == PinDirection::Input && check.Value().block == ConnectBlock::EdgeLimit;
        if (freed || GraphAutowireAccepts(end.direction, check.Value())) {
            return Result<Optional<ConnectCheck>>::Success(check.Value());
        }
    }

    return Result<Optional<ConnectCheck>>::Success({});
}

// 간선의 출력 핀이 순서를 지키는 핀이면 그 간선들을 순번 순으로 out에 모으고, wire 자리에 next를
// 둔다. 순서가 없거나 간선이 하나뿐이면 out은 빈다.
Result<void> CollectSplitOrder(const GraphReadView& view, const Graph& graph, const GraphEdge& wire,
                               const GraphEdge& next, Allocator& scratch,
                               Array<GraphEdge>& out) noexcept {
    out.Clear();
    const GraphNode* node = view.FindNode(graph, wire.fromNode);
    if (node == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    PinList pins(scratch);
    if (auto collected = view.CollectPins(graph, *node, pins); !collected) {
        return collected;
    }

    bool ordered = false;
    for (const PinDescriptor& pin : pins.View()) {
        ordered = ordered ||
                  (pin.key == wire.fromPin && pin.direction == PinDirection::Output && pin.ordered);
    }

    if (!ordered) {
        return Result<void>::Success();
    }

    if (auto collected = view.CollectEdgesFrom(graph, wire.fromNode, wire.fromPin, out);
        !collected) {
        return collected;
    }

    if (out.Size() < 2) {
        out.Clear();
        return Result<void>::Success();
    }

    for (GraphEdge& edge : out) {
        if (edge.toNode == wire.toNode && edge.toPin == wire.toPin) {
            edge = next;
        }
    }

    return Result<void>::Success();
}

// 연결선에 새 노드를 끼운 결과다.
enum class GraphWireInsert : uint8 {
    // 출력 끝을 받을 핀이 없다(더한 명령이 없다).
    None,
    // 출력 끝만 이었다(새 노드에 입력 끝과 맞는 출력이 없다 — 원래 연결은 그대로다).
    OutputOnly,
    // 두 끝 사이에 끼웠다.
    Between
};

// wire의 출력 끝을 새 노드에 잇고, 새 노드에서 입력 끝으로 잇는 명령을 out에 더한다(11.4.15절
// GD-V127·GD-V131). betweenOnly면 둘 다 이을 수 있을 때만 더한다.
Result<GraphWireInsert> InsertOnWire(const GraphReadView& view, const Graph& graph,
                                     const GraphEdge& wire, const GraphNode& node,
                                     const PinList& pins, bool betweenOnly, Allocator& scratch,
                                     GraphCommandList& out) noexcept {
    using Inserted = Result<GraphWireInsert>;
    const ConnectEnd from{PinRef{wire.fromNode, wire.fromPin}, PinDirection::Output};
    const ConnectEnd to{PinRef{wire.toNode, wire.toPin}, PinDirection::Input};
    auto front = FindWireEndCheck(view, graph, from, node, pins, scratch);
    if (!front) {
        return Inserted::Failure(front.Error());
    }

    auto back = FindWireEndCheck(view, graph, to, node, pins, scratch);
    if (!back) {
        return Inserted::Failure(back.Error());
    }

    if (!front.Value() || (betweenOnly && !back.Value())) {
        return Inserted::Success(GraphWireInsert::None);
    }

    const GraphEdge& head = front.Value()->edge;
    if (!back.Value()) {
        auto connected = out.Connect(graph.id, head);
        return connected ? Inserted::Success(GraphWireInsert::OutputOnly)
                         : Inserted::Failure(connected.Error());
    }

    const GraphEdge& tail = back.Value()->edge;
    Array<GraphEdge> order(scratch);
    if (auto collected = CollectSplitOrder(view, graph, wire, head, scratch, order); !collected) {
        return Inserted::Failure(collected.Error());
    }

    // 입력 핀의 간선을 바꾸는 판정이면 잇기가 원래 간선을 뺀다. 간선에 따라 핀이 달라지는 노드가
    // 끊긴 순간의 핀으로 판정받지 않는다. 바꾸는 잇기는 핀의 간선을 모두 빼므로, 다른 간선이 있으면
    // 끼울 간선만 먼저 끊는다.
    usize entering = 0;
    for (const GraphEdge& edge : view.EdgesInto(graph, wire.toNode)) {
        entering += edge.toPin == wire.toPin ? 1 : 0;
    }

    Result<void> built = Result<void>::Success();
    if (entering != 1 || !ReplacesInputEdge(back.Value()->verdict.action)) {
        built = out.Disconnect(graph.id, wire);
    }

    if (built) {
        built = out.Connect(graph.id, head);
    }

    if (built) {
        built = out.Connect(graph.id, tail);
    }

    if (built && !order.IsEmpty()) {
        built = out.ReorderEdges(graph.id, wire.fromNode, wire.fromPin, order.View());
    }

    return built ? Inserted::Success(GraphWireInsert::Between) : Inserted::Failure(built.Error());
}

// 새 노드를 query의 자리에 더하고, 종류가 함께 만들라고 적은 하위 그래프를 만들고(10.2절), 끈 핀에
// 잇는다. descriptor는 그 노드의 종류다.
Result<void> AddNewNode(const GraphMenuQuery& query, const Graph& graph, const GraphNode& node,
                        const NodeTypeDescriptor& descriptor, GraphIdSource& ids,
                        Allocator& scratch, GraphCommandList& out) noexcept {
    const GraphReadView& view = *query.view;
    const StringView displayName = descriptor.menu.displayName;
    NodeLayout layout(scratch);
    layout.node = node.id;
    layout.position = NewNodePosition(query);
    layout.collapsed = !descriptor.bodyExpanded;
    if (auto added = out.AddNode(query.graph, node, layout); !added) {
        return added;
    }

    if (auto owned = AppendOwnedGraphs(view, node.type, node.id, ids, out); !owned) {
        return owned;
    }

    if (query.fromPins.IsEmpty()) {
        return Result<void>::Success();
    }

    PinList pins(scratch);
    if (auto collected = view.CollectPins(graph, node, pins); !collected) {
        if (collected.Error() != ErrorCode::NotFound) {
            return collected;
        }

        // 핀 목록을 모르는 종류는 잇지 않고 노드만 더한다(mutator가 같은 핀 규칙으로 다시 본다).
        Log::Warning(LogNodeGraphTools,
                     "The new node '{Name}' is added without wires because its pins could not be "
                     "listed ({Error})",
                     displayName, ErrorCodeName(collected.Error()));
        return Result<void>::Success();
    }

    // 연결선에서 연 메뉴면 그 연결 사이에 끼운다.
    if (const Optional<GraphEdge> wire = FindJoiningEdge(view, graph, query.fromPins)) {
        auto inserted = InsertOnWire(view, graph, *wire, node, pins, false, scratch, out);
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (inserted.Value() != GraphWireInsert::Between) {
            Log::Info(LogNodeGraphTools,
                      "The new node '{Name}' does not fit between the ends of its wire; the wire "
                      "is kept",
                      displayName);
        }

        return Result<void>::Success();
    }

    Array<Name> used(scratch);
    for (usize index = 0; index < query.fromPins.Size(); ++index) {
        auto wired =
            AutowirePin(view, graph, query.fromPins[index], node, pins, scratch, used, out);
        if (!wired) {
            return Result<void>::Failure(wired.Error());
        }

        if (!wired.Value()) {
            Log::Info(
                LogNodeGraphTools,
                "The new node '{Name}' is added without a wire to dragged pin {Index}: no pin "
                "on it accepts the connection",
                displayName, index);
        }
    }

    return Result<void>::Success();
}

} // namespace

void SortGraphActions(Span<GraphActionEntry> entries) noexcept {
    algo::Sort(entries, [](const GraphActionEntry& left, const GraphActionEntry& right) noexcept {
        return CompareGraphActions(left, right) < 0;
    });
}

Result<void> CollectGraphActions(const GraphMenuQuery& query, Allocator& scratch,
                                 Array<GraphActionEntry>& out) noexcept {
    out.Clear();
    const Graph* graph = query.view != nullptr ? query.view->FindGraph(query.graph) : nullptr;
    if (graph == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const GraphReadView& view = *query.view;
    const NodeTypeRegistry& registry = view.Registry();
    const GraphDocument& document = view.Document();
    Array<const RegisteredNodeType*> types(scratch);
    if (auto listed = registry.ListNodeTypes(document.domain, true, types); !listed) {
        return listed;
    }

    const auto fail = [&out](ErrorCode error) noexcept {
        out.Clear();
        return Result<void>::Failure(error);
    };

    const auto dragged = FindDraggedPin(query, *graph, scratch);
    if (!dragged) {
        return Result<void>::Failure(dragged.Error());
    }

    const GraphSchema* schema = registry.FindSchema(document.domain);
    const Graph* context = FindContextGraph(document, *graph);
    const bool isOnWire = FindJoiningEdge(view, *graph, query.fromPins).HasValue();
    GraphActionProbeFailures failures;
    for (const RegisteredNodeType* type : types) {
        if (!IsMenuNodeType(registry, *type)) {
            continue;
        }

        const NodeTypeDescriptor& descriptor = type->descriptor;
        if (HasCapability(descriptor.capabilities, NodeCapabilities::SinglePerDocument) &&
            DocumentHasNodeType(document, descriptor.type)) {
            continue;
        }

        // 이 그래프에 둘 수 없는 종류다(10.2절).
        if (schema != nullptr && context != nullptr &&
            !schema->CanPlaceNode(*context, descriptor)) {
            continue;
        }

        if (!query.fromPins.IsEmpty()) {
            auto connects = ProbeNodeConnects(view, *graph, query.fromPins[0], *type,
                                              {.prepare = nullptr,
                                               .hostItem = {},
                                               .dragged = dragged.Value(),
                                               .isOnWire = isOnWire},
                                              scratch, failures);
            if (!connects) {
                return fail(connects.Error());
            }

            if (!connects.Value()) {
                continue;
            }
        }

        if (auto added = AddNodeTypeAction(descriptor, out); !added) {
            return fail(added.Error());
        }
    }

    if (failures.count != 0) {
        Log::Warning(LogNodeGraphTools,
                     "The node menu could not check {Count} node type(s) against the dragged pin "
                     "(first '{Name}', {Error}); they are left out of the menu",
                     failures.count, failures.firstType, ErrorCodeName(failures.firstError));
    }

    if (schema != nullptr) {
        GraphActionCollector collector(out);
        if (auto collected = schema->CollectMenuActions(query, collector); !collected) {
            return fail(collected.Error());
        }
    }

    SortGraphActions(out.View());
    return Result<void>::Success();
}

Result<void> CollectNodeTypeActions(const NodeTypeRegistry& registry, Name domain,
                                    Allocator& scratch, Array<GraphActionEntry>& out) noexcept {
    out.Clear();
    Array<const RegisteredNodeType*> types(scratch);
    if (auto listed = registry.ListNodeTypes(domain, true, types); !listed) {
        return listed;
    }

    for (const RegisteredNodeType* type : types) {
        if (!IsMenuNodeType(registry, *type)) {
            continue;
        }

        if (auto added = AddNodeTypeAction(type->descriptor, out); !added) {
            out.Clear();
            return added;
        }
    }

    SortGraphActions(out.View());
    return Result<void>::Success();
}

namespace {

// 노드를 채우지 못한 까닭이다. 도는 참조는 호스트가 DependencyFailed로 알린다.
Result<GraphActionBlock> BlockedByHost(ErrorCode error) noexcept {
    return error == ErrorCode::DependencyFailed
               ? Result<GraphActionBlock>::Success(GraphActionBlock::CircularDependency)
               : Result<GraphActionBlock>::Failure(error);
}

} // namespace

Result<GraphActionBlock> CheckGraphAction(const GraphMenuQuery& query,
                                          const GraphActionEntry& entry,
                                          Allocator& scratch) noexcept {
    const Graph* graph = query.view != nullptr ? query.view->FindGraph(query.graph) : nullptr;
    if (graph == nullptr) {
        return Result<GraphActionBlock>::Failure(ErrorCode::InvalidArgument);
    }

    if (entry.kind != GraphActionKind::NodeType) {
        return Result<GraphActionBlock>::Success(GraphActionBlock::None);
    }

    const GraphReadView& view = *query.view;
    const RegisteredNodeType* type =
        view.Registry().FindNodeType(view.Document().domain, entry.nodeType);
    if (type == nullptr) {
        return Result<GraphActionBlock>::Failure(ErrorCode::NotFound);
    }

    if (HasCapability(type->descriptor.capabilities, NodeCapabilities::SinglePerDocument) &&
        DocumentHasNodeType(view.Document(), entry.nodeType)) {
        return Result<GraphActionBlock>::Success(GraphActionBlock::AlreadyPlaced);
    }

    if (query.fromPins.IsEmpty()) {
        // 호스트 항목은 호스트가 채우지 못할 수 있다(읽지 못하는 함수 등). 놓기 전에 알린다.
        if (entry.hostItem == Guid{}) {
            return Result<GraphActionBlock>::Success(GraphActionBlock::None);
        }

        PropertyRecord properties(scratch);
        auto filled =
            WriteGraphNewNodeProperties(view, type->descriptor, nullptr, {}, scratch, properties);
        if (filled) {
            filled = PrepareNewNode(
                query.prepareNode,
                {.type = type->descriptor, .hostItem = entry.hostItem, .checking = true},
                properties);
        }

        return filled ? Result<GraphActionBlock>::Success(GraphActionBlock::None)
                      : BlockedByHost(filled.Error());
    }

    const auto dragged = FindDraggedPin(query, *graph, scratch);
    if (!dragged) {
        return Result<GraphActionBlock>::Failure(dragged.Error());
    }

    GraphActionProbeFailures failures;
    auto connects =
        ProbeNodeConnects(view, *graph, query.fromPins[0], *type,
                          {.prepare = query.prepareNode,
                           .hostItem = entry.hostItem,
                           .dragged = dragged.Value(),
                           .isOnWire = FindJoiningEdge(view, *graph, query.fromPins).HasValue()},
                          scratch, failures);
    if (!connects) {
        return Result<GraphActionBlock>::Failure(connects.Error());
    }

    if (!connects.Value() && failures.count != 0) {
        return BlockedByHost(failures.firstError);
    }

    return Result<GraphActionBlock>::Success(connects.Value() ? GraphActionBlock::None
                                                              : GraphActionBlock::NoConnection);
}

Result<void> BuildGraphActionCommands(const GraphMenuQuery& query, const GraphActionEntry& entry,
                                      GraphIdSource& ids, Allocator& scratch,
                                      GraphCommandList& out) noexcept {
    const Graph* graph = query.view != nullptr ? query.view->FindGraph(query.graph) : nullptr;
    if (graph == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const GraphReadView& view = *query.view;
    const NodeTypeRegistry& registry = view.Registry();
    const GraphDocument& document = view.Document();
    if (entry.kind == GraphActionKind::Domain) {
        const GraphSchema* schema = registry.FindSchema(document.domain);
        if (schema == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        return schema->BuildMenuActionCommands(query, entry.domainAction, ids, out);
    }

    if (entry.kind != GraphActionKind::NodeType) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const RegisteredNodeType* type = registry.FindNodeType(document.domain, entry.nodeType);
    if (type == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto id = ids.Next();
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    GraphNode node(scratch);
    node.id = id.Value();
    node.type = type->descriptor.type;
    node.typeSchemaVersion = type->descriptor.schemaVersion;
    const auto dragged = FindDraggedPin(query, *graph, scratch);
    if (!dragged) {
        return Result<void>::Failure(dragged.Error());
    }

    if (auto filled = WriteGraphNewNodeProperties(view, type->descriptor, &ids, dragged.Value(),
                                                  scratch, node.properties);
        !filled) {
        return filled;
    }

    if (auto prepared =
            PrepareNewNode(query.prepareNode,
                           {.type = type->descriptor, .hostItem = entry.hostItem}, node.properties);
        !prepared) {
        return prepared;
    }

    return AddNewNode(query, *graph, node, type->descriptor, ids, scratch, out);
}

const NodeLayout* FindNodeLayout(const GraphDocumentLayout& layout, Guid graph,
                                 Guid node) noexcept {
    for (const GraphLayout& each : layout.graphs) {
        for (usize at = 0; each.graph == graph && at < each.nodes.Size(); ++at) {
            if (each.nodes[at].node == node) {
                return &each.nodes[at];
            }
        }
    }

    return nullptr;
}

Result<Guid> BuildPlaceNodeCommands(const GraphMenuQuery& query, Name type,
                                    Span<const uint8> properties, GraphIdSource& ids,
                                    Allocator& scratch, GraphCommandList& out) noexcept {
    const Graph* graph = query.view != nullptr ? query.view->FindGraph(query.graph) : nullptr;
    if (graph == nullptr) {
        return Result<Guid>::Failure(ErrorCode::InvalidArgument);
    }

    const RegisteredNodeType* registered =
        query.view->Registry().FindNodeType(query.view->Document().domain, type);
    if (registered == nullptr) {
        return Result<Guid>::Failure(ErrorCode::NotFound);
    }

    auto id = ids.Next();
    if (!id) {
        return id;
    }

    GraphNode node(scratch);
    node.id = id.Value();
    node.type = registered->descriptor.type;
    node.typeSchemaVersion = registered->descriptor.schemaVersion;
    if (auto copied = node.properties.bytes.TryAppend(properties); !copied) {
        return Result<Guid>::Failure(copied.Error());
    }

    auto added = AddNewNode(query, *graph, node, registered->descriptor, ids, scratch, out);
    return added ? Result<Guid>::Success(id.Value()) : Result<Guid>::Failure(added.Error());
}

Result<Guid> BuildInsertRerouteCommands(const GraphReadView& view, Guid graph,
                                        const GraphEdge& edge, Vec2 position, GraphIdSource& ids,
                                        Allocator& scratch, GraphCommandList& out) noexcept {
    const Graph* found = view.FindGraph(graph);
    const GraphMenuPin ends[] = {
        {PinRef{edge.fromNode, edge.fromPin}, PinDirection::Output},
        {PinRef{edge.toNode, edge.toPin}, PinDirection::Input},
    };
    const Optional<GraphEdge> wire =
        found != nullptr ? FindJoiningEdge(view, *found, ends) : Optional<GraphEdge>();
    const NodeTypeRegistry& registry = view.Registry();
    const RegisteredNodeType* type =
        registry.FindNodeType(view.Document().domain, registry.RerouteType());
    if (!wire || type == nullptr) {
        return Result<Guid>::Failure(ErrorCode::NotFound);
    }

    auto id = ids.Next();
    if (!id) {
        return id;
    }

    GraphNode node(scratch);
    node.id = id.Value();
    node.type = type->descriptor.type;
    node.typeSchemaVersion = type->descriptor.schemaVersion;
    NodeLayout layout(scratch);
    layout.node = node.id;
    layout.position = position;
    PinList pins(scratch);
    if (auto collected = view.CollectPins(*found, node, pins); !collected) {
        return Result<Guid>::Failure(collected.Error());
    }

    if (auto added = out.AddNode(graph, node, layout); !added) {
        return Result<Guid>::Failure(added.Error());
    }

    auto inserted = InsertOnWire(view, *found, *wire, node, pins, true, scratch, out);
    if (!inserted) {
        return Result<Guid>::Failure(inserted.Error());
    }

    return inserted.Value() == GraphWireInsert::Between
               ? Result<Guid>::Success(id.Value())
               : Result<Guid>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::nodegraph
