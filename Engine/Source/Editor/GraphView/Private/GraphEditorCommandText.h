#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <Input/InputTypes.h>
#include <Localization/Loc.h>

// 그래프 편집기 명령의 문구와 기본 단축키 표다(Docs/Design/NodeGraph 11.4.9절 GD-V81 — UE
// FGraphEditorCommands·FMaterialEditorCommands 원문). 명령 정의(GraphEditorCommands.cpp)와 캔버스
// 노드 메뉴(GraphCanvasArrange.cpp)가 같은 문구를 쓴다.
namespace rocks::editor {

// 명령 하나의 표 행이다. key가 None이면 기본 단축키가 없다.
struct GraphEditorCommandRow {
    Guid id;
    TextLiteral label;
    TextLiteral toolTip;
    input::Key key = input::Key::None;
    bool shift = false;
    bool alt = false;
};

inline constexpr TextLiteral GraphAlignTopText = Loc("GraphView.Commands.AlignTop", "Align Top");
inline constexpr TextLiteral GraphAlignMiddleText =
    Loc("GraphView.Commands.AlignMiddle", "Align Middle");
inline constexpr TextLiteral GraphAlignBottomText =
    Loc("GraphView.Commands.AlignBottom", "Align Bottom");
inline constexpr TextLiteral GraphAlignLeftText = Loc("GraphView.Commands.AlignLeft", "Align Left");
inline constexpr TextLiteral GraphAlignCenterText =
    Loc("GraphView.Commands.AlignCenter", "Align Center");
inline constexpr TextLiteral GraphAlignRightText =
    Loc("GraphView.Commands.AlignRight", "Align Right");
inline constexpr TextLiteral GraphStraightenText =
    Loc("GraphView.Commands.StraightenConnections", "Straighten Connection(s)");
inline constexpr TextLiteral GraphDistributeHorizontallyText =
    Loc("GraphView.Commands.DistributeHorizontally", "Distribute Horizontally");
inline constexpr TextLiteral GraphDistributeVerticallyText =
    Loc("GraphView.Commands.DistributeVertically", "Distribute Vertically");
inline constexpr TextLiteral GraphStackHorizontallyText =
    Loc("GraphView.Commands.StackHorizontally", "Stack Horizontally");
inline constexpr TextLiteral GraphStackVerticallyText =
    Loc("GraphView.Commands.StackVertically", "Stack Vertically");
inline constexpr TextLiteral GraphSelectDownstreamText =
    Loc("GraphView.Commands.SelectDownstreamNodes", "Select Downstream Nodes");
inline constexpr TextLiteral GraphSelectUpstreamText =
    Loc("GraphView.Commands.SelectUpstreamNodes", "Select Upstream Nodes");
inline constexpr TextLiteral GraphAutoArrangeText =
    Loc("GraphView.Commands.AutoArrange", "Auto Arrange");

inline constexpr TextLiteral GraphCollapseNodesText =
    Loc("GraphView.Commands.CollapseNodes", "Collapse Nodes");
inline constexpr TextLiteral GraphExpandNodesText =
    Loc("GraphView.Commands.ExpandNodes", "Expand Node");

// 접기와 펼치기다.
inline constexpr GraphEditorCommandRow GraphFoldCommandRows[] = {
    {GraphCollapseNodesCommand, GraphCollapseNodesText,
     Loc("GraphView.Commands.CollapseNodesToolTip", "Collapses selected nodes into a single node")},
    {GraphExpandNodesCommand, GraphExpandNodesText,
     Loc("GraphView.Commands.ExpandNodesToolTip",
         "Expands the node's internal graph into the current graph and removes this node.")},
};

inline constexpr GraphEditorCommandRow GraphArrangeCommandRows[] = {
    {GraphAlignTopCommand, GraphAlignTopText,
     Loc("GraphView.Commands.AlignTopToolTip", "Aligns the top edges of the selected nodes"),
     input::Key::W, true, false},
    {GraphAlignMiddleCommand, GraphAlignMiddleText,
     Loc("GraphView.Commands.AlignMiddleToolTip",
         "Aligns the vertical middles of the selected nodes"),
     input::Key::W, true, true},
    {GraphAlignBottomCommand, GraphAlignBottomText,
     Loc("GraphView.Commands.AlignBottomToolTip", "Aligns the bottom edges of the selected nodes"),
     input::Key::S, true, false},
    {GraphAlignLeftCommand, GraphAlignLeftText,
     Loc("GraphView.Commands.AlignLeftToolTip", "Aligns the left edges of the selected nodes"),
     input::Key::A, true, false},
    {GraphAlignCenterCommand, GraphAlignCenterText,
     Loc("GraphView.Commands.AlignCenterToolTip",
         "Aligns the horizontal centers of the selected nodes"),
     input::Key::S, true, true},
    {GraphAlignRightCommand, GraphAlignRightText,
     Loc("GraphView.Commands.AlignRightToolTip", "Aligns the right edges of the selected nodes"),
     input::Key::D, true, false},
    {GraphStraightenCommand, GraphStraightenText,
     Loc("GraphView.Commands.StraightenConnectionsToolTip",
         "Straightens connections between the selected nodes."),
     input::Key::Q, false, false},
    {GraphDistributeHorizontallyCommand, GraphDistributeHorizontallyText,
     Loc("GraphView.Commands.DistributeHorizontallyToolTip",
         "Evenly distributes the selected nodes horizontally")},
    {GraphDistributeVerticallyCommand, GraphDistributeVerticallyText,
     Loc("GraphView.Commands.DistributeVerticallyToolTip",
         "Evenly distributes the selected nodes vertically")},
    {GraphStackHorizontallyCommand, GraphStackHorizontallyText,
     Loc("GraphView.Commands.StackHorizontallyToolTip", "Stacks the selected nodes horizontally")},
    {GraphStackVerticallyCommand, GraphStackVerticallyText,
     Loc("GraphView.Commands.StackVerticallyToolTip", "Stacks the selected nodes vertically")},
    {GraphSelectDownstreamCommand, GraphSelectDownstreamText,
     Loc("GraphView.Commands.SelectDownstreamNodesToolTip",
         "Selects all nodes that use this node's outgoing links.")},
    {GraphSelectUpstreamCommand, GraphSelectUpstreamText,
     Loc("GraphView.Commands.SelectUpstreamNodesToolTip",
         "Selects all nodes that feed links into this node.")},
    {GraphAutoArrangeCommand, GraphAutoArrangeText,
     Loc("GraphView.Commands.AutoArrangeToolTip",
         "Arranges the selected nodes, or the whole graph when nothing is selected, in columns "
         "along their links"),
     input::Key::Q, true, false},
};

} // namespace rocks::editor
