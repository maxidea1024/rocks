#include "GraphNodeDirty.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <NodeGraph/GraphOwnership.h>

// 하위 그래프 안의 진단을 주인 노드에 표시한다(Docs/Design/NodeGraph 11.4.20절 GD-V159).
namespace rocks::editor {

namespace graph_canvas_nested_issues {

nodegraph::GraphDiagnosticSeverity Worse(nodegraph::GraphDiagnosticSeverity left,
                                         nodegraph::GraphDiagnosticSeverity right) noexcept {
    return left < right ? right : left;
}

} // namespace graph_canvas_nested_issues

using namespace graph_canvas_nested_issues;

void GraphCanvas::RequestNestedIssueSync() noexcept {
    nestedIssuesPending_ = true;
    InvalidateArrangement();
}

Result<void> GraphCanvas::CollectNestedIssues(const nodegraph::GraphDocument& document,
                                              HashMap<Guid, NestedIssues>& out) const noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        if (graph.ownerNode == Guid{}) {
            continue;
        }

        NestedIssues inside;
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (const DiagnosticMark* mark = diagnostics_.Find(node.id); mark != nullptr) {
                inside.count += mark->count;
                inside.severity = Worse(inside.severity, mark->severity);
            }
        }

        if (inside.count == 0) {
            continue;
        }

        // 주인 노드와 그 위의 주인 노드마다 더한다. 그래프 수보다 깊을 수는 없다.
        const nodegraph::Graph* current = &graph;
        for (usize depth = 0; depth < document.graphs.Size() && current != nullptr &&
                              !(current->ownerNode == Guid{});
             ++depth) {
            auto entry = out.FindOrAdd(Guid(current->ownerNode), NestedIssues{});
            if (!entry) {
                return Result<void>::Failure(entry.Error());
            }

            NestedIssues& owner = *entry.Value().value;
            owner.count += inside.count;
            owner.severity = Worse(owner.severity, inside.severity);
            current = nodegraph::FindOwnerGraph(document, *current);
        }
    }

    return Result<void>::Success();
}

void GraphCanvas::SyncNestedIssues() noexcept {
    if (!nestedIssuesPending_ || model_.Get() == nullptr) {
        return;
    }

    HashMap<Guid, NestedIssues> next(allocator_);
    if (!diagnostics_.IsEmpty()) {
        auto read = model_->Read();
        if (!read) {
            // 닫혔거나 읽지 못하는 모델에는 표시할 노드도 없다. 다시 읽을 수 있으면 센다.
            return;
        }

        if (auto collected = CollectNestedIssues(read.Value().Document(), next); !collected) {
            // 앞의 표시를 둔 채 다음 배치에서 다시 센다.
            Log::Warning(LogGraphView,
                         "A graph canvas could not count the problems inside its nodes ({Error})",
                         ErrorCodeName(collected.Error()));
            return;
        }
    }

    nestedIssuesPending_ = false;
    nestedIssues_.ForEach([&](const Guid& node, NestedIssues&) noexcept {
        if (next.Find(node) == nullptr) {
            MarkNodeDirty(node, GraphNodeDirtyFill);
        }
    });
    next.ForEach([&](const Guid& node, NestedIssues& issues) noexcept {
        const NestedIssues* before = nestedIssues_.Find(node);
        if (before == nullptr || before->count != issues.count ||
            before->severity != issues.severity) {
            MarkNodeDirty(node, GraphNodeDirtyFill);
        }
    });
    nestedIssues_ = Move(next);
}

} // namespace rocks::editor
