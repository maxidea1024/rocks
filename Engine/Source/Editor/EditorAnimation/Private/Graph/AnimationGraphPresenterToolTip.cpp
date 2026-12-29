#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPresenter.h"

#include <AnimationGraph/AnimationGraphRole.h>
#include <AnimationGraph/AnimationNodeType.h>
#include <AnimationGraphTools/AnimationConditionText.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationStateAlias.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <GraphView/GraphNodeToolTip.h>
#include <GraphView/GraphNodeToolTipLine.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraphTools/GraphLinkEnds.h>

// 상태 기계 노드의 툴팁이다(Docs/Design/AnimationGraph 21.8절, 25.2절).
namespace rocks::editor {

namespace animation_graph_presenter_tooltip {

// 별칭의 툴팁에 이름으로 쓰는 상태의 수다. 나머지는 수로 쓴다.
constexpr usize MaxAliasNames = 10;

constexpr TextLiteral TransitionTitle =
    Loc("AnimationGraphEditor.ToolTip.Transition", "{From} to {To}",
        {.note = "A transition between two animation states. Example: Walk to Run"});
constexpr TextLiteral PrioritizedTitle = Loc(
    "AnimationGraphEditor.ToolTip.PrioritizedTransition", "{From} to {To} (Priority {Priority})",
    {.note = "A transition between two animation states and the order in which it is checked"});
constexpr TextLiteral DisabledLine = Loc("AnimationGraphEditor.ToolTip.Disabled", "Disabled",
                                         {.note = "The state machine ignores this transition"});
constexpr TextLiteral IgnoredConditionLine =
    Loc("AnimationGraphEditor.ToolTip.IgnoredCondition", "The condition graph is ignored");
constexpr TextLiteral StateLabel =
    Loc("AnimationGraphEditor.ToolTip.StateGraph", "{Name} state",
        {.note = "Label on a small picture of the state's graph. Name is the state's name"});
constexpr TextLiteral JunctionLabel =
    Loc("AnimationGraphEditor.ToolTip.JunctionGraph", "{Name} junction",
        {.note = "Label on a small picture of the junction's graph. Name is the junction's name"});
constexpr TextLiteral MoreStatesLine =
    Loc("AnimationGraphEditor.ToolTip.MoreStates",
        "{Count, plural, one {and # more state} other {and # more states}}");

// 노드의 이름 줄이다. 이름이 없으면 종류의 이름이라 비지 않는다.
Result<Text> ReadName(const nodegraph::GraphReadView& view, const nodegraph::GraphNode& node,
                      Allocator& allocator) noexcept {
    nodegraph::GraphNodeTitle title(allocator);
    auto read = nodegraph::ReadGraphNodeTitle(view, node, allocator, title);
    return read ? Result<Text>::Success(Text::FromValue(title.name.View()))
                : Result<Text>::Failure(read.Error());
}

Result<void> AddLine(GraphNodeToolTip& out, Text&& text, bool isWarning = false) noexcept {
    return out.lines.TryPushBack(GraphNodeToolTipLine{Move(text), isWarning});
}

// node가 가진 role 그래프다. 없으면 0이다.
Guid OwnedGraphOf(const nodegraph::GraphReadView& view, Guid node,
                  AnimationGraphRole role) noexcept {
    const nodegraph::Graph* const graph =
        nodegraph::FindOwnedGraph(view.Document(), node, static_cast<uint32>(role));
    return graph != nullptr ? graph->id : Guid{};
}

} // namespace animation_graph_presenter_tooltip

Result<bool> AnimationGraphPresenter::DescribeNodeToolTip(const nodegraph::GraphReadView& view,
                                                          const nodegraph::GraphNode& node,
                                                          GraphNodeToolTip& out) const noexcept {
    using namespace animation_graph_presenter_tooltip;
    using Described = Result<bool>;
    const AnimationNodeType* const type = catalog_.Find(node.type);
    if (type == nullptr) {
        return Described::Success(false);
    }

    if (type->kind == AnimationNodeKind::StateTransition) {
        auto written = DescribeTransition(view, node, out);
        return written ? Described::Success(true) : Described::Failure(written.Error());
    }

    if (type->kind != AnimationNodeKind::State && type->kind != AnimationNodeKind::StateJunction &&
        type->kind != AnimationNodeKind::StateAlias &&
        type->kind != AnimationNodeKind::StateMachine) {
        return Described::Success(false);
    }

    auto name = ReadName(view, node, transitions_.GetAllocator());
    if (!name) {
        return Described::Failure(name.Error());
    }

    out.title = Move(name.Value());
    if (type->kind == AnimationNodeKind::State) {
        out.thumbnailGraph = OwnedGraphOf(view, node.id, AnimationGraphRole::State);
        out.thumbnailLabel = StateLabel.Format({{"Name", out.title}});
    } else if (type->kind == AnimationNodeKind::StateJunction) {
        out.thumbnailGraph = OwnedGraphOf(view, node.id, AnimationGraphRole::Condition);
        out.thumbnailLabel = JunctionLabel.Format({{"Name", out.title}});
    } else if (type->kind == AnimationNodeKind::StateMachine) {
        out.thumbnailGraph = OwnedGraphOf(view, node.id, AnimationGraphRole::StateMachine);
    } else if (auto written = DescribeAlias(view, node, out); !written) {
        return Described::Failure(written.Error());
    }

    return Described::Success(true);
}

Result<void> AnimationGraphPresenter::DescribeTransition(const nodegraph::GraphReadView& view,
                                                         const nodegraph::GraphNode& node,
                                                         GraphNodeToolTip& out) const noexcept {
    using namespace animation_graph_presenter_tooltip;
    Allocator& allocator = transitions_.GetAllocator();
    nodegraph::GraphLinkEnds ends;
    const auto isLink = nodegraph::FindGraphLinkEnds(view, graph_, node.id, allocator, ends);
    if (!isLink) {
        return Result<void>::Failure(isLink.Error());
    }

    const nodegraph::Graph* const graph = view.FindGraph(graph_);
    const bool isArrow = isLink.Value() && graph != nullptr;
    const nodegraph::GraphNode* const from =
        isArrow ? view.FindNode(*graph, ends.source.fromNode) : nullptr;
    const nodegraph::GraphNode* const to =
        isArrow ? view.FindNode(*graph, ends.target.toNode) : nullptr;
    // 두 끝을 모르는 전이는 종류의 이름으로 보인다.
    auto first = ReadName(view, from != nullptr ? *from : node, allocator);
    auto second = to != nullptr ? ReadName(view, *to, allocator) : Result<Text>::Success(Text());
    if (!first || !second) {
        return Result<void>::Failure(!first ? first.Error() : second.Error());
    }

    const Transition* const transition = FindTransition(node.id);
    if (from == nullptr || to == nullptr) {
        out.title = Move(first.Value());
    } else if (transition != nullptr && HasMixedPriorities(*graph, from->id)) {
        out.title = PrioritizedTitle.Format(
            {{"From", first.Value()}, {"To", second.Value()}, {"Priority", transition->priority}});
    } else {
        out.title = TransitionTitle.Format({{"From", first.Value()}, {"To", second.Value()}});
    }

    if (transition != nullptr && transition->disabled) {
        return AddLine(out, Text(DisabledLine));
    }

    AnimationConditionText condition;
    if (auto described = DescribeAnimationCondition(view, catalog_, node.id, allocator, condition);
        !described) {
        return described;
    }

    if (!condition.text.IsEmpty()) {
        if (auto added = AddLine(out, Move(condition.text)); !added) {
            return added;
        }
    }

    if (condition.isAutomatic) {
        return condition.isConnected ? AddLine(out, Text(IgnoredConditionLine), true)
                                     : Result<void>::Success();
    }

    out.thumbnailGraph = OwnedGraphOf(view, node.id, AnimationGraphRole::Condition);
    return Result<void>::Success();
}

bool AnimationGraphPresenter::HasMixedPriorities(const nodegraph::Graph& graph,
                                                 Guid state) const noexcept {
    Optional<int64> priority;
    for (const nodegraph::GraphEdge& edge : graph.edges) {
        const Transition* const transition =
            edge.fromNode == state ? FindTransition(edge.toNode) : nullptr;
        if (transition == nullptr) {
            continue;
        }

        if (priority && *priority != transition->priority) {
            return true;
        }

        priority = transition->priority;
    }

    return false;
}

Result<void> AnimationGraphPresenter::DescribeAlias(const nodegraph::GraphReadView& view,
                                                    const nodegraph::GraphNode& node,
                                                    GraphNodeToolTip& out) const noexcept {
    using namespace animation_graph_presenter_tooltip;
    Allocator& allocator = transitions_.GetAllocator();
    Array<Guid> states(allocator);
    if (auto collected = CollectRelatedNodes(view, node, states); !collected) {
        return collected;
    }

    const nodegraph::Graph* const graph = view.FindGraph(graph_);
    const usize shown = states.Size() > MaxAliasNames ? MaxAliasNames : states.Size();
    for (usize index = 0; index < shown && graph != nullptr; ++index) {
        // 모은 것은 모두 그래프에 있다.
        auto name = ReadName(view, *view.FindNode(*graph, states[index]), allocator);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto added = AddLine(out, Move(name.Value())); !added) {
            return added;
        }
    }

    return states.Size() > shown
               ? AddLine(out, MoreStatesLine.Format({{"Count", states.Size() - shown}}))
               : Result<void>::Success();
}

Result<SharedPtr<GraphPinPresenter>>
AnimationGraphPresenter::MakeSibling(Allocator& allocator) const noexcept {
    using Made = Result<SharedPtr<GraphPinPresenter>>;
    auto made = SharedPtr<AnimationGraphPresenter>::TryMake(allocator, allocator, catalog_);
    return made ? Made::Success(SharedPtr<GraphPinPresenter>(Move(made.Value())))
                : Made::Failure(made.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
