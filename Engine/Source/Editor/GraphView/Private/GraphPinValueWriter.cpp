#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphPinValueWriter.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {

namespace {

// kind별 transaction 제목이다(UE 문구 그대로 — GD-V55, 정수도 Number 경로).
Text WriterTitle(nodegraph::GraphPinValueKind kind) noexcept {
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

GraphPinValueCommit WriterRejected(Text reason = Text()) noexcept {
    GraphPinValueCommit result;
    result.accepted = false;
    result.reason = static_cast<Text&&>(reason);
    return result;
}

} // namespace

bool GraphPinValueWriter::AddFollowUp(const GraphPinValuePlace& place,
                                      const nodegraph::GraphNode& node,
                                      const nodegraph::GraphPinValue* value,
                                      nodegraph::GraphCommandList& out) const noexcept {
    if (!followUp_.IsBound()) {
        return true;
    }

    const Result<void> added = followUp_.Execute(place, node, value, out);
    if (!added) {
        Log::Warning(LogGraphView,
                     "The changes that follow a pin value of graph node {Node} could not be made "
                     "({Error})",
                     place.node, ErrorCodeName(added.Error()));
    }

    return added.IsOk();
}

GraphPinValueCommit GraphPinValueWriter::Build(const SharedPtr<GraphViewModel>& model,
                                               const GraphPinValuePlace& place,
                                               const nodegraph::GraphPinValue& value,
                                               nodegraph::GraphCommandList& list) noexcept {
    const Guid node = place.node;
    auto read = model->Read();
    if (!read) {
        Log::Warning(LogGraphView,
                     "The graph could not be read for the pin value of node {Node} ({Error})", node,
                     ErrorCodeName(read.Error()));
        return WriterRejected();
    }

    const GraphViewRead& state = read.Value();
    const nodegraph::GraphDocument& document = state.Document();
    const nodegraph::GraphReadView view = state.View();
    const nodegraph::Graph* graph = view.FindGraph(place.graph);
    const nodegraph::GraphNode* target = graph != nullptr ? view.FindNode(*graph, node) : nullptr;
    const nodegraph::GraphSchema* schema = state.Registry().FindSchema(document.domain);
    if (target == nullptr || schema == nullptr) {
        Log::Warning(LogGraphView, "Graph node {Node} is gone or has no schema for a pin value",
                     node);
        return WriterRejected();
    }

    nodegraph::PinList pins(allocator_);
    if (auto collected = view.CollectPins(*graph, *target, pins); !collected) {
        Log::Warning(LogGraphView,
                     "Graph node {Node} pins could not be computed for a pin value ({Error})", node,
                     ErrorCodeName(collected.Error()));
        return WriterRejected();
    }

    const nodegraph::PinDescriptor* descriptor = pins.Find(place.pin);
    if (descriptor == nullptr || descriptor->direction != nodegraph::PinDirection::Input ||
        descriptor->valuePolicy != nodegraph::PinValuePolicy::Editable) {
        Log::Warning(LogGraphView, "Graph node {Node} has no editable input pin for this value",
                     node);
        return WriterRejected();
    }

    nodegraph::GraphPinValueQuery query;
    query.view = &view;
    query.graph = place.graph;
    query.node = target;
    query.pin = place.pin;
    query.descriptor = descriptor;
    query.type = descriptor->type;
    query.allocator = &allocator_;
    nodegraph::GraphPinValueInfo info;
    if (auto described = schema->DescribePinValue(query, info); !described) {
        Log::Warning(LogGraphView, "Graph node {Node} pin value could not be described ({Error})",
                     node, ErrorCodeName(described.Error()));
        return WriterRejected();
    }

    nodegraph::GraphPinValueReject reject;
    auto built = nodegraph::BuildPinValueCommands(*schema, query, info, value, list, reject);
    if (built) {
        return list.Size() == 0 || AddFollowUp(place, *target, &value, list) ? GraphPinValueCommit{}
                                                                             : WriterRejected();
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
        return WriterRejected(static_cast<Text&&>(reason));
    }

    Log::Warning(LogGraphView, "Graph node {Node} pin value commands could not be built ({Error})",
                 node, ErrorCodeName(built.Error()));
    return WriterRejected();
}

GraphPinValueCommit GraphPinValueWriter::Commit(const SharedPtr<GraphViewModel>& target,
                                                const GraphPinValuePlace& place,
                                                const nodegraph::GraphPinValue& value) noexcept {
    // Execute가 주인의 모델을 바꿀 수 있어 지역으로 쥔다.
    const SharedPtr<GraphViewModel> model = target;
    if (model.Get() == nullptr || model->IsReadOnly()) {
        Log::Warning(LogGraphView, "Graph node {Node} has no editable model for a pin value",
                     place.node);
        return WriterRejected();
    }

    nodegraph::GraphCommandList list(allocator_);
    GraphPinValueCommit built = Build(model, place, value, list);
    if (!built.accepted || list.Size() == 0) {
        // 같은 값이면 명령이 없다(GD-V51 — UE도 값이 바뀔 때만 transaction).
        return built;
    }

    const GraphEditResult done = model->Execute(list, WriterTitle(value.kind));
    if (!done.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "Graph node {Node} pin value could not be changed ({Error}, issue {Issue})",
                     place.node, ErrorCodeName(done.error), static_cast<uint32>(done.issue));
        return WriterRejected();
    }

    return GraphPinValueCommit{};
}

bool GraphPinValueWriter::Begin(const SharedPtr<GraphViewModel>& target, Guid node,
                                nodegraph::GraphPinValueKind kind) noexcept {
    const SharedPtr<GraphViewModel> model = target;
    if (model.Get() == nullptr || model->IsReadOnly() || open_.Get() != nullptr) {
        Log::Warning(LogGraphView, "Graph node {Node} pin value bracket could not open", node);
        return false;
    }

    const GraphEditResult opened = model->BeginInteraction(WriterTitle(kind), owner_);
    if (!opened.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "Graph node {Node} pin value bracket could not open ({Error}, issue {Issue})",
                     node, ErrorCodeName(opened.error), static_cast<uint32>(opened.issue));
        return false;
    }

    open_ = model;
    return true;
}

GraphPinValueCommit GraphPinValueWriter::Update(const SharedPtr<GraphViewModel>& target,
                                                const GraphPinValuePlace& place,
                                                const nodegraph::GraphPinValue& value) noexcept {
    const Guid node = place.node;
    if (open_.Get() != nullptr && open_.Get() == target.Get() &&
        open_->InteractionOwner() != owner_) {
        // 바깥(셸·다른 편집)이 bracket을 닫았다 — 이 변경부터 새 bracket을 연다.
        Log::Info(LogGraphView,
                  "Graph node {Node} pin value bracket was closed outside the canvas; a new one "
                  "opens",
                  node);
        open_ = {};
        if (!Begin(target, node, value.kind)) {
            return WriterRejected();
        }
    }

    const SharedPtr<GraphViewModel> model = open_;
    if (model.Get() == nullptr || model.Get() != target.Get()) {
        Log::Warning(LogGraphView, "Graph node {Node} pin value bracket is not open", node);
        return WriterRejected();
    }

    nodegraph::GraphCommandList list(allocator_);
    GraphPinValueCommit built = Build(model, place, value, list);
    if (!built.accepted || list.Size() == 0) {
        return built;
    }

    const GraphEditResult updated = model->UpdateInteraction(owner_, list);
    if (!updated.IsSuccess()) {
        Log::Warning(
            LogGraphView,
            "Graph node {Node} pin value bracket could not update ({Error}, issue {Issue})", node,
            ErrorCodeName(updated.error), static_cast<uint32>(updated.issue));
        return WriterRejected();
    }

    return GraphPinValueCommit{};
}

void GraphPinValueWriter::End(bool commit) noexcept {
    const SharedPtr<GraphViewModel> model = static_cast<SharedPtr<GraphViewModel>&&>(open_);
    open_ = {};
    if (model.Get() == nullptr) {
        return;
    }

    // 밖에서 닫힌 bracket(셸 취소)은 다시 닫지 않는다.
    if (model->InteractionOwner() != owner_) {
        return;
    }

    if (commit) {
        const GraphEditResult done = model->CommitInteraction(owner_);
        if (done.IsSuccess()) {
            return;
        }

        Log::Warning(LogGraphView,
                     "A graph pin value bracket could not be committed ({Error}, issue {Issue})",
                     ErrorCodeName(done.error), static_cast<uint32>(done.issue));
    }

    // 확정 실패도 열린 채 두지 않는다(되돌림).
    const GraphEditResult cancelled = model->CancelInteraction(owner_);
    if (!cancelled.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph pin value bracket could not be cancelled ({Error}, issue {Issue})",
                     ErrorCodeName(cancelled.error), static_cast<uint32>(cancelled.issue));
    }
}

bool GraphPinValueWriter::Reset(const SharedPtr<GraphViewModel>& target,
                                const GraphPinValuePlace& place) noexcept {
    const SharedPtr<GraphViewModel> model = target;
    if (model.Get() == nullptr || model->IsReadOnly()) {
        return false;
    }

    nodegraph::GraphCommandList list(allocator_);
    {
        auto read = model->Read();
        if (!read) {
            Log::Warning(LogGraphView,
                         "The graph could not be read for the pin value of node {Node} ({Error})",
                         place.node, ErrorCodeName(read.Error()));
            return false;
        }

        const nodegraph::GraphReadView view = read.Value().View();
        const nodegraph::Graph* graph = view.FindGraph(place.graph);
        const nodegraph::GraphNode* node =
            graph != nullptr ? view.FindNode(*graph, place.node) : nullptr;
        if (node == nullptr || nodegraph::FindInputDefault(*node, place.pin) == nullptr) {
            return false;
        }

        if (auto added = list.ResetInputDefault(place.graph, place.node, place.pin); !added) {
            Log::Warning(LogGraphView, "Graph node {Node} pin value could not be reset ({Error})",
                         place.node, ErrorCodeName(added.Error()));
            return false;
        }

        if (!AddFollowUp(place, *node, nullptr, list)) {
            return false;
        }
    }

    const GraphEditResult done = model->Execute(list, ResetTitle());
    if (!done.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "Graph node {Node} pin value could not be reset ({Error}, issue {Issue})",
                     place.node, ErrorCodeName(done.error), static_cast<uint32>(done.issue));
    }

    return done.IsSuccess();
}

Text GraphPinValueWriter::ResetTitle() noexcept {
    return Text(Loc("GraphView.ContextMenu.ResetPinValueTitle", "Reset Pin Value"));
}

} // namespace rocks::editor
