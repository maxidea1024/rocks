#include <GraphView/GraphCanvas.h>

#include "GraphLinkLabels.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <GraphView/GraphNodeElement.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/GraphTraversal.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/CommonText.h>

// 캔버스의 노드·핀 문맥 메뉴와 그 명령이다(Docs/Design/NodeGraph 11.4.7절 NG5e2b GD-V58–GD-V60 — UE
// SGraphEditorImpl 핀 메뉴 "Pin Actions"·MaterialGraphNode 노드 메뉴 "Node Actions"·"General"·
// "Organization"): 열 때 모델을 한 번 읽어 항목을 짓고, 항목은 메뉴를 닫은 뒤 그때의 모델로 명령을
// 다시 만들어 Execute 하나로 보낸다.
namespace rocks::editor {

namespace {

// 묶음 제목이다(UE 원문).
constexpr TextLiteral ContextPinActionsHeading =
    Loc("GraphView.ContextMenu.PinActions", "Pin Actions");
constexpr TextLiteral ContextNodeActionsHeading =
    Loc("GraphView.ContextMenu.NodeActions", "Node Actions");
constexpr TextLiteral ContextGeneralHeading = Loc("GraphView.ContextMenu.General", "General");
constexpr TextLiteral ContextOrganizationHeading =
    Loc("GraphView.ContextMenu.Organization", "Organization");

// 핀 항목이다(UE SGraphEditorImpl·FGraphEditorCommands 원문 — 하위 메뉴 이름은 ASCII 점 셋).
constexpr TextLiteral ContextSelectInputs =
    Loc("GraphView.ContextMenu.SelectAllInputNodes", "Select All Input Nodes");
constexpr TextLiteral ContextSelectOutputs =
    Loc("GraphView.ContextMenu.SelectAllOutputNodes", "Select All Output Nodes");
constexpr TextLiteral ContextBreakAllPinLinks =
    Loc("GraphView.ContextMenu.BreakAllPinLinks", "Break All Pin Links");
constexpr TextLiteral ContextBreakLinkTo =
    Loc("GraphView.ContextMenu.BreakLinkTo", "Break Link To...");
constexpr TextLiteral ContextBreakLinkToEntry =
    Loc("GraphView.ContextMenu.BreakLinkToEntry", "Break Link to {NodeTitle} ({PinName})");
constexpr TextLiteral ContextBreakLinkToNodeEntry =
    Loc("GraphView.ContextMenu.BreakLinkToNodeEntry", "Break Link to {NodeTitle}");
constexpr TextLiteral ContextBreakThisLink =
    Loc("GraphView.ContextMenu.BreakThisLink", "Break This Link");
constexpr TextLiteral ContextJumpToConnection =
    Loc("GraphView.ContextMenu.JumpToConnection", "Jump to Connection...");
constexpr TextLiteral ContextJumpToEntry =
    Loc("GraphView.ContextMenu.JumpToEntry", "Jump to {NodeTitle} ({PinName})");
constexpr TextLiteral ContextJumpToNodeEntry =
    Loc("GraphView.ContextMenu.JumpToNodeEntry", "Jump to {NodeTitle}");
constexpr TextLiteral ContextStraightenEntry = Loc(
    "GraphView.ContextMenu.StraightenEntry", "Straighten Connection to {NodeTitle} ({PinName})");
constexpr TextLiteral ContextStraightenNodeEntry =
    Loc("GraphView.ContextMenu.StraightenNodeEntry", "Straighten Connection to {NodeTitle}");
constexpr TextLiteral ContextResetPin =
    Loc("GraphView.ContextMenu.ResetPinValue", "Reset Pin to Default Value");
constexpr TextLiteral ContextDeleteOrphan =
    Loc("GraphView.ContextMenu.DeleteOrphanedPin", "Delete Orphaned Pin");
// 노드 항목이다(UE MaterialGraphNode·FGraphEditorCommands 원문).
constexpr TextLiteral ContextBreakNodeLinks =
    Loc("GraphView.ContextMenu.BreakNodeLinks", "Break Node Link(s)");
constexpr TextLiteral ContextEnableNodes = Loc("GraphView.ContextMenu.EnableNodes", "Enable Nodes");
constexpr TextLiteral ContextDisableNodes =
    Loc("GraphView.ContextMenu.DisableNodes", "Disable Nodes");
constexpr TextLiteral ContextDelete = Loc("GraphView.ContextMenu.Delete", "Delete");
// 이름을 모르는 상대 노드·핀이다(노드 Element가 아직 없을 때).
constexpr TextLiteral ContextUnknownNode = Loc("GraphView.ContextMenu.UnknownNode", "Node");
constexpr TextLiteral ContextUnknownPin = Loc("GraphView.ContextMenu.UnknownPin", "Pin");
// undo 제목이다(UE transaction 원문).
constexpr TextLiteral ContextBreakNodeLinksTitle =
    Loc("GraphView.ContextMenu.BreakNodeLinksTitle", "Break Node Links");
constexpr TextLiteral ContextSetEnabledTitle =
    Loc("GraphView.ContextMenu.SetEnabledTitle", "Set Node Enabled State");
constexpr TextLiteral ContextBreakPinLinksTitle =
    Loc("GraphView.ContextMenu.BreakPinLinksTitle", "Break Pin Links");
constexpr TextLiteral ContextBreakPinLinkTitle =
    Loc("GraphView.ContextMenu.BreakPinLinkTitle", "Break Pin Link");
constexpr TextLiteral ContextDeleteOrphanTitle =
    Loc("GraphView.ContextMenu.DeleteOrphanedPinTitle", "Delete Orphaned Pin");

const nodegraph::Graph* ContextFindGraph(const nodegraph::GraphDocument& document,
                                         Guid id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        if (graph.id == id) {
            return &graph;
        }
    }

    return nullptr;
}

const nodegraph::GraphNode* ContextFindNode(const nodegraph::Graph& graph, Guid id) noexcept {
    for (const nodegraph::GraphNode& node : graph.nodes) {
        if (node.id == id) {
            return &node;
        }
    }

    return nullptr;
}

// 간선이 pin에 닿는지다(입력 핀은 들어오는 간선, 출력 핀은 나가는 간선).
bool ContextEdgeTouches(const nodegraph::GraphEdge& edge, const GraphPinRef& pin) noexcept {
    return pin.direction == nodegraph::PinDirection::Input
               ? edge.toNode == pin.node && edge.toPin == pin.pin
               : edge.fromNode == pin.node && edge.fromPin == pin.pin;
}

Result<void> ContextPinEdges(const nodegraph::Graph& graph, const GraphPinRef& pin,
                             Array<nodegraph::GraphEdge>& out) noexcept {
    out.Clear();
    for (const nodegraph::GraphEdge& edge : graph.edges) {
        if (ContextEdgeTouches(edge, pin)) {
            if (auto pushed = out.TryPushBack(edge); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

bool ContextIsOrphan(const nodegraph::GraphNode& node, const GraphPinRef& pin) noexcept {
    for (const nodegraph::RetainedPin& retained : node.retainedPins) {
        if (retained.key == pin.pin && retained.direction == pin.direction) {
            return true;
        }
    }

    return false;
}

// 메뉴를 만들 때 정한 켜짐·체크다(MenuRow는 만들 때 한 번 본다).
Delegate<bool()> ContextFixed(bool value) noexcept {
    return Delegate<bool()>::CreateLambda([value]() noexcept { return value; });
}

bool ContextAllowsDisable(const nodegraph::NodeTypeRegistry& registry, Name domain,
                          const nodegraph::GraphNode& node) noexcept {
    const nodegraph::RegisteredNodeType* type = registry.FindNodeType(domain, node.type);
    return type != nullptr && nodegraph::HasCapability(type->descriptor.capabilities,
                                                       nodegraph::NodeCapabilities::AllowDisable);
}

} // namespace

GraphContextMenuContext GraphCanvas::MakeContextMenuContext(GraphContextMenuKind kind, Guid node,
                                                            const GraphPinRef& pin,
                                                            const nodegraph::GraphEdge& wire,
                                                            Vec2 graphPoint, uint32 user) noexcept {
    selectionScratch_.Clear();
    if (auto reserved = selectionScratch_.TryReserve(selection_.Count()); reserved) {
        for (const Guid& id : selection_) {
            (void)selectionScratch_.TryPushBack(id); // 예약했으므로 실패하지 않는다.
        }
    } else {
        Log::Warning(LogGraphView,
                     "A graph canvas could not copy its selection for a context menu ({Error})",
                     ErrorCodeName(reserved.Error()));
    }

    GraphContextMenuContext context;
    context.kind = kind;
    context.graph = graph_;
    context.node = node;
    context.pin = pin;
    context.wire = wire;
    context.graphPoint = graphPoint;
    context.selection = selectionScratch_.View();
    context.user = user;
    return context;
}

void GraphCanvas::SelectForContextMenu(Guid node) noexcept {
    if (!selection_.Contains(node)) {
        const Guid only[] = {node};
        SetSelection(only);
    }
}

void GraphCanvas::SelectCommentForContextMenu(Guid comment) noexcept {
    if (!commentSelection_.Contains(comment)) {
        const Guid only[] = {comment};
        SetSelection({}, only);
    }
}

Result<void> GraphCanvas::CheckContextTarget(GraphContextMenuKind kind,
                                             const GraphPinRef& pin) noexcept {
    if (contextAnchor_.Get() == nullptr || model_.Get() == nullptr) {
        Log::Warning(LogGraphView,
                     "Graph node {Node} context menu needs an open model on the canvas", pin.node);
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto read = model_->Read();
    if (!read) {
        Log::Warning(LogGraphView,
                     "Graph node {Node} context menu could not read the model ({Error})", pin.node,
                     ErrorCodeName(read.Error()));
        return Result<void>::Failure(read.Error());
    }

    const nodegraph::Graph* graph = ContextFindGraph(read.Value().Document(), graph_);
    const nodegraph::GraphNode* node =
        graph != nullptr ? ContextFindNode(*graph, pin.node) : nullptr;
    if (node == nullptr) {
        Log::Warning(LogGraphView,
                     "Graph node {Node} for a context menu is not in the current graph", pin.node);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (kind != GraphContextMenuKind::Pin || ContextIsOrphan(*node, pin)) {
        return Result<void>::Success();
    }

    // 서술 핀은 노드 내용(지금 그 노드가 보이는 핀 — 동적 핀 포함)에서 찾는다.
    if (const GraphNodeElement* element = FindNodeElement(pin.node)) {
        const GraphNodeContent& content = element->Content();
        for (const GraphNodePinContent& candidate :
             pin.direction == nodegraph::PinDirection::Input ? content.inputs : content.outputs) {
            if (candidate.key == pin.pin) {
                return Result<void>::Success();
            }
        }
    }

    Log::Warning(LogGraphView, "Graph node {Node} has no such {Direction} pin for a context menu",
                 pin.node,
                 pin.direction == nodegraph::PinDirection::Input ? StringView("input")
                                                                 : StringView("output"));
    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> GraphCanvas::OpenNodeContextMenu(Guid node, Vec2 graphPoint, uint32 user) noexcept {
    const GraphPinRef target{node, Name(), {}};
    if (auto checked = CheckContextTarget(GraphContextMenuKind::Node, target); !checked) {
        return checked;
    }

    SelectForContextMenu(node);
    return OpenContextMenuAt(GraphContextMenuKind::Node, node, target, graphPoint, user, {});
}

Result<void> GraphCanvas::OpenPinContextMenu(const GraphPinRef& pin, Vec2 graphPoint,
                                             uint32 user) noexcept {
    if (auto checked = CheckContextTarget(GraphContextMenuKind::Pin, pin); !checked) {
        return checked;
    }

    SelectForContextMenu(pin.node);
    return OpenContextMenuAt(GraphContextMenuKind::Pin, pin.node, pin, graphPoint, user, {});
}

Result<void> GraphCanvas::OpenCommentContextMenu(Guid comment, Vec2 graphPoint,
                                                 uint32 user) noexcept {
    if (contextAnchor_.Get() == nullptr || model_.Get() == nullptr) {
        Log::Warning(LogGraphView,
                     "Graph comment {Comment} context menu needs an open model on the canvas",
                     comment);
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    nodegraph::CommentBox found(allocator_);
    if (auto copied = CopyComment(comment, found); !copied) {
        Log::Warning(LogGraphView, "Graph comment {Comment} context menu could not open ({Error})",
                     comment, ErrorCodeName(copied.Error()));
        return copied;
    }

    SelectCommentForContextMenu(comment);
    contextComment_ = comment;
    return OpenContextMenuAt(GraphContextMenuKind::Comment, Guid{}, GraphPinRef{}, graphPoint, user,
                             {});
}

Result<void> GraphCanvas::OpenContextMenuAt(GraphContextMenuKind kind, Guid node,
                                            const GraphPinRef& pin, Vec2 graphPoint, uint32 user,
                                            const ContextMenuPart& part) noexcept {
    if (contextAnchor_.Get() == nullptr || model_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    CloseActionMenu();
    CloseContextMenu();
    contextKind_ = kind;
    contextButton_ = part.button;
    contextInnerPin_ = part.innerPin;
    contextNode_ = node;
    contextPin_ = pin;
    contextPoint_ = graphPoint;
    contextUser_ = user;
    contextEmpty_ = false;
    if (kind != GraphContextMenuKind::Comment) {
        contextComment_ = Guid{};
    }

    auto opened =
        contextAnchor_->OpenAt(view_.GraphToPanel(graphPoint), user, ui::FocusCause::Pointer);
    if (!opened) {
        // 남는 항목이 없는 것만 정상(Info)이다. 그 밖의 NotFound(대상이 사라짐·anchor가 트리 밖)는
        // 원인과 Warning이다.
        if (opened.Error() == ErrorCode::NotFound && contextEmpty_) {
            Log::Info(LogGraphView, "Graph node {Node} context menu has nothing to show", node);
        } else {
            Log::Warning(LogGraphView, "Graph node {Node} context menu could not open ({Error})",
                         node, ErrorCodeName(opened.Error()));
        }

        return opened;
    }

    if (!contextAnchor_->IsOpen()) {
        Log::Warning(LogGraphView, "Graph node {Node} context menu did not stay open", node);
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return Result<void>::Success();
}

void GraphCanvas::CloseContextMenu() noexcept {
    if (contextAnchor_.Get() != nullptr) {
        contextAnchor_->Close();
    }
}

bool GraphCanvas::ContextMenuOpen() const noexcept {
    return contextAnchor_.Get() != nullptr && contextAnchor_->IsOpen();
}

ui::MenuPanel* GraphCanvas::OpenedContextMenu() const noexcept {
    if (!ContextMenuOpen()) {
        return nullptr;
    }

    ui::Element* content = contextAnchor_->MenuContent();
    return content != nullptr && content->IsA<ui::MenuPanel>()
               ? &ui::StaticElementCast<ui::MenuPanel>(*content)
               : nullptr;
}

Result<SharedPtr<ui::Element>> GraphCanvas::MakeContextMenu() noexcept {
    if (contextAnchor_.Get() == nullptr || model_.Get() == nullptr) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *contextAnchor_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), contextAnchor_.Get());
    if (contextButton_) {
        return MakeControlMenu(menu);
    }

    if (contextInnerPin_) {
        return MakeInnerPinMenu(menu);
    }

    Result<void> built = contextKind_ == GraphContextMenuKind::Pin ? BuildPinContextMenu(menu)
                         : contextKind_ == GraphContextMenuKind::Comment
                             ? BuildCommentContextMenu(menu)
                             : BuildNodeContextMenu(menu);
    if (!built) {
        return Result<SharedPtr<ui::Element>>::Failure(built.Error());
    }

    // 마지막 호출은 호스트가 새 묶음을 더하는 자리다. 제목 없는 묶음을 먼저 열어 호스트 항목이
    // 앞 묶음 제목 밑에 들지 않게 한다(항목이 없으면 아무것도 남지 않는다).
    menu.BeginSection(Text());
    ExtendContextMenu(menu, StringView());
    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
    }

    if (panel.Value()->ChildCount() == 0) {
        contextEmpty_ = true;
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotFound);
    }

    return Result<SharedPtr<ui::Element>>::Success(panel.Value());
}

void GraphCanvas::ExtendContextMenu(ui::MenuBuilder& menu, StringView section) noexcept {
    if (!onExtendContextMenu_.IsBound()) {
        return;
    }

    GraphContextMenuContext context =
        MakeContextMenuContext(contextKind_, contextNode_, contextPin_, nodegraph::GraphEdge{},
                               contextPoint_, contextUser_);
    context.comment = contextComment_;
    context.section = section;
    onExtendContextMenu_.Execute(context, menu);
}

Result<void> GraphCanvas::BuildNodeContextMenu(ui::MenuBuilder& menu) noexcept {
    bool linked = false;
    bool allowDisable = false;
    bool deletable = false;
    usize enabledCount = 0;
    usize disabledCount = 0;
    {
        auto read = model_->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        const nodegraph::GraphDocument& document = read.Value().Document();
        const nodegraph::NodeTypeRegistry& registry = read.Value().Registry();
        const nodegraph::Graph* graph = ContextFindGraph(document, graph_);
        if (graph == nullptr || ContextFindNode(*graph, contextNode_) == nullptr) {
            Log::Warning(LogGraphView, "Graph node {Node} left the graph before its menu was built",
                         contextNode_);
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        for (const nodegraph::GraphNode& node : graph->nodes) {
            if (!selection_.Contains(node.id)) {
                continue;
            }

            const nodegraph::RegisteredNodeType* type =
                registry.FindNodeType(document.domain, node.type);
            deletable = deletable || type == nullptr ||
                        nodegraph::HasCapability(type->descriptor.capabilities,
                                                 nodegraph::NodeCapabilities::CanDelete);
            if (ContextAllowsDisable(registry, document.domain, node)) {
                allowDisable = true;
                if (node.enableState == nodegraph::NodeEnableState::Disabled) {
                    ++disabledCount;
                } else {
                    ++enabledCount;
                }
            }
        }

        for (const nodegraph::GraphEdge& edge : graph->edges) {
            linked =
                linked || selection_.Contains(edge.fromNode) || selection_.Contains(edge.toNode);
        }
    }

    const bool editable = model_.Get() != nullptr && !model_->IsReadOnly();
    menu.BeginSection(Text(ContextNodeActionsHeading));
    ExtendContextMenu(menu, GraphContextMenuSections::NodeActionsStart);
    if (editable) {
        menu.AddEntry(Text(ContextBreakNodeLinks),
                      {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                           Array<Guid> nodes(allocator_);
                           if (auto reserved = nodes.TryReserve(selection_.Count()); !reserved) {
                               Log::Warning(LogGraphView,
                                            "A graph canvas could not collect its selection to "
                                            "break node links ({Error})",
                                            ErrorCodeName(reserved.Error()));
                               return;
                           }

                           for (const Guid& id : selection_) {
                               (void)nodes.TryPushBack(id); // 예약했으므로 실패하지 않는다.
                           }

                           (void)BreakNodeLinks(nodes.View());
                       }),
                       .canExecute = ContextFixed(linked)});
        // 활성 전환은 AllowDisable 종류가 선택에 있을 때만이다. 섞인 선택은 둘 다 켜고 둘 다
        // 체크하지 않는다(UE 체크 항목 Enabled/Disabled).
        if (allowDisable) {
            menu.AddEntry(Text(ContextEnableNodes),
                          {.execute = Delegate<void()>::CreateLambda(
                               [this]() noexcept { (void)SetSelectionEnabled(true); }),
                           .canExecute = ContextFixed(disabledCount > 0),
                           .isChecked = ContextFixed(disabledCount == 0),
                           .check = ui::MenuCheckKind::Check});
            menu.AddEntry(Text(ContextDisableNodes),
                          {.execute = Delegate<void()>::CreateLambda(
                               [this]() noexcept { (void)SetSelectionEnabled(false); }),
                           .canExecute = ContextFixed(enabledCount > 0),
                           .isChecked = ContextFixed(enabledCount == 0),
                           .check = ui::MenuCheckKind::Check});
        }
    }

    ExtendContextMenu(menu, GraphContextMenuSections::NodeActions);
    menu.BeginSection(Text(ContextGeneralHeading));
    if (editable && IsOnlySelected(contextNode_) && HasNodeName(contextNode_)) {
        AddRenameEntry(menu, Delegate<void()>::CreateLambda([this]() noexcept {
                           (void)RenameNode(contextNode_, contextUser_);
                       }));
    }

    AddSelectionEntries(menu, deletable);
    // 상하류 선택은 Duplicate 뒤다(UE MaterialGraphNode 515–520행 — 11.4.9절 GD-V87).
    AddSelectConnectedEntries(menu);
    ExtendContextMenu(menu, GraphContextMenuSections::General);
    menu.BeginSection(Text(ContextOrganizationHeading));
    AddArrangeEntries(menu);
    ExtendContextMenu(menu, GraphContextMenuSections::Organization);
    return Result<void>::Success();
}

Result<void> GraphCanvas::BuildCommentContextMenu(ui::MenuBuilder& menu) noexcept {
    menu.BeginSection(Text(ContextGeneralHeading));
    if (!model_->IsReadOnly()) {
        AddRenameEntry(menu, Delegate<void()>::CreateLambda([this]() noexcept {
                           (void)RenameComment(contextComment_, contextUser_);
                       }));
    }

    // 주석은 언제나 지울 수 있다.
    AddSelectionEntries(menu, true);
    ExtendContextMenu(menu, GraphContextMenuSections::General);
    menu.BeginSection(Text(ContextOrganizationHeading));
    AddArrangeEntries(menu);
    ExtendContextMenu(menu, GraphContextMenuSections::Organization);
    return Result<void>::Success();
}

void GraphCanvas::AddRenameEntry(ui::MenuBuilder& menu, Delegate<void()>&& rename) noexcept {
    const ui::KeyChord shortcut = commands_.Get() != nullptr
                                      ? CommandShortcut(*commands_, GenericRenameCommand)
                                      : ui::KeyChord{};
    menu.AddEntry(Text(ui::CommonText::Rename), {.execute = Move(rename)}, shortcut);
}

void GraphCanvas::AddSelectionEntries(ui::MenuBuilder& menu, bool deletable) noexcept {
    const bool editable = model_.Get() != nullptr && !model_->IsReadOnly();
    // General은 UE MaterialGraphNode 순서다: Delete·Cut·Copy·Duplicate(Paste는 노드 메뉴에 없다 —
    // 11.4.8절 GD-V69). 단축키는 범위 명령 목록의 바인딩이다(없으면 비었다). 클립보드 문맥이 없으면
    // 복사 항목을 숨기고, 읽기 전용이면 Copy만 남는다.
    const auto shortcut = [this](Guid id) noexcept {
        return commands_.Get() != nullptr ? CommandShortcut(*commands_, id) : ui::KeyChord{};
    };
    const bool clipboard = clipboard_.text != nullptr;
    if (editable) {
        menu.AddEntry(Text(ContextDelete),
                      {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                           const GraphEditResult result = DeleteSelection();
                           if (!result.IsSuccess()) {
                               Log::Warning(LogGraphView,
                                            "A graph canvas could not delete its selection from "
                                            "the context menu ({Error}, issue {Issue})",
                                            ErrorCodeName(result.error),
                                            static_cast<uint32>(result.issue));
                           }
                       }),
                       .canExecute = ContextFixed(deletable)},
                      shortcut(GenericDeleteCommand));
    }

    if (editable && clipboard) {
        menu.AddEntry(
            Text(ui::CommonText::Cut),
            {.execute = Delegate<void()>::CreateLambda([this]() noexcept { (void)CutSelection(); }),
             .canExecute =
                 Delegate<bool()>::CreateLambda([this]() noexcept { return CanCutSelection(); })},
            shortcut(GenericCutCommand));
    }

    if (clipboard) {
        menu.AddEntry(Text(ui::CommonText::Copy),
                      {.execute = Delegate<void()>::CreateLambda(
                           [this]() noexcept { (void)CopySelection(); }),
                       .canExecute = Delegate<bool()>::CreateLambda(
                           [this]() noexcept { return CanCopySelection(); })},
                      shortcut(GenericCopyCommand));
    }

    if (editable && clipboard) {
        menu.AddEntry(Text(ui::CommonText::Duplicate),
                      {.execute = Delegate<void()>::CreateLambda(
                           [this]() noexcept { (void)DuplicateSelection(); }),
                       .canExecute = Delegate<bool()>::CreateLambda(
                           [this]() noexcept { return CanDuplicateSelection(); })},
                      shortcut(GenericDuplicateCommand));
    }
}

Result<void> GraphCanvas::BuildPinContextMenu(ui::MenuBuilder& menu) noexcept {
    bool orphan = false;
    bool stored = false;
    {
        auto read = model_->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        const nodegraph::Graph* graph = ContextFindGraph(read.Value().Document(), graph_);
        const nodegraph::GraphNode* node =
            graph != nullptr ? ContextFindNode(*graph, contextPin_.node) : nullptr;
        if (node == nullptr) {
            Log::Warning(LogGraphView, "Graph node {Node} left the graph before its menu was built",
                         contextPin_.node);
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto collected = ContextPinEdges(*graph, contextPin_, contextLinks_); !collected) {
            return collected;
        }

        orphan = ContextIsOrphan(*node, contextPin_);
        stored = contextPin_.direction == nodegraph::PinDirection::Input &&
                 nodegraph::FindInputDefault(*node, contextPin_.pin) != nullptr;
    }

    // 하위 메뉴 이름: 상대 노드 제목과 상대 핀 이름(노드 내용 — 없으면 일반 이름).
    const Text unknownNode(ContextUnknownNode);
    const Text unknownPin(ContextUnknownPin);
    Array<GraphLinkName> names(allocator_);
    contextLinkNodes_.Clear();
    for (const nodegraph::GraphEdge& edge : contextLinks_) {
        const bool input = contextPin_.direction == nodegraph::PinDirection::Input;
        const Guid other = input ? edge.fromNode : edge.toNode;
        const Name otherPin = input ? edge.fromPin : edge.toPin;
        GraphLinkName name{&unknownNode, &unknownPin};
        if (const GraphNodeElement* element = FindNodeElement(other)) {
            const GraphNodeContent& content = element->Content();
            name.node = &content.title;
            for (const GraphNodePinContent& candidate : input ? content.outputs : content.inputs) {
                if (candidate.key == otherPin) {
                    name.pin = &candidate.name;
                }
            }

            // 숨은 핀도 제 이름으로 보인다(UE는 위젯이 없는 핀도 GetDisplayName을 쓴다).
            for (const GraphHiddenPin& hidden :
                 input ? content.hiddenOutputs : content.hiddenInputs) {
                if (hidden.key == otherPin) {
                    name.pin = &hidden.name;
                }
            }
        }

        if (auto pushed = names.TryPushBack(name); !pushed) {
            return pushed;
        }

        if (auto pushed = contextLinkNodes_.TryPushBack(other); !pushed) {
            return pushed;
        }
    }

    if (auto labeled = MakeGraphLinkLabels(names.View(), Text(ContextBreakLinkToEntry),
                                           Text(ContextBreakLinkToNodeEntry), contextBreakLabels_);
        !labeled) {
        return labeled;
    }

    if (auto labeled = MakeGraphLinkLabels(names.View(), Text(ContextJumpToEntry),
                                           Text(ContextJumpToNodeEntry), contextJumpLabels_);
        !labeled) {
        return labeled;
    }

    if (auto labeled =
            MakeGraphLinkLabels(names.View(), Text(ContextStraightenEntry),
                                Text(ContextStraightenNodeEntry), contextStraightenLabels_);
        !labeled) {
        return labeled;
    }

    const bool editable = model_.Get() != nullptr && !model_->IsReadOnly();
    const usize links = contextLinks_.Size();
    menu.BeginSection(Text(ContextPinActionsHeading));
    if (!orphan && links > 0) {
        menu.AddEntry(contextPin_.direction == nodegraph::PinDirection::Input
                          ? Text(ContextSelectInputs)
                          : Text(ContextSelectOutputs),
                      {.execute = Delegate<void()>::CreateLambda(
                           [this]() noexcept { (void)SelectLinkedNodes(contextPin_); })});
    }

    if (editable && links >= 2) {
        menu.AddEntry(Text(ContextBreakAllPinLinks),
                      {.execute = Delegate<void()>::CreateLambda(
                           [this]() noexcept { (void)BreakPinLinks(contextPin_); })});
        menu.AddSubMenu(
            Text(ContextBreakLinkTo),
            ui::MenuFill::CreateLambda([this](ui::MenuBuilder& sub) noexcept {
                for (usize index = 0; index < contextLinks_.Size(); ++index) {
                    sub.AddEntry(
                        contextBreakLabels_[index],
                        {.execute = Delegate<void()>::CreateLambda([this, index]() noexcept {
                             (void)BreakPinLink(contextPin_, contextLinks_[index]);
                         })});
                }

                return Result<void>::Success();
            }));
    }

    if (editable && links == 1) {
        menu.AddEntry(Text(ContextBreakThisLink),
                      {.execute = Delegate<void()>::CreateLambda(
                           [this]() noexcept { (void)BreakPinLinks(contextPin_); })});
    }

    if (links > 0) {
        menu.AddSubMenu(Text(ContextJumpToConnection),
                        ui::MenuFill::CreateLambda([this](ui::MenuBuilder& sub) noexcept {
                            for (usize index = 0; index < contextLinkNodes_.Size(); ++index) {
                                sub.AddEntry(contextJumpLabels_[index],
                                             {.execute = Delegate<void()>::CreateLambda(
                                                  [this, index]() noexcept {
                                                      (void)JumpToNode(contextLinkNodes_[index]);
                                                  })});
                            }

                            return Result<void>::Success();
                        }));
    }

    AddStraightenPinEntries(menu);
    ExtendContextMenu(menu, GraphContextMenuSections::PinValues);
    if (editable && stored && !orphan) {
        menu.AddEntry(Text(ContextResetPin),
                      {.execute = Delegate<void()>::CreateLambda(
                           [this]() noexcept { (void)ResetPinValue(contextPin_); })});
    }

    if (editable && orphan) {
        menu.AddEntry(Text(ContextDeleteOrphan),
                      {.execute = Delegate<void()>::CreateLambda(
                           [this]() noexcept { (void)DeleteOrphanedPin(contextPin_); })});
    }

    ExtendContextMenu(menu, GraphContextMenuSections::PinActions);
    return Result<void>::Success();
}

bool GraphCanvas::ContextEditable() const noexcept {
    if (model_.Get() == nullptr || model_->IsReadOnly()) {
        Log::Info(LogGraphView,
                  "A graph canvas edit was not run; the graph is closed or read-only");
        return false;
    }

    return true;
}

bool GraphCanvas::RunContextCommand(const nodegraph::GraphCommandList& list,
                                    const Text& title) noexcept {
    if (list.Size() == 0) {
        return false;
    }

    const GraphEditResult result = model_->Execute(list, title);
    if (!result.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not run '{Title}' ({Error}, issue {Issue}); the graph "
                     "is unchanged",
                     title.SourcePattern(), ErrorCodeName(result.error),
                     static_cast<uint32>(result.issue));
        return false;
    }

    return true;
}

bool GraphCanvas::BreakNodeLinks(Span<const Guid> nodes) noexcept {
    if (!ContextEditable()) {
        return false;
    }

    Array<nodegraph::GraphEdge> edges(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            Log::Warning(LogGraphView, "A graph canvas could not read its model ({Error})",
                         ErrorCodeName(read.Error()));
            return false;
        }

        const nodegraph::Graph* graph = ContextFindGraph(read.Value().Document(), graph_);
        if (graph == nullptr) {
            return false;
        }

        for (const nodegraph::GraphEdge& edge : graph->edges) {
            bool touches = false;
            for (const Guid& node : nodes) {
                touches = touches || edge.fromNode == node || edge.toNode == node;
            }

            if (touches) {
                if (auto added = edges.TryPushBack(edge); !added) {
                    Log::Warning(LogGraphView,
                                 "A graph canvas could not collect node links ({Error})",
                                 ErrorCodeName(added.Error()));
                    return false;
                }
            }
        }
    }

    nodegraph::GraphCommandList list(allocator_);
    if (!BuildLinkBreaks(edges.View(), list)) {
        return false;
    }

    return RunContextCommand(list, Text(ContextBreakNodeLinksTitle));
}

bool GraphCanvas::SetSelectionEnabled(bool enabled) noexcept {
    if (!ContextEditable()) {
        return false;
    }

    const nodegraph::NodeEnableState state =
        enabled ? nodegraph::NodeEnableState::Enabled : nodegraph::NodeEnableState::Disabled;
    nodegraph::GraphCommandList list(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            Log::Warning(LogGraphView, "A graph canvas could not read its model ({Error})",
                         ErrorCodeName(read.Error()));
            return false;
        }

        const nodegraph::GraphDocument& document = read.Value().Document();
        const nodegraph::Graph* graph = ContextFindGraph(document, graph_);
        if (graph == nullptr) {
            return false;
        }

        for (const nodegraph::GraphNode& node : graph->nodes) {
            if (!selection_.Contains(node.id) || node.enableState == state ||
                !ContextAllowsDisable(read.Value().Registry(), document.domain, node)) {
                continue;
            }

            if (auto added = list.SetEnableState(graph_, node.id, state); !added) {
                Log::Warning(LogGraphView,
                             "A graph canvas could not build node enable changes ({Error})",
                             ErrorCodeName(added.Error()));
                return false;
            }
        }
    }

    return RunContextCommand(list, Text(ContextSetEnabledTitle));
}

bool GraphCanvas::BreakPinLinks(const GraphPinRef& pin) noexcept {
    if (!ContextEditable()) {
        return false;
    }

    Array<nodegraph::GraphEdge> edges(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            Log::Warning(LogGraphView, "A graph canvas could not read its model ({Error})",
                         ErrorCodeName(read.Error()));
            return false;
        }

        const nodegraph::Graph* graph = ContextFindGraph(read.Value().Document(), graph_);
        if (graph == nullptr) {
            return false;
        }

        for (const nodegraph::GraphEdge& edge : graph->edges) {
            if (!ContextEdgeTouches(edge, pin)) {
                continue;
            }

            if (auto added = edges.TryPushBack(edge); !added) {
                Log::Warning(LogGraphView, "A graph canvas could not collect pin links ({Error})",
                             ErrorCodeName(added.Error()));
                return false;
            }
        }
    }

    nodegraph::GraphCommandList list(allocator_);
    if (!BuildLinkBreaks(edges.View(), list)) {
        return false;
    }

    return RunContextCommand(list, Text(ContextBreakPinLinksTitle));
}

bool GraphCanvas::BreakPinLink(const GraphPinRef& pin, const nodegraph::GraphEdge& edge) noexcept {
    if (!ContextEditable()) {
        return false;
    }

    if (!ContextEdgeTouches(edge, pin)) {
        Log::Warning(LogGraphView, "Graph node {Node} pin link to break does not end at the pin",
                     pin.node);
        return false;
    }

    {
        auto read = model_->Read();
        if (!read) {
            Log::Warning(LogGraphView, "A graph canvas could not read its model ({Error})",
                         ErrorCodeName(read.Error()));
            return false;
        }

        const nodegraph::Graph* graph = ContextFindGraph(read.Value().Document(), graph_);
        bool present = false;
        if (graph != nullptr) {
            for (const nodegraph::GraphEdge& candidate : graph->edges) {
                present = present || SameGraphEdgeEnds(candidate, edge);
            }
        }

        if (!present) {
            Log::Warning(LogGraphView, "Graph node {Node} pin link to break is already gone",
                         pin.node);
            return false;
        }
    }

    nodegraph::GraphCommandList list(allocator_);
    const nodegraph::GraphEdge edges[] = {edge};
    if (!BuildLinkBreaks(edges, list)) {
        return false;
    }

    return RunContextCommand(list, Text(ContextBreakPinLinkTitle));
}

bool GraphCanvas::ResetPinValue(const GraphPinRef& pin) noexcept {
    if (!ContextEditable() || pin.direction != nodegraph::PinDirection::Input) {
        return false;
    }

    nodegraph::GraphCommandList list(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            Log::Warning(LogGraphView, "A graph canvas could not read its model ({Error})",
                         ErrorCodeName(read.Error()));
            return false;
        }

        const nodegraph::Graph* graph = ContextFindGraph(read.Value().Document(), graph_);
        const nodegraph::GraphNode* node =
            graph != nullptr ? ContextFindNode(*graph, pin.node) : nullptr;
        if (node == nullptr || nodegraph::FindInputDefault(*node, pin.pin) == nullptr) {
            return false;
        }

        if (auto added = list.ResetInputDefault(graph_, pin.node, pin.pin); !added) {
            Log::Warning(LogGraphView, "A graph canvas could not build a pin value reset ({Error})",
                         ErrorCodeName(added.Error()));
            return false;
        }

        if (!pinValues_.AddFollowUp({graph_, pin.node, pin.pin}, *node, nullptr, list)) {
            return false;
        }
    }

    return RunContextCommand(list, GraphPinValueWriter::ResetTitle());
}

bool GraphCanvas::DeleteOrphanedPin(const GraphPinRef& pin) noexcept {
    if (!ContextEditable()) {
        return false;
    }

    nodegraph::GraphCommandList list(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            Log::Warning(LogGraphView, "A graph canvas could not read its model ({Error})",
                         ErrorCodeName(read.Error()));
            return false;
        }

        const nodegraph::Graph* graph = ContextFindGraph(read.Value().Document(), graph_);
        const nodegraph::GraphNode* node =
            graph != nullptr ? ContextFindNode(*graph, pin.node) : nullptr;
        if (node == nullptr || !ContextIsOrphan(*node, pin)) {
            return false;
        }

        if (auto added = list.RemoveRetainedPin(graph_, pin.node, pin.pin); !added) {
            Log::Warning(LogGraphView,
                         "A graph canvas could not build an orphaned pin removal ({Error})",
                         ErrorCodeName(added.Error()));
            return false;
        }
    }

    return RunContextCommand(list, Text(ContextDeleteOrphanTitle));
}

bool GraphCanvas::JumpToNode(Guid node) noexcept {
    if (model_.Get() == nullptr) {
        Log::Warning(LogGraphView, "Graph node {Node} to jump to has no open model", node);
        return false;
    }

    {
        auto read = model_->Read();
        if (!read) {
            Log::Warning(LogGraphView,
                         "Graph node {Node} to jump to could not be found; the model could not be "
                         "read ({Error})",
                         node, ErrorCodeName(read.Error()));
            return false;
        }

        const nodegraph::Graph* graph = ContextFindGraph(read.Value().Document(), graph_);
        if (graph == nullptr || ContextFindNode(*graph, node) == nullptr) {
            Log::Warning(LogGraphView, "Graph node {Node} to jump to is not in the current graph",
                         node);
            return false;
        }
    }

    const Guid only[] = {node};
    SetSelection(only);
    CenterOn(node, NodeBounds(node));
    return true;
}

void GraphCanvas::CenterOn(Guid target, const Optional<Box2<float>>& bounds) noexcept {
    fitPending_ = false;
    fitSelectionPending_ = false;
    const Vec2 size = GetGeometry().size;
    if (!bounds || size.x <= 0.0f || size.y <= 0.0f) {
        // 측정·배치 전이면 다음 배치에서 옮긴다(측정 상자 가운데 — 배치 자리는 왼쪽 위라 쓰지
        // 않는다).
        jumpPending_ = target;
        InvalidateArrangement();
        return;
    }

    jumpPending_.Reset();
    view_.SetCenter(bounds->Center(), size);
    ViewChanged();
}

bool GraphCanvas::ShowComment(Guid graph, Guid comment) noexcept {
    if (auto shown = SetGraph(graph); !shown) {
        Log::Warning(LogGraphView, "A graph canvas could not show graph {Graph} ({Error})", graph,
                     ErrorCodeName(shown.Error()));
        return false;
    }

    const Guid only[] = {comment};
    SetSelection({}, only);
    if (!IsCommentSelected(comment)) {
        Log::Warning(LogGraphView, "Graph comment {Comment} to show is not in graph {Graph}",
                     comment, graph);
        return false;
    }

    CenterOn(comment, CommentBounds(comment));
    return true;
}

void GraphCanvas::ApplyPendingJump(Vec2 size) noexcept {
    const Guid target = *jumpPending_;
    jumpPending_.Reset();
    viewGraph_ = graph_;
    Optional<Box2<float>> bounds = NodeBounds(target);
    if (!bounds) {
        bounds = CommentBounds(target);
    }

    if (!bounds) {
        Log::Warning(LogGraphView, "Graph node {Node} to jump to was not measured; the view stays",
                     target);
        return;
    }

    // 배치 중이라 다시 배치를 요청하지 않고 보기만 바꾼 뒤 알린다(첫 전체 보기와 같다).
    view_.SetCenter(bounds->Center(), size);
    InvalidatePaint();
    onViewChanged_.ExecuteIfBound(view_);
}

bool GraphCanvas::SelectLinkedNodes(const GraphPinRef& pin) noexcept {
    if (model_.Get() == nullptr) {
        return false;
    }

    Array<Guid> found(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            Log::Warning(LogGraphView, "A graph canvas could not read its model ({Error})",
                         ErrorCodeName(read.Error()));
            return false;
        }

        const nodegraph::Graph* graph = ContextFindGraph(read.Value().Document(), graph_);
        if (graph == nullptr) {
            return false;
        }

        // 상대 노드들, 그리고 그들에서 같은 방향 끝까지다(UE SelectAllInputNodes 재귀와 같은 집합).
        Array<Guid> linked(allocator_);
        for (const nodegraph::GraphEdge& edge : graph->edges) {
            if (ContextEdgeTouches(edge, pin)) {
                const Guid other =
                    pin.direction == nodegraph::PinDirection::Input ? edge.fromNode : edge.toNode;
                if (auto pushed = linked.TryPushBack(other); !pushed) {
                    Log::Warning(LogGraphView,
                                 "A graph canvas could not collect linked nodes ({Error})",
                                 ErrorCodeName(pushed.Error()));
                    return false;
                }
            }
        }

        Array<Guid> beyond(allocator_);
        if (auto walked = nodegraph::CollectConnectedNodes(*graph, linked.View(), pin.direction,
                                                           true, allocator_, beyond);
            !walked) {
            Log::Warning(LogGraphView, "A graph canvas could not collect linked nodes ({Error})",
                         ErrorCodeName(walked.Error()));
            return false;
        }

        // 지금 선택 뒤에 새 노드를 처음 만난 순서로 더한다.
        OrderedSet<Guid> chosen(allocator_);
        Result<void> merged = Result<void>::Success();
        const auto add = [&chosen, &merged](const Guid& id) noexcept {
            if (merged) {
                if (auto added = chosen.Add(Guid(id)); !added) {
                    merged = Result<void>::Failure(added.Error());
                }
            }
        };
        for (const Guid& id : selection_) {
            add(id);
        }

        const usize before = chosen.Count();
        for (const Guid& id : linked) {
            add(id);
        }

        for (const Guid& id : beyond) {
            add(id);
        }

        if (!merged) {
            Log::Warning(LogGraphView, "A graph canvas could not merge linked nodes ({Error})",
                         ErrorCodeName(merged.Error()));
            return false;
        }

        if (chosen.Count() == before) {
            return false;
        }

        if (auto reserved = found.TryReserve(chosen.Count()); !reserved) {
            Log::Warning(LogGraphView, "A graph canvas could not collect linked nodes ({Error})",
                         ErrorCodeName(reserved.Error()));
            return false;
        }

        for (const Guid& id : chosen) {
            (void)found.TryPushBack(id);
        }
    }

    SelectNodesKeepingComments(found.View());
    return true;
}

} // namespace rocks::editor
