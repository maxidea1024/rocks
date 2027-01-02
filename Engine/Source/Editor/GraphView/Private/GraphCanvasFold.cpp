#include "GraphEditorCommandText.h"
#include "GraphGestureRules.h"
#include "GraphLayoutLookup.h"
#include "GraphViewLog.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <GraphView/GraphCanvas.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphFold.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>

// 고른 노드를 하위 그래프 하나로 접고, 접힌 노드를 편다(Docs/Design/NodeGraph 11.4.27절).

namespace rocks::editor {

namespace {

GraphEditResult FoldFailure(ErrorCode error) noexcept {
    GraphEditResult result;
    result.status = CommandStatus::Failed;
    result.error = error;
    return result;
}

void LogFoldResult(StringView action, const GraphEditResult& result) noexcept {
    if (!result.IsSuccess() && result.status != CommandStatus::Rejected) {
        Log::Warning(LogGraphView, "A graph canvas could not {Action} ({Error}, issue {Issue})",
                     action, ErrorCodeName(result.error), static_cast<uint32>(result.issue));
    }
}

// 접을 노드와 그 자리다.
struct FoldNode {
    Guid id;
    Vec2 position{};
};

} // namespace

Result<void> GraphCanvas::CollectCollapsible(const GraphViewRead& read,
                                             Array<Guid>& out) const noexcept {
    const nodegraph::GraphReadView view = read.View();
    const nodegraph::Graph* const graph = view.FindGraph(graph_);
    if (graph == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    HashMap<Guid, const nodegraph::NodeLayout*> layouts(allocator_);
    if (auto built = BuildNodeLayoutLookup(read.Layout(), graph_, layouts); !built) {
        return built;
    }

    Array<FoldNode> nodes(allocator_);
    for (const nodegraph::GraphNode& node : graph->nodes) {
        if (!selection_.Contains(node.id) || !nodegraph::CanCollapseGraphNode(view, *graph, node)) {
            continue;
        }

        const nodegraph::NodeLayout* const* const layout = layouts.Find(node.id);
        if (auto pushed = nodes.TryPushBack(
                {.id = node.id, .position = layout != nullptr ? (*layout)->position : Vec2{}});
            !pushed) {
            return pushed;
        }
    }

    // 경계 핀의 차례가 된다. 고른 차례와 무관하다.
    algo::Sort(nodes.View(), [](const FoldNode& left, const FoldNode& right) noexcept {
        if (left.position.y != right.position.y) {
            return left.position.y < right.position.y;
        }

        return left.position.x != right.position.x ? left.position.x > right.position.x
                                                   : nodegraph::CompareGuid(left.id, right.id) < 0;
    });
    for (const FoldNode& node : nodes) {
        if (auto pushed = out.TryPushBack(node.id); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphCanvas::CollectCollapsed(Array<Guid>& out) const noexcept {
    const auto read = model_->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* const graph = view.FindGraph(graph_);
    for (usize index = 0; graph != nullptr && index < graph->nodes.Size(); ++index) {
        const nodegraph::GraphNode& node = graph->nodes[index];
        if (!selection_.Contains(node.id) || !view.Registry().IsCollapsed(node.type)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(Guid(node.id)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool GraphCanvas::CanCollapseSelection() const noexcept {
    if (!EditIdle()) {
        return false;
    }

    const auto read = model_->Read();
    if (!read) {
        return false;
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* const graph = view.FindGraph(graph_);
    if (graph == nullptr) {
        return false;
    }

    if (!commentSelection_.IsEmpty()) {
        return true;
    }

    for (const nodegraph::GraphNode& node : graph->nodes) {
        if (selection_.Contains(node.id) && nodegraph::CanCollapseGraphNode(view, *graph, node)) {
            return true;
        }
    }

    return false;
}

bool GraphCanvas::CanExpandSelection() const noexcept {
    if (!EditIdle()) {
        return false;
    }

    Array<Guid> collapsed(allocator_);
    return CollectCollapsed(collapsed).IsOk() && !collapsed.IsEmpty();
}

GraphEditResult GraphCanvas::CollapseSelection() noexcept {
    if (const Optional<GraphEditResult> refused = ArrangeGate("collapse nodes")) {
        return *refused;
    }

    nodegraph::GraphIdSource* const ids = model_->Ids();
    if (ids == nullptr) {
        return FoldFailure(ErrorCode::NotReady);
    }

    nodegraph::GraphCommandList list(allocator_);
    nodegraph::GraphCollapseResult made;
    {
        auto read = model_->Read();
        if (!read) {
            return FoldFailure(read.Error());
        }

        Array<Guid> nodes(allocator_);
        Array<Guid> comments(allocator_);
        Result<void> built = CollectCollapsible(read.Value(), nodes);
        if (built) {
            built = CollectSelectedComments(comments);
        }

        if (built && nodes.IsEmpty() && comments.IsEmpty()) {
            return {};
        }

        if (built) {
            built = nodegraph::BuildCollapseCommands(
                read.Value().View(), &read.Value().Layout(), graph_, nodes.View(), *ids, list,
                {.comments = comments.View(), .gridSize = GraphSnapGridSize}, &made);
        }

        if (!built) {
            return FoldFailure(built.Error());
        }
    }

    // 통지 처리기가 모델이나 그래프를 바꿀 수 있어 쥐고 실행한다.
    const SharedPtr<GraphViewModel> model = model_;
    const Guid target = graph_;
    const GraphEditResult executed = model->Execute(list, Text(GraphCollapseNodesText));
    if (executed.IsSuccess() && model_.Get() == model.Get() && graph_ == target) {
        SetSelection(Span<const Guid>(&made.node, 1));
    }

    return executed;
}

GraphEditResult GraphCanvas::ExpandSelection() noexcept {
    if (const Optional<GraphEditResult> refused = ArrangeGate("expand nodes")) {
        return *refused;
    }

    Array<Guid> collapsed(allocator_);
    if (auto collected = CollectCollapsed(collapsed); !collected) {
        return FoldFailure(collected.Error());
    }

    if (collapsed.IsEmpty()) {
        return {};
    }

    // 접힌 노드끼리 이어져 있을 수 있으므로 하나씩 적용하며 다시 읽는다.
    const SharedPtr<GraphViewModel> model = model_;
    const Guid target = graph_;
    GraphEditResult result = model->BeginInteraction(Text(GraphExpandNodesText), this);
    if (!result.IsSuccess()) {
        return result;
    }

    Array<Guid> nodes(allocator_);
    Array<Guid> comments(allocator_);
    for (const Guid& id : collapsed) {
        nodegraph::GraphCommandList list(allocator_);
        nodegraph::GraphFoldReport report;
        const auto build = [&]() noexcept -> Result<void> {
            auto read = model->Read();
            if (!read) {
                return Result<void>::Failure(read.Error());
            }

            const nodegraph::GraphReadView view = read.Value().View();
            for (const nodegraph::Graph& graph : view.Document().graphs) {
                if (graph.role != nodegraph::GraphRole::Collapsed || graph.ownerNode != id) {
                    continue;
                }

                for (const nodegraph::GraphNode& node : graph.nodes) {
                    if (view.Registry().IsBoundary(node.type)) {
                        continue;
                    }

                    if (auto pushed = nodes.TryPushBack(Guid(node.id)); !pushed) {
                        return pushed;
                    }
                }

                const nodegraph::GraphLayout* const layout =
                    FindGraphLayout(read.Value().Layout(), graph.id);
                for (usize index = 0; layout != nullptr && index < layout->comments.Size();
                     ++index) {
                    if (auto pushed = comments.TryPushBack(Guid(layout->comments[index].id));
                        !pushed) {
                        return pushed;
                    }
                }
            }

            return nodegraph::BuildExpandCommands(
                view, target, id, list, &report,
                {.layout = &read.Value().Layout(), .gridSize = GraphSnapGridSize});
        };
        const Result<void> built = build();
        result = built ? model->UpdateInteraction(this, list) : FoldFailure(built.Error());
        if (!result.IsSuccess()) {
            (void)model->CancelInteraction(this);
            return result;
        }

        if (report.droppedDefaults > 0) {
            Log::Warning(LogGraphView,
                         "Expanding graph node {Node} dropped {Count} input values that no pin "
                         "inside uses",
                         id, report.droppedDefaults);
        }
    }

    result = model->CommitInteraction(this);
    if (result.IsSuccess() && model_.Get() == model.Get() && graph_ == target) {
        SetSelection(nodes.View(), comments.View());
    }

    return result;
}

Result<void> GraphCanvas::MapFoldCommands(const ui::CommandSet& graphEditor,
                                          ui::CommandList& list) noexcept {
    GraphCanvas* self = this;
    const auto map = [&](Guid id, auto execute, auto enabled) noexcept -> Result<void> {
        if (graphEditor.Find(id) == nullptr) {
            Log::Warning(LogGraphView,
                         "A graph canvas found no graph editor command {Command} to map", id);
            return Result<void>::Success();
        }

        return list.Map(id, {.execute = Delegate<void()>::CreateLambda(execute),
                             .canExecute = Delegate<bool()>::CreateLambda(enabled)});
    };
    if (auto mapped = map(
            GraphCollapseNodesCommand,
            [self]() noexcept { LogFoldResult("collapse nodes", self->CollapseSelection()); },
            [self]() noexcept { return self->CanCollapseSelection(); });
        !mapped) {
        return mapped;
    }

    return map(
        GraphExpandNodesCommand,
        [self]() noexcept { LogFoldResult("expand nodes", self->ExpandSelection()); },
        [self]() noexcept { return self->CanExpandSelection(); });
}

void GraphCanvas::AddFoldEntries(ui::MenuBuilder& menu) noexcept {
    if (IsReadOnly()) {
        return;
    }

    const auto shortcut = [this](Guid id) noexcept {
        return graphEditorCommands_.Get() != nullptr ? CommandShortcut(*graphEditorCommands_, id)
                                                     : ui::KeyChord{};
    };
    menu.AddEntry(Text(GraphCollapseNodesText),
                  {.execute = Delegate<void()>::CreateLambda(
                       [this]() noexcept { LogFoldResult("collapse nodes", CollapseSelection()); }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [this]() noexcept { return CanCollapseSelection(); })},
                  shortcut(GraphCollapseNodesCommand));
    // 펼 것이 있을 때만 보인다(UE FIsActionButtonVisible).
    if (CanExpandSelection()) {
        menu.AddEntry(Text(GraphExpandNodesText),
                      {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                           LogFoldResult("expand nodes", ExpandSelection());
                       })},
                      shortcut(GraphExpandNodesCommand));
    }
}

} // namespace rocks::editor
