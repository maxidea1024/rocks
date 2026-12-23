#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeContent.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <UiFramework/Application/Application.h>

// 캔버스의 핀 값 반영이다(Docs/Design/NodeGraph 11.4.7절 NG5e2 GD-V55 — UE SGraphPinNum
// OnValueCommitted의 "Change … Pin Value" transaction): 노드 안 값 편집기가 보낸 값을 도메인
// schema로 명령(BuildPinValueCommands)으로 만들어 Execute 하나로 보내고, 색은 실시간 bracket 하나로
// 묶는다.
namespace rocks::editor {

namespace {

// kind별 transaction 제목이다(UE 문구 그대로 — GD-V55, 정수도 Number 경로).
Text PinValueTitle(nodegraph::GraphPinValueKind kind) noexcept {
    switch (kind) {
    case nodegraph::GraphPinValueKind::Float:
    case nodegraph::GraphPinValueKind::Integer:
        return Text(Loc("GraphView.PinValue.ChangeNumber", "Change Number Pin Value"));
    case nodegraph::GraphPinValueKind::Vector2:
    case nodegraph::GraphPinValueKind::Vector3:
        return Text(Loc("GraphView.PinValue.ChangeVector", "Change Vector Pin Value"));
    case nodegraph::GraphPinValueKind::Vector4:
        return Text(Loc("GraphView.PinValue.ChangeVector4", "Change Vector4 Pin Value"));
    case nodegraph::GraphPinValueKind::Color:
        return Text(Loc("GraphView.PinValue.ChangeColor", "Change Color Pin Value"));
    case nodegraph::GraphPinValueKind::Bool:
        return Text(Loc("GraphView.PinValue.ChangeBool", "Change Bool Pin Value"));
    case nodegraph::GraphPinValueKind::Enum:
        return Text(Loc("GraphView.PinValue.ChangeEnum", "Change Enum Pin Value"));
    case nodegraph::GraphPinValueKind::Text:
        return Text(Loc("GraphView.PinValue.ChangeString", "Change String Pin Value"));
    case nodegraph::GraphPinValueKind::Asset:
        return Text(Loc("GraphView.PinValue.ChangeAsset", "Change Asset Pin Value"));
    case nodegraph::GraphPinValueKind::None:
        break;
    }

    return Text(Loc("GraphView.PinValue.Change", "Change Pin Value"));
}

const nodegraph::Graph* PinValueFindGraph(const nodegraph::GraphDocument& document,
                                          Guid id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        if (graph.id == id) {
            return &graph;
        }
    }

    return nullptr;
}

const nodegraph::GraphNode* PinValueFindNode(const nodegraph::Graph& graph, Guid id) noexcept {
    for (const nodegraph::GraphNode& node : graph.nodes) {
        if (node.id == id) {
            return &node;
        }
    }

    return nullptr;
}

GraphPinValueCommit PinValueRejected(Text reason = Text()) noexcept {
    GraphPinValueCommit result;
    result.accepted = false;
    result.reason = static_cast<Text&&>(reason);
    return result;
}

} // namespace

GraphPinValueCommit GraphCanvas::BuildPinValueList(const SharedPtr<GraphViewModel>& model,
                                                   Guid node, Name pin,
                                                   const nodegraph::GraphPinValue& value,
                                                   nodegraph::GraphCommandList& list) noexcept {
    auto read = model->Read();
    if (!read) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not read its model for a pin value ({Error})",
                     ErrorCodeName(read.Error()));
        return PinValueRejected();
    }

    const GraphViewRead& state = read.Value();
    const nodegraph::GraphDocument& document = state.Document();
    const nodegraph::Graph* graph = PinValueFindGraph(document, graph_);
    const nodegraph::GraphNode* target =
        graph != nullptr ? PinValueFindNode(*graph, node) : nullptr;
    const nodegraph::GraphSchema* schema = state.Registry().FindSchema(document.domain);
    if (target == nullptr || schema == nullptr) {
        Log::Warning(LogGraphView, "Graph node {Node} is gone or has no schema for a pin value",
                     node);
        return PinValueRejected();
    }

    const nodegraph::GraphReadView view = state.View();
    nodegraph::PinList pins(allocator_);
    if (auto collected = view.CollectPins(*graph, *target, pins); !collected) {
        Log::Warning(LogGraphView,
                     "Graph node {Node} pins could not be computed for a pin value ({Error})", node,
                     ErrorCodeName(collected.Error()));
        return PinValueRejected();
    }

    const nodegraph::PinDescriptor* descriptor = pins.Find(pin);
    if (descriptor == nullptr || descriptor->direction != nodegraph::PinDirection::Input ||
        descriptor->valuePolicy != nodegraph::PinValuePolicy::Editable) {
        Log::Warning(LogGraphView, "Graph node {Node} has no editable input pin for this value",
                     node);
        return PinValueRejected();
    }

    nodegraph::GraphPinValueQuery query;
    query.view = &view;
    query.graph = graph_;
    query.node = target;
    query.pin = pin;
    query.descriptor = descriptor;
    query.type = descriptor->type;
    query.allocator = &allocator_;
    nodegraph::GraphPinValueInfo info;
    if (auto described = schema->DescribePinValue(query, info); !described) {
        Log::Warning(LogGraphView, "Graph node {Node} pin value could not be described ({Error})",
                     node, ErrorCodeName(described.Error()));
        return PinValueRejected();
    }

    nodegraph::GraphPinValueReject reject;
    auto built = nodegraph::BuildPinValueCommands(*schema, query, info, value, list, reject);
    if (built) {
        return GraphPinValueCommit{};
    }

    if (reject.nonFinite || reject.reasonCode != 0) {
        // Encode 거부는 사용자 입력 문제다(Info와 편집기 사유 — GD-V55).
        const StringView domainReason = schema->PinValueRejectMessage(reject.reasonCode);
        Text reason =
            reject.nonFinite
                ? Text(Loc("GraphView.PinValue.NonFinite", "The value must be a finite number"))
            : !domainReason.IsEmpty()
                ? Text::FromValue(domainReason)
                : Text(Loc("GraphView.PinValue.Rejected", "The graph schema rejected this value"));
        Log::Info(LogGraphView, "Graph node {Node} pin value was rejected (reason {Reason})", node,
                  reject.reasonCode);
        return PinValueRejected(static_cast<Text&&>(reason));
    }

    Log::Warning(LogGraphView, "Graph node {Node} pin value commands could not be built ({Error})",
                 node, ErrorCodeName(built.Error()));
    return PinValueRejected();
}

GraphPinValueCommit GraphCanvas::CommitPinValue(Guid node, Name pin,
                                                const nodegraph::GraphPinValue& value) noexcept {
    // Execute가 캔버스 모델을 바꿀 수 있어 지역으로 쥔다.
    const SharedPtr<GraphViewModel> model = model_;
    if (model.Get() == nullptr || model->IsReadOnly()) {
        Log::Warning(LogGraphView, "A graph canvas has no editable model for a pin value");
        return PinValueRejected();
    }

    nodegraph::GraphCommandList list(allocator_);
    GraphPinValueCommit built = BuildPinValueList(model, node, pin, value, list);
    if (!built.accepted || list.Size() == 0) {
        // 같은 값이면 명령이 없다(GD-V51 — UE도 값이 바뀔 때만 transaction).
        return built;
    }

    const GraphEditResult done = model->Execute(list, PinValueTitle(value.kind));
    if (!done.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not change a pin value ({Error}, issue {Issue})",
                     ErrorCodeName(done.error), static_cast<uint32>(done.issue));
        return PinValueRejected();
    }

    return GraphPinValueCommit{};
}

bool GraphCanvas::BeginPinValueInteraction(Guid node, Name pin,
                                           nodegraph::GraphPinValueKind kind) noexcept {
    static_cast<void>(pin);
    const SharedPtr<GraphViewModel> model = model_;
    if (model.Get() == nullptr || model->IsReadOnly() || pinValueModel_.Get() != nullptr) {
        Log::Warning(LogGraphView, "Graph node {Node} pin value bracket could not open", node);
        return false;
    }

    const GraphEditResult opened = model->BeginInteraction(PinValueTitle(kind), this);
    if (!opened.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "Graph node {Node} pin value bracket could not open ({Error}, issue {Issue})",
                     node, ErrorCodeName(opened.error), static_cast<uint32>(opened.issue));
        return false;
    }

    pinValueModel_ = model;
    return true;
}

GraphPinValueCommit
GraphCanvas::UpdatePinValueInteraction(Guid node, Name pin,
                                       const nodegraph::GraphPinValue& value) noexcept {
    if (pinValueModel_.Get() != nullptr && pinValueModel_.Get() == model_.Get() &&
        pinValueModel_->InteractionOwner() != this) {
        // 바깥(셸·다른 편집)이 bracket을 닫았다 — 이 변경부터 새 bracket을 연다.
        Log::Info(LogGraphView,
                  "Graph node {Node} pin value bracket was closed outside the canvas; a new one "
                  "opens",
                  node);
        pinValueModel_ = {};
        if (!BeginPinValueInteraction(node, pin, value.kind)) {
            return PinValueRejected();
        }
    }

    const SharedPtr<GraphViewModel> model = pinValueModel_;
    if (model.Get() == nullptr || model.Get() != model_.Get()) {
        Log::Warning(LogGraphView, "Graph node {Node} pin value bracket is not open", node);
        return PinValueRejected();
    }

    nodegraph::GraphCommandList list(allocator_);
    GraphPinValueCommit built = BuildPinValueList(model, node, pin, value, list);
    if (!built.accepted || list.Size() == 0) {
        return built;
    }

    const GraphEditResult updated = model->UpdateInteraction(this, list);
    if (!updated.IsSuccess()) {
        Log::Warning(
            LogGraphView,
            "Graph node {Node} pin value bracket could not update ({Error}, issue {Issue})", node,
            ErrorCodeName(updated.error), static_cast<uint32>(updated.issue));
        return PinValueRejected();
    }

    return GraphPinValueCommit{};
}

void GraphCanvas::EndPinValueInteraction(bool commit) noexcept {
    const SharedPtr<GraphViewModel> model =
        static_cast<SharedPtr<GraphViewModel>&&>(pinValueModel_);
    pinValueModel_ = {};
    if (model.Get() == nullptr) {
        return;
    }

    // 밖에서 닫힌 bracket(셸 취소)은 다시 닫지 않는다.
    if (model->InteractionOwner() != this) {
        return;
    }

    if (commit) {
        const GraphEditResult done = model->CommitInteraction(this);
        if (done.IsSuccess()) {
            return;
        }

        Log::Warning(LogGraphView,
                     "A graph canvas could not commit a pin value bracket ({Error}, issue {Issue})",
                     ErrorCodeName(done.error), static_cast<uint32>(done.issue));
    }

    // 확정 실패도 열린 채 두지 않는다(되돌림).
    const GraphEditResult cancelled = model->CancelInteraction(this);
    if (!cancelled.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not cancel a pin value bracket ({Error}, issue {Issue})",
                     ErrorCodeName(cancelled.error), static_cast<uint32>(cancelled.issue));
    }
}

bool GraphCanvas::ReturnPinValueFocus(uint32 user) noexcept {
    ui::Application* app = ui::Application::Find(*this);
    if (app == nullptr) {
        Log::Warning(LogGraphView,
                     "A graph canvas outside an application cannot take the key focus");
        return false;
    }

    if (auto focused = app->SetFocus(user, *this); !focused) {
        Log::Warning(LogGraphView, "A graph canvas could not take back the key focus ({Error})",
                     ErrorCodeName(focused.Error()));
        return false;
    }

    return true;
}

void GraphCanvas::SetAssetFieldFactory(GraphAssetFieldFactory&& factory) noexcept {
    assetFieldFactory_ = Move(factory);
}

Result<GraphAssetField> GraphCanvas::MakeAssetField(GraphAssetFieldArgs&& args) noexcept {
    return assetFieldFactory_.IsBound() ? assetFieldFactory_.Execute(Move(args))
                                        : Result<GraphAssetField>::Success({});
}

void GraphCanvas::LogPinValueIssues(const GraphNodeContent& content) noexcept {
    for (const GraphNodePinContent& pin : content.inputs) {
        if (pin.value.error == ErrorCode::None) {
            continue;
        }

        Array<Name>* pins = loggedPinValues_.Find(content.node);
        if (pins == nullptr) {
            if (auto inserted =
                    loggedPinValues_.Insert(Guid(content.node), Array<Name>(allocator_));
                inserted) {
                pins = loggedPinValues_.Find(content.node);
            }
        }

        if (pins != nullptr) {
            bool logged = false;
            for (const Name& seen : *pins) {
                logged = logged || seen == pin.key;
            }

            if (logged) {
                continue;
            }

            (void)pins->TryPushBack(pin.key);
        }

        // 서술 실패(편집기 없음)와 저장 값 해석 실패(망가진 값 "---")는 문구가 다르다.
        if (pin.value.corrupt) {
            Log::Warning(LogGraphView, "Graph node {Node} pin value could not be read ({Error})",
                         content.node, ErrorCodeName(pin.value.error));
        } else {
            Log::Warning(LogGraphView,
                         "Graph node {Node} pin value could not be described ({Error})",
                         content.node, ErrorCodeName(pin.value.error));
        }
    }
}

} // namespace rocks::editor
