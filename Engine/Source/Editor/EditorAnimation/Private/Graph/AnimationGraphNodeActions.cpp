#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphNodeActions.h"

#include "../EditorAnimationLog.h"
#include "AnimationGraphSignatures.h"
#include "Live/AnimationGraphLiveControl.h"
#include "Live/AnimationGraphLiveTarget.h"
#include "Watch/AnimationGraphPoseWatching.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodeType.h>
#include <AnimationGraph/AnimationReference.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphNodeEdits.h>
#include <AnimationGraphTools/AnimationGraphReferences.h>
#include <AnimationGraphTools/AnimationGraphSignature.h>
#include <AnimationGraphTools/AnimationMachineSelection.h>
#include <AnimationGraphTools/AnimationStateMachineEdits.h>
#include <AnimationGraphTools/AnimationTransitionGraph.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <GraphView/GraphActiveCanvas.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphContextMenuContext.h>
#include <GraphView/GraphViewModel.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphReadView.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace animation_graph_node_actions {

constexpr TextLiteral RemovePosePinText =
    Loc("AnimationGraphEditor.PinMenu.RemovePosePin", "Remove Pose Pin");
constexpr TextLiteral RemovePosePinToolTip =
    Loc("AnimationGraphEditor.PinMenu.RemovePosePinToolTip",
        "Removes this pose and its value from the node.");
constexpr TextLiteral RemoveCurvePinText =
    Loc("AnimationGraphEditor.PinMenu.RemoveCurvePin", "Remove Curve Pin");
constexpr TextLiteral RemoveCurvePinToolTip =
    Loc("AnimationGraphEditor.PinMenu.RemoveCurvePinToolTip", "Removes this curve from the node.");
constexpr TextLiteral AddParameterPinsText =
    Loc("AnimationGraphEditor.NodeMenu.AddParameterPins", "Add Missing Parameter Pins");
constexpr TextLiteral AddParameterPinsToolTip =
    Loc("AnimationGraphEditor.NodeMenu.AddParameterPinsToolTip",
        "Adds input pins for parameters of the called animation graph.");
constexpr TextLiteral AllParametersText = Loc("AnimationGraphEditor.NodeMenu.AllParameters", "All");
constexpr TextLiteral UpToDateText =
    Loc("AnimationGraphEditor.NodeActions.PinsUpToDate", "The pins are already up to date");
constexpr TextLiteral FailedText = Loc("AnimationGraphEditor.NodeActions.Failed", "{Action} failed",
                                       {.note = "Action is the name of a menu command"});
constexpr TextLiteral LostConnectionsText =
    Loc("AnimationGraphEditor.NodeActions.LostConnections",
        "{Count, plural, one {# connection} other {# connections}} will be removed because the "
        "called animation graph no longer has pins for them.\n\nRefresh the pins?");

// 명령 하나다. 차례는 AnimationGraphNodeAction이다.
struct ActionRow {
    AnimationGraphNodeActionInfo info;
    // 종류를 바꾸는 명령이면 바꾼 뒤의 종류다.
    StringView converted{};
    // 입력을 더하는 명령이면 그 종류다.
    AnimationInputEntryKind added = AnimationInputEntryKind::None;
};

constexpr ActionRow ActionRows[] = {
    {.info = {AnimationGraphEditorOpenAssetCommand,
              Loc("AnimationGraphEditor.Commands.OpenAsset", "Open Asset"),
              Loc("AnimationGraphEditor.Commands.OpenAssetToolTip",
                  "Opens the asset that this node uses.")}},
    {.info = {AnimationGraphEditorConvertToSampleClipCommand,
              Loc("AnimationGraphEditor.Commands.ConvertToSampleClip", "Convert to Sample Clip"),
              Loc("AnimationGraphEditor.Commands.ConvertToSampleClipToolTip",
                  "Replaces the selected nodes with nodes that sample the clip at a given time.")},
     .converted = AnimationClipSampleNodeKey},
    {.info = {AnimationGraphEditorConvertToPlayClipCommand,
              Loc("AnimationGraphEditor.Commands.ConvertToPlayClip", "Convert to Play Clip"),
              Loc("AnimationGraphEditor.Commands.ConvertToPlayClipToolTip",
                  "Replaces the selected nodes with nodes that play the clip.")},
     .converted = AnimationClipNodeKey},
    {.info = {AnimationGraphEditorConvertToSampleBlendCommand,
              Loc("AnimationGraphEditor.Commands.ConvertToSampleBlend", "Convert to Sample Blend"),
              Loc("AnimationGraphEditor.Commands.ConvertToSampleBlendToolTip",
                  "Replaces the selected nodes with nodes that sample the blend at a given "
                  "position.")},
     .converted = AnimationBlendSampleNodeKey},
    {.info = {AnimationGraphEditorConvertToPlayBlendCommand,
              Loc("AnimationGraphEditor.Commands.ConvertToPlayBlend", "Convert to Play Blend"),
              Loc("AnimationGraphEditor.Commands.ConvertToPlayBlendToolTip",
                  "Replaces the selected nodes with nodes that play the blend.")},
     .converted = AnimationBlendNodeKey},
    {.info = {AnimationGraphEditorAddPosePinCommand,
              Loc("AnimationGraphEditor.Commands.AddPosePin", "Add Pose Pin"),
              Loc("AnimationGraphEditor.Commands.AddPosePinToolTip",
                  "Adds a pose input to the end of this node.")},
     .added = AnimationInputEntryKind::Pose},
    {.info = {AnimationGraphEditorAddCurvePinCommand,
              Loc("AnimationGraphEditor.Commands.AddCurvePin", "Add Curve Pin"),
              Loc("AnimationGraphEditor.Commands.AddCurvePinToolTip",
                  "Adds a curve to the end of this node.")},
     .added = AnimationInputEntryKind::Curve},
    {.info = {AnimationGraphEditorRefreshPinsCommand,
              Loc("AnimationGraphEditor.Commands.RefreshPins", "Refresh Pins"),
              Loc("AnimationGraphEditor.Commands.RefreshPinsToolTip",
                  "Updates the pins to match the called animation graph.")}},
    {.info = {AnimationGraphEditorCreateSelfTransitionCommand,
              Loc("AnimationGraphEditor.Commands.CreateSelfTransition", "Create Self Transition"),
              Loc("AnimationGraphEditor.Commands.CreateSelfTransitionToolTip",
                  "Adds a state alias and a transition that enters this state again.")}},
    {.info = {AnimationGraphEditorReverseTransitionCommand,
              Loc("AnimationGraphEditor.Commands.ReverseTransition", "Reverse Transition"),
              Loc("AnimationGraphEditor.Commands.ReverseTransitionToolTip",
                  "Swaps the start and the end of the selected transitions. Conditions and "
                  "settings stay the same.")}},
    {.info = {AnimationGraphEditorEnableTransitionCommand,
              Loc("AnimationGraphEditor.Commands.EnableTransition", "Enable Transition"),
              Loc("AnimationGraphEditor.Commands.EnableTransitionToolTip",
                  "Lets the state machine use the selected transitions again.")}},
    {.info = {AnimationGraphEditorDisableTransitionCommand,
              Loc("AnimationGraphEditor.Commands.DisableTransition", "Disable Transition"),
              Loc("AnimationGraphEditor.Commands.DisableTransitionToolTip",
                  "Makes the state machine ignore the selected transitions.")}},
    {.info = {AnimationGraphEditorEditBlendGraphCommand,
              Loc("AnimationGraphEditor.Commands.EditBlendGraph", "Edit Blend Graph"),
              Loc("AnimationGraphEditor.Commands.EditBlendGraphToolTip",
                  "Opens the graph that blends the two states. Creates it if there is none.")}},
    {.info = {AnimationGraphEditorSetActiveStateCommand,
              Loc("AnimationGraphEditor.Commands.SetActiveState", "Set Active State"),
              Loc("AnimationGraphEditor.Commands.SetActiveStateToolTip",
                  "Makes the running state machine enter this state now. The asset does not "
                  "change.")}},
    {.info = {AnimationGraphEditorTogglePoseWatchCommand,
              Loc("AnimationGraphEditor.Commands.TogglePoseWatch", "Toggle Pose Watch"),
              Loc("AnimationGraphEditor.Commands.TogglePoseWatchToolTip",
                  "Draws the poses of the selected nodes in the viewport, or stops drawing them. "
                  "The asset does not change.")}},
};

static_assert(sizeof(ActionRows) / sizeof(ActionRows[0]) ==
              static_cast<usize>(AnimationGraphNodeAction::Count));

const ActionRow& RowOf(AnimationGraphNodeAction action) noexcept {
    return ActionRows[static_cast<usize>(action)];
}

// 상태 기계의 명령인지다.
constexpr bool IsMachineAction(AnimationGraphNodeAction action) noexcept {
    return action >= AnimationGraphNodeAction::CreateSelfTransition &&
           action <= AnimationGraphNodeAction::EditBlendGraph;
}

} // namespace animation_graph_node_actions

const AnimationGraphNodeActionInfo&
AnimationGraphNodeActionInfoOf(AnimationGraphNodeAction action) noexcept {
    return animation_graph_node_actions::RowOf(action).info;
}

struct AnimationGraphNodeActions::NodeRead {
    // 없으면 nullptr이다.
    const nodegraph::GraphNode* Find(Guid node) const noexcept {
        return view.FindNode(graph, node);
    }

    // 없거나 이 카탈로그의 종류가 아니면 nullptr이다.
    const AnimationNodeType* FindType(Guid node) const noexcept {
        const nodegraph::GraphNode* const found = Find(node);
        return found != nullptr ? context.catalog.Find(found->type) : nullptr;
    }

    AnimationGraphMemberNode Place(Guid node) const noexcept {
        return {graph.id, node};
    }

    bool IsCall(Guid node) const noexcept {
        const AnimationNodeType* const type = FindType(node);
        return type != nullptr && type->kind == AnimationNodeKind::CallGraph;
    }

    // node가 kind의 에셋 하나를 가리키면 그 id다. kind가 없으면 종류를 가리지 않는다. 에셋이 없거나
    // 둘 이상이거나 알 수 없으면 빈 id다.
    Result<AssetId> FindAsset(Guid node,
                              Optional<AnimationReferenceKind> kind = {}) const noexcept {
        const nodegraph::GraphNode* const found = Find(node);
        Array<AnimationReference> assets(context.allocator);
        if (found != nullptr) {
            auto known =
                CollectAnimationNodeReferences(*found, context.catalog, context.allocator, assets);
            if (!known) {
                return Result<AssetId>::Failure(known.Error());
            }
        }

        const bool isOne = assets.Size() == 1 && (!kind || assets[0].kind == *kind);
        return Result<AssetId>::Success(isOne ? AssetId{assets[0].asset} : AssetId{});
    }

    const nodegraph::GraphReadView& view;
    const nodegraph::Graph& graph;
    const AnimationGraphNodeContext& context;
};

AnimationGraphNodeActions::AnimationGraphNodeActions(Allocator& allocator) noexcept
    : allocator_(allocator), question_(allocator), asked_(allocator) {
}

AnimationGraphNodeActions::~AnimationGraphNodeActions() noexcept {
    Stop();
}

Result<void> AnimationGraphNodeActions::Start(AnimationGraphNodeActionsArgs&& args) noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.active || args.packages == nullptr || args.nodes == nullptr ||
        args.signatures == nullptr || args.asset.IsNull() || !args.shaper ||
        !args.openAsset.IsBound() || !args.openGraph.IsBound() || !args.notify.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    started_ = true;
    return Result<void>::Success();
}

void AnimationGraphNodeActions::Stop() noexcept {
    started_ = false;
    asks_ = false;
    question_.Cancel();
    args_ = {};
}

SharedPtr<GraphCanvas> AnimationGraphNodeActions::Canvas() const noexcept {
    return args_.active ? args_.active->canvas.Lock() : SharedPtr<GraphCanvas>();
}

template <class Read>
Result<void> AnimationGraphNodeActions::ReadNodes(Guid graph, Read&& read) const noexcept {
    const SharedPtr<GraphCanvas> canvas = Canvas();
    if (!started_ || !canvas || !canvas->Model()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto document = canvas->Model()->Read();
    if (!document) {
        return Result<void>::Failure(document.Error());
    }

    const nodegraph::GraphReadView view = document.Value().View();
    const nodegraph::Graph* const shown = view.FindGraph(graph);
    if (shown == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const AnimationGraphNodeContext context{document.Value().Document(), document.Value().Layout(),
                                            args_.nodes->Catalog(), args_.nodes->Names(),
                                            allocator_};
    return read(NodeRead{view, *shown, context});
}

template <class Build>
bool AnimationGraphNodeActions::Edit(Guid graph, const TextLiteral& title, Build&& build) noexcept {
    const SharedPtr<GraphViewModel> model = EditableModel();
    if (!model) {
        // 명령이 켜져 있었거나 물음에 답하는 동안 읽기 전용이 됐다.
        NotifyFailed(title, ErrorCode::PermissionDenied);
        return false;
    }

    nodegraph::GraphCommandList commands(allocator_);
    const Result<void> built =
        ReadNodes(graph, [&](const NodeRead& nodes) noexcept -> Result<void> {
            return build(nodes, commands);
        });
    if (!built) {
        NotifyFailed(title, built.Error());
        return false;
    }

    if (commands.Size() == 0) {
        return true;
    }

    const GraphEditResult done = model->Execute(commands, Text(title));
    if (!done.IsSuccess()) {
        Log::Error(LogEditorAnimation,
                   "The animation graph edit '{Title}' was refused: {Reason} in command {Command}",
                   title.Source(),
                   StringView(nodegraph::GraphCommandReasonName(done.failure.reason)),
                   done.failure.command);
        // 까닭 코드가 없는 거절(읽기 전용 등)도 실패다.
        NotifyFailed(title,
                     done.error == ErrorCode::None ? ErrorCode::PermissionDenied : done.error);
    }

    return done.IsSuccess();
}

SharedPtr<GraphViewModel> AnimationGraphNodeActions::EditableModel() const noexcept {
    const SharedPtr<GraphCanvas> canvas = Canvas();
    const bool isEditable =
        started_ && canvas && canvas->Model() && !canvas->IsReadOnly() && !canvas->EditBusy();
    return isEditable ? canvas->Model() : SharedPtr<GraphViewModel>();
}

Guid AnimationGraphNodeActions::ShownGraph() const noexcept {
    const SharedPtr<GraphCanvas> canvas = Canvas();
    return canvas ? canvas->Graph() : Guid{};
}

Guid AnimationGraphNodeActions::SingleSelection() const noexcept {
    const SharedPtr<GraphCanvas> canvas = Canvas();
    return canvas && canvas->Selection().Count() == 1 ? *canvas->Selection().begin() : Guid{};
}

Result<void> AnimationGraphNodeActions::CollectSelection(Array<Guid>& out) const noexcept {
    out.Clear();
    const SharedPtr<GraphCanvas> canvas = Canvas();
    if (!canvas) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    for (const Guid& node : canvas->Selection()) {
        if (auto pushed = out.TryPushBack(Guid(node)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool AnimationGraphNodeActions::IsOffered(AnimationGraphNodeAction action,
                                          Guid node) const noexcept {
    if (action >= AnimationGraphNodeAction::Count) {
        return false;
    }

    if (animation_graph_node_actions::IsMachineAction(action)) {
        const SharedPtr<GraphCanvas> canvas = Canvas();
        Array<Guid> selected(allocator_);
        const bool isSelected = canvas && canvas->IsSelected(node) && CollectSelection(selected);
        return SuitsMachineAction(action,
                                  isSelected ? selected.View() : Span<const Guid>(&node, 1));
    }

    if (action == AnimationGraphNodeAction::SetActiveState) {
        return OffersSetState(node);
    }

    if (action == AnimationGraphNodeAction::TogglePoseWatch) {
        return args_.watching != nullptr && args_.watching->CanWatch(node);
    }

    const animation_graph_node_actions::ActionRow& row =
        animation_graph_node_actions::RowOf(action);
    bool isOffered = false;
    // 읽지 못하는 노드에는 두지 않는다. 그 노드는 컴파일이 진단한다.
    (void)ReadNodes(ShownGraph(), [&](const NodeRead& nodes) noexcept {
        const AnimationNodeType* const type = nodes.FindType(node);
        if (type == nullptr) {
            return Result<void>::Success();
        }

        if (action == AnimationGraphNodeAction::OpenAsset) {
            isOffered = type->collectReferences != nullptr;
        } else if (action == AnimationGraphNodeAction::RefreshPins) {
            isOffered = type->kind == AnimationNodeKind::CallGraph;
        } else if (!row.converted.IsEmpty()) {
            const Name target = nodes.context.catalog.FindName(row.converted);
            isOffered =
                !target.IsNone() && FindAnimationNodeConversion(nodes.context.catalog,
                                                                nodes.Find(node)->type) == target;
        } else {
            auto entries = ReadAnimationInputEntries(nodes.context, nodes.Place(node));
            isOffered = entries && entries.Value().kind == row.added;
        }

        return Result<void>::Success();
    });
    return isOffered;
}

bool AnimationGraphNodeActions::CanRun(AnimationGraphNodeAction action) const noexcept {
    if (!started_ || action >= AnimationGraphNodeAction::Count) {
        return false;
    }

    const Guid single = SingleSelection();
    if (action == AnimationGraphNodeAction::OpenAsset) {
        const auto asset = ReadNodeAsset(single);
        return asset && !asset.Value().IsNull();
    }

    // 이미 있는 전이 그래프는 읽기 전용이어도 볼 수 있다.
    if (action == AnimationGraphNodeAction::EditBlendGraph && !(SelectedBlendGraph() == Guid{})) {
        return true;
    }

    // 문서를 바꾸지 않으므로 읽기 전용이어도 된다.
    if (action == AnimationGraphNodeAction::SetActiveState) {
        return OffersSetState(single) && args_.live->CanSetState(single);
    }

    if (action == AnimationGraphNodeAction::TogglePoseWatch) {
        return args_.watching != nullptr && args_.watching->CanToggleSelected();
    }

    if (!EditableModel()) {
        return false;
    }

    if (animation_graph_node_actions::IsMachineAction(action)) {
        Array<Guid> selected(allocator_);
        return CollectSelection(selected) && SuitsMachineAction(action, selected.View());
    }

    if (action == AnimationGraphNodeAction::RefreshPins) {
        return CanRefresh();
    }

    if (animation_graph_node_actions::RowOf(action).added != AnimationInputEntryKind::None) {
        bool canAdd = false;
        (void)ReadNodes(ShownGraph(), [&](const NodeRead& nodes) noexcept {
            auto entries = nodes.FindType(single) != nullptr
                               ? ReadAnimationInputEntries(nodes.context, nodes.Place(single))
                               : Result<AnimationInputEntries>::Failure(ErrorCode::NotFound);
            canAdd = entries && entries.Value().CanAdd();
            return Result<void>::Success();
        });
        return canAdd && IsOffered(action, single);
    }

    const SharedPtr<GraphCanvas> canvas = Canvas();
    for (const Guid& node : canvas->Selection()) {
        if (IsOffered(action, node)) {
            return true;
        }
    }

    return false;
}

bool AnimationGraphNodeActions::OffersSetState(Guid node) const noexcept {
    if (args_.live == nullptr || args_.live->TargetKind() == AnimationGraphLiveTargetKind::None) {
        return false;
    }

    // 여럿을 고르면 어느 상태인지 알 수 없다.
    const SharedPtr<GraphCanvas> canvas = Canvas();
    if (!canvas || (canvas->IsSelected(node) && !(SingleSelection() == node))) {
        return false;
    }

    bool isState = false;
    (void)ReadNodes(ShownGraph(), [&](const NodeRead& nodes) noexcept {
        const AnimationNodeType* const type = nodes.FindType(node);
        isState = type != nullptr && type->kind == AnimationNodeKind::State;
        return Result<void>::Success();
    });
    return isState;
}

bool AnimationGraphNodeActions::CanRefresh() const noexcept {
    const SharedPtr<GraphCanvas> canvas = Canvas();
    bool canRefresh = false;
    (void)ReadNodes(ShownGraph(), [&](const NodeRead& nodes) noexcept {
        for (const Guid& node : canvas->Selection()) {
            auto called = nodes.IsCall(node) ? nodes.FindAsset(node, AnimationReferenceKind::Graph)
                                             : Result<AssetId>::Success(AssetId{});
            canRefresh = canRefresh || (called && !called.Value().IsNull() &&
                                        args_.packages->Find(called.Value()) != nullptr);
        }

        return Result<void>::Success();
    });
    return canRefresh;
}

bool AnimationGraphNodeActions::SuitsMachineAction(AnimationGraphNodeAction action,
                                                   Span<const Guid> nodes) const noexcept {
    AnimationMachineSelection selection;
    (void)ReadNodes(ShownGraph(), [&](const NodeRead& read) noexcept {
        return ReadAnimationMachineSelection(read.view, read.context.catalog, read.graph.id, nodes,
                                             allocator_, selection);
    });
    switch (action) {
    case AnimationGraphNodeAction::CreateSelfTransition:
        return selection.isStates;

    case AnimationGraphNodeAction::ReverseTransition:
        return selection.isReversible;

    case AnimationGraphNodeAction::EnableTransition:
        return selection.isTransitions && selection.hasDisabled;

    case AnimationGraphNodeAction::DisableTransition:
        return selection.isTransitions && selection.hasEnabled;

    case AnimationGraphNodeAction::EditBlendGraph:
        return !(selection.blendTransition == Guid{});

    default:
        return false;
    }
}

Guid AnimationGraphNodeActions::SelectedBlendGraph() const noexcept {
    const Guid single = SingleSelection();
    AnimationMachineSelection selection;
    (void)ReadNodes(ShownGraph(), [&](const NodeRead& read) noexcept {
        return ReadAnimationMachineSelection(read.view, read.context.catalog, read.graph.id,
                                             {&single, 1}, allocator_, selection);
    });
    return selection.blendGraph;
}

void AnimationGraphNodeActions::Run(AnimationGraphNodeAction action) noexcept {
    if (!CanRun(action)) {
        return;
    }

    switch (action) {
    case AnimationGraphNodeAction::OpenAsset:
        OpenSelectedAsset();
        break;

    case AnimationGraphNodeAction::ConvertToSampleClip:
    case AnimationGraphNodeAction::ConvertToPlayClip:
    case AnimationGraphNodeAction::ConvertToSampleBlend:
    case AnimationGraphNodeAction::ConvertToPlayBlend:
        ConvertSelection(action);
        break;

    case AnimationGraphNodeAction::AddPosePin:
    case AnimationGraphNodeAction::AddCurvePin:
        AddInput(action);
        break;

    case AnimationGraphNodeAction::RefreshPins: {
        // 물음이 떠 있으면 그 답을 기다린다.
        if (asks_ || question_.IsOpen()) {
            break;
        }

        if (auto selected = CollectSelection(asked_); !selected) {
            NotifyFailed(AnimationGraphNodeActionInfoOf(action).label, selected.Error());
            break;
        }

        askedGraph_ = ShownGraph();
        RefreshAsked(false);
        break;
    }

    case AnimationGraphNodeAction::CreateSelfTransition:
    case AnimationGraphNodeAction::ReverseTransition:
    case AnimationGraphNodeAction::EnableTransition:
    case AnimationGraphNodeAction::DisableTransition:
        EditMachine(action);
        break;

    case AnimationGraphNodeAction::EditBlendGraph:
        EditBlendGraph();
        break;

    case AnimationGraphNodeAction::SetActiveState:
        (void)args_.live->SetState(SingleSelection());
        break;

    case AnimationGraphNodeAction::TogglePoseWatch:
        args_.watching->ToggleSelected();
        break;

    case AnimationGraphNodeAction::Count:
        break;
    }
}

void AnimationGraphNodeActions::EditMachine(AnimationGraphNodeAction action) noexcept {
    const TextLiteral& title = AnimationGraphNodeActionInfoOf(action).label;
    const SharedPtr<GraphViewModel> model = EditableModel();
    nodegraph::GraphIdSource* const ids = model ? model->Ids() : nullptr;
    Array<Guid> selected(allocator_);
    const Result<void> collected =
        ids != nullptr ? CollectSelection(selected) : Result<void>::Failure(ErrorCode::NotReady);
    if (!collected) {
        NotifyFailed(title, collected.Error());
        return;
    }

    (void)Edit(ShownGraph(), title,
               [&](const NodeRead& read, nodegraph::GraphCommandList& commands) noexcept {
                   const AnimationGraphNodeContext& context = read.context;
                   const Guid graph = read.graph.id;
                   if (action == AnimationGraphNodeAction::CreateSelfTransition) {
                       return BuildAnimationSelfTransitions(read.view, context.layout,
                                                            context.catalog, graph, selected.View(),
                                                            *ids, allocator_, commands);
                   }

                   if (action == AnimationGraphNodeAction::ReverseTransition) {
                       return BuildAnimationTransitionReverse(read.view, context.catalog, graph,
                                                              selected.View(), allocator_,
                                                              commands);
                   }

                   return BuildAnimationTransitionDisabled(
                       read.view, context.catalog, graph, selected.View(),
                       action == AnimationGraphNodeAction::DisableTransition, allocator_, commands);
               });
}

void AnimationGraphNodeActions::EditBlendGraph() noexcept {
    Guid graph = SelectedBlendGraph();
    if (graph == Guid{}) {
        const TextLiteral& title =
            AnimationGraphNodeActionInfoOf(AnimationGraphNodeAction::EditBlendGraph).label;
        const SharedPtr<GraphViewModel> model = EditableModel();
        nodegraph::GraphIdSource* const ids = model ? model->Ids() : nullptr;
        if (ids == nullptr) {
            NotifyFailed(title, ErrorCode::NotReady);
            return;
        }

        const Guid transition = SingleSelection();
        const bool isMade =
            Edit(ShownGraph(), title,
                 [&](const NodeRead& read, nodegraph::GraphCommandList& commands) noexcept {
                     return AppendTransitionGraph(read.view, transition, *ids, commands);
                 });
        graph = isMade ? SelectedBlendGraph() : Guid{};
    }

    if (!(graph == Guid{})) {
        args_.openGraph.Execute(graph);
    }
}

Result<AssetId> AnimationGraphNodeActions::ReadNodeAsset(Guid node) const noexcept {
    AssetId asset{};
    auto read = ReadNodes(ShownGraph(), [&](const NodeRead& nodes) noexcept {
        auto found = nodes.FindAsset(node);
        if (found) {
            asset = found.Value();
        }

        return found ? Result<void>::Success() : Result<void>::Failure(found.Error());
    });
    return read ? Result<AssetId>::Success(asset) : Result<AssetId>::Failure(read.Error());
}

void AnimationGraphNodeActions::OpenSelectedAsset() noexcept {
    const auto asset = ReadNodeAsset(SingleSelection());
    if (asset && !asset.Value().IsNull()) {
        args_.openAsset.Execute(asset.Value());
    }
}

void AnimationGraphNodeActions::ConvertSelection(AnimationGraphNodeAction action) noexcept {
    const animation_graph_node_actions::ActionRow& row =
        animation_graph_node_actions::RowOf(action);
    Array<Guid> selected(allocator_);
    if (auto collected = CollectSelection(selected); !collected) {
        NotifyFailed(row.info.label, collected.Error());
        return;
    }

    const bool isDone =
        Edit(ShownGraph(), row.info.label,
             [&](const NodeRead& nodes, nodegraph::GraphCommandList& commands) noexcept {
                 const AnimationGraphCatalog& catalog = nodes.context.catalog;
                 const Name target = catalog.FindName(row.converted);
                 for (const Guid& node : selected) {
                     if (nodes.FindType(node) == nullptr ||
                         FindAnimationNodeConversion(catalog, nodes.Find(node)->type) != target) {
                         continue;
                     }

                     auto converted =
                         BuildAnimationNodeConversion(nodes.context, nodes.Place(node), commands);
                     if (!converted) {
                         return Result<void>::Failure(converted.Error());
                     }
                 }

                 return Result<void>::Success();
             });
    // 같은 id로 다시 만든 노드가 선택에 남게 한다.
    if (const SharedPtr<GraphCanvas> canvas = Canvas(); canvas && isDone) {
        canvas->SelectNodesKeepingComments(selected.View());
    }
}

void AnimationGraphNodeActions::AddInput(AnimationGraphNodeAction action) noexcept {
    (void)Edit(ShownGraph(), AnimationGraphNodeActionInfoOf(action).label,
               [&](const NodeRead& nodes, nodegraph::GraphCommandList& commands) noexcept {
                   return AddAnimationInputEntry(nodes.context, nodes.Place(SingleSelection()),
                                                 commands);
               });
}

void AnimationGraphNodeActions::RefreshAsked(bool isConfirmed) noexcept {
    using namespace animation_graph_node_actions;
    const TextLiteral& title =
        AnimationGraphNodeActionInfoOf(AnimationGraphNodeAction::RefreshPins).label;
    bool isChanged = false;
    uint32 lost = 0;
    uint32 calls = 0;
    uint32 matched = 0;
    const auto build = [&](const NodeRead& nodes,
                           nodegraph::GraphCommandList& commands) noexcept -> Result<void> {
        for (const Guid& node : asked_) {
            if (!nodes.IsCall(node)) {
                continue;
            }

            auto called = nodes.FindAsset(node, AnimationReferenceKind::Graph);
            if (!called) {
                return Result<void>::Failure(called.Error());
            }

            // 그래프를 고르지 않았거나 열지 못한 노드는 맞출 것이 없다. 컴파일이 진단한다.
            if (called.Value().IsNull() || args_.packages->Find(called.Value()) == nullptr) {
                continue;
            }

            ++calls;
            AnimationGraphSignature signature(allocator_);
            if (auto read = args_.signatures->Resolve(*args_.packages, called.Value(), args_.asset,
                                                      *args_.nodes, signature);
                !read) {
                if (read.Error() == ErrorCode::OutOfMemory) {
                    return read;
                }

                // 읽지 못하는 그래프 하나가 나머지 노드를 막지 않는다.
                Log::Warning(LogEditorAnimation,
                             "The pins of graph node {Node} were not refreshed; the called graph "
                             "could not be read ({Error})",
                             node, ErrorCodeName(read.Error()));
                continue;
            }

            ++matched;
            auto change =
                BuildAnimationCallSync(nodes.context, nodes.Place(node), signature, commands);
            if (!change) {
                return Result<void>::Failure(change.Error());
            }

            isChanged = isChanged || change.Value().isChanged;
            lost += change.Value().lostConnections;
        }

        // 물을 것이 있으면 이번에는 실행하지 않는다.
        if (lost != 0 && !isConfirmed) {
            commands.Clear();
        }

        return Result<void>::Success();
    };
    if (!Edit(askedGraph_, title, build)) {
        return;
    }

    if (matched == 0) {
        // 묻는 동안 노드가 모두 사라졌으면 할 일도 알릴 일도 없다.
        if (calls != 0) {
            NotifyFailed(title, ErrorCode::NotFound);
        }
    } else if (!isChanged) {
        args_.notify.Execute(Text(UpToDateText), Text(), ui::NotificationCompletionState::None);
    } else if (lost != 0 && !isConfirmed) {
        questionText_ = Text::Format(LostConnectionsText, {{"Count", lost}});
        asks_ = true;
    }
}

void AnimationGraphNodeActions::Update() noexcept {
    // 고칠 수 없게 된 그래프의 물음은 뜻이 없다.
    if (NeedsUpdate() && !EditableModel()) {
        asks_ = false;
        question_.Cancel();
    }

    const SharedPtr<GraphCanvas> canvas = Canvas();
    if (!asks_ || !canvas) {
        return;
    }

    asks_ = false;
    // 물음은 Stop이 먼저 닫으므로 답이 이 객체보다 오래 살지 않는다.
    if (auto opened = question_.Open(
            *canvas, args_.shaper, AnimationGraphQuestionKind::Confirm, Move(questionText_),
            AnimationGraphQuestion::Answer::CreateRaw(this, &AnimationGraphNodeActions::OnAnswer));
        !opened) {
        NotifyFailed(AnimationGraphNodeActionInfoOf(AnimationGraphNodeAction::RefreshPins).label,
                     opened.Error());
    }
}

void AnimationGraphNodeActions::OnAnswer(ui::AppReturnType answer) noexcept {
    // 묻는 동안 노드나 불린 그래프가 바뀌었을 수 있어 명령을 다시 만든다.
    if (started_ && answer == ui::AppReturnType::Yes) {
        RefreshAsked(true);
    }
}

Result<void> AnimationGraphNodeActions::CollectMissingParameters(Guid node,
                                                                 Array<Name>& out) const noexcept {
    out.Clear();
    return ReadNodes(ShownGraph(), [&](const NodeRead& nodes) noexcept -> Result<void> {
        if (!nodes.IsCall(node)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto called = nodes.FindAsset(node, AnimationReferenceKind::Graph);
        if (!called) {
            return Result<void>::Failure(called.Error());
        }

        AnimationGraphSignature signature(allocator_);
        Array<AnimationCallParameterChoice> choices(allocator_);
        Result<void> read = args_.signatures->Resolve(*args_.packages, called.Value(), args_.asset,
                                                      *args_.nodes, signature);
        if (read) {
            read = CollectAnimationCallParameters(nodes.context, nodes.Place(node), signature,
                                                  choices);
        }

        for (const AnimationCallParameterChoice& choice : choices) {
            if (read && !choice.isPin) {
                read = out.TryPushBack(choice.name);
            }
        }

        return read;
    });
}

void AnimationGraphNodeActions::AddParameterPins(Guid node, Name parameter) noexcept {
    using namespace animation_graph_node_actions;
    Array<Name> added(allocator_);
    Result<void> collected =
        parameter.IsNone() ? CollectMissingParameters(node, added) : added.TryPushBack(parameter);
    if (!collected) {
        NotifyFailed(AddParameterPinsText, collected.Error());
        return;
    }

    (void)Edit(
        ShownGraph(), AddParameterPinsText,
        [&](const NodeRead& nodes, nodegraph::GraphCommandList& commands) noexcept -> Result<void> {
            auto called = nodes.FindAsset(node, AnimationReferenceKind::Graph);
            if (!called) {
                return Result<void>::Failure(called.Error());
            }

            AnimationGraphSignature signature(allocator_);
            if (auto read = args_.signatures->Resolve(*args_.packages, called.Value(), args_.asset,
                                                      *args_.nodes, signature);
                !read) {
                return read;
            }

            auto change = BuildAnimationCallParameters(nodes.context, nodes.Place(node), signature,
                                                       added.View(), true, commands);
            return change ? Result<void>::Success() : Result<void>::Failure(change.Error());
        });
}

bool AnimationGraphNodeActions::CanRemovePin(const GraphPinRef& pin) const noexcept {
    bool canRemove = false;
    (void)ReadNodes(EditableModel() ? ShownGraph() : Guid{}, [&](const NodeRead& nodes) noexcept {
        if (nodes.FindType(pin.node) != nullptr) {
            const AnimationGraphMemberNode place = nodes.Place(pin.node);
            const auto entries = ReadAnimationInputEntries(nodes.context, place);
            const auto entry = FindAnimationInputEntry(nodes.context, place, pin.pin);
            canRemove = entries && entries.Value().CanRemove() && entry && entry.Value();
        }

        return Result<void>::Success();
    });
    return canRemove && pin.direction == nodegraph::PinDirection::Input;
}

void AnimationGraphNodeActions::RemovePin(const GraphPinRef& pin) noexcept {
    using namespace animation_graph_node_actions;
    if (!CanRemovePin(pin)) {
        return;
    }

    const bool isCurve = IsOffered(AnimationGraphNodeAction::AddCurvePin, pin.node);
    (void)Edit(
        ShownGraph(), isCurve ? RemoveCurvePinText : RemovePosePinText,
        [&](const NodeRead& nodes, nodegraph::GraphCommandList& commands) noexcept -> Result<void> {
            const AnimationGraphMemberNode place = nodes.Place(pin.node);
            auto entry = FindAnimationInputEntry(nodes.context, place, pin.pin);
            if (!entry || !entry.Value()) {
                return Result<void>::Failure(entry ? ErrorCode::NotFound : entry.Error());
            }

            return RemoveAnimationInputEntry(nodes.context, place, *entry.Value(), commands);
        });
}

void AnimationGraphNodeActions::NotifyFailed(const TextLiteral& title,
                                             ErrorCode error) const noexcept {
    Log::Error(LogEditorAnimation, "'{Title}' failed in the animation graph {Asset} ({Error})",
               title.Source(), args_.asset, ErrorCodeName(error));
    args_.notify.ExecuteIfBound(
        Text::Format(animation_graph_node_actions::FailedText, {{"Action", Text(title)}}),
        Text::FromValue(ErrorCodeName(error)), ui::NotificationCompletionState::Fail);
}

void AnimationGraphNodeActions::AddMenuEntries(const WeakPtr<AnimationGraphNodeActions>& weak,
                                               const GraphContextMenuContext& context,
                                               const ui::CommandList& commands,
                                               ui::MenuBuilder& menu) noexcept {
    const SharedPtr<AnimationGraphNodeActions> actions = weak.Lock();
    if (!actions) {
        return;
    }

    if (context.kind == GraphContextMenuKind::Pin &&
        context.section == GraphContextMenuSections::PinActions) {
        AddPinEntry(weak, context.pin, menu);
        return;
    }

    if (context.kind != GraphContextMenuKind::Node ||
        context.section != GraphContextMenuSections::NodeActionsStart) {
        return;
    }

    for (usize index = 0; index < static_cast<usize>(AnimationGraphNodeAction::Count); ++index) {
        const auto action = static_cast<AnimationGraphNodeAction>(index);
        if (actions->IsOffered(action, context.node)) {
            menu.AddCommand(AnimationGraphNodeActionInfoOf(action).command, commands);
        }
    }

    if (actions->IsOffered(AnimationGraphNodeAction::RefreshPins, context.node)) {
        AddParameterMenu(weak, context.node, menu);
    }
}

void AnimationGraphNodeActions::AddPinEntry(const WeakPtr<AnimationGraphNodeActions>& weak,
                                            const GraphPinRef& pin,
                                            ui::MenuBuilder& menu) noexcept {
    using namespace animation_graph_node_actions;
    const SharedPtr<AnimationGraphNodeActions> actions = weak.Lock();
    AnimationInputEntryKind kind = AnimationInputEntryKind::None;
    (void)actions->ReadNodes(actions->ShownGraph(), [&](const NodeRead& nodes) noexcept {
        if (pin.direction != nodegraph::PinDirection::Input ||
            nodes.FindType(pin.node) == nullptr) {
            return Result<void>::Success();
        }

        const AnimationGraphMemberNode place = nodes.Place(pin.node);
        const auto entries = ReadAnimationInputEntries(nodes.context, place);
        const auto entry = FindAnimationInputEntry(nodes.context, place, pin.pin);
        kind = entries && entry && entry.Value() ? entries.Value().kind
                                                 : AnimationInputEntryKind::None;
        return Result<void>::Success();
    });
    if (kind == AnimationInputEntryKind::None) {
        return;
    }

    // 핀 하나가 delegate의 자리를 넘으므로 나눠 쥔다.
    auto shared = SharedPtr<GraphPinRef>::TryMake(actions->allocator_, pin);
    const bool isCurve = kind == AnimationInputEntryKind::Curve;
    if (!shared) {
        actions->NotifyFailed(isCurve ? RemoveCurvePinText : RemovePosePinText, shared.Error());
        return;
    }

    menu.AddEntry(
        Text(isCurve ? RemoveCurvePinText : RemovePosePinText),
        {.execute = Delegate<void()>::CreateLambda([weak, held = shared.Value()]() noexcept {
             if (const SharedPtr<AnimationGraphNodeActions> target = weak.Lock()) {
                 target->RemovePin(*held);
             }
         }),
         .canExecute = Delegate<bool()>::CreateLambda([weak, held = shared.Value()]() noexcept {
             const SharedPtr<AnimationGraphNodeActions> target = weak.Lock();
             return target && target->CanRemovePin(*held);
         }),
         .toolTip = Text(isCurve ? RemoveCurvePinToolTip : RemovePosePinToolTip)});
}

void AnimationGraphNodeActions::AddParameterMenu(const WeakPtr<AnimationGraphNodeActions>& weak,
                                                 Guid node, ui::MenuBuilder& menu) noexcept {
    using namespace animation_graph_node_actions;
    const SharedPtr<AnimationGraphNodeActions> actions = weak.Lock();
    Array<Name> missing(actions->allocator_);
    // 불린 그래프를 읽지 못하면 끈다.
    const Result<void> read = actions->CollectMissingParameters(node, missing);
    const bool canAdd = read && !missing.IsEmpty() && actions->EditableModel() &&
                        actions->SingleSelection() == node;
    menu.AddSubMenu(
        Text(AddParameterPinsText),
        ui::MenuFill::CreateLambda([weak, node](ui::MenuBuilder& sub) noexcept -> Result<void> {
            const SharedPtr<AnimationGraphNodeActions> target = weak.Lock();
            if (!target || !target->started_) {
                return Result<void>::Success();
            }

            Array<Name> names(target->allocator_);
            if (auto listed = target->CollectMissingParameters(node, names); !listed) {
                return listed;
            }

            const auto add = [&](const Text& label, Name parameter) noexcept -> Result<void> {
                // 이름은 delegate의 자리를 넘으므로 나눠 쥔다.
                auto held = SharedPtr<Name>::TryMake(target->allocator_, parameter);
                if (!held) {
                    return Result<void>::Failure(held.Error());
                }

                sub.AddEntry(label, {.execute = Delegate<void()>::CreateLambda(
                                         [weak, node, name = held.Value()]() noexcept {
                                             const auto adding = weak.Lock();
                                             if (adding) {
                                                 adding->AddParameterPins(node, *name);
                                             }
                                         })});
                return Result<void>::Success();
            };
            if (auto added = add(Text(AllParametersText), Name()); !added) {
                return added;
            }

            sub.AddSeparator();
            for (const Name name : names) {
                auto lease = target->args_.nodes->Names().Acquire(name);
                if (!lease) {
                    return Result<void>::Failure(lease.Error());
                }

                if (auto added = add(Text::FromValue(lease.Value().View()), name); !added) {
                    return added;
                }
            }

            return Result<void>::Success();
        }),
        {.canExecute = Delegate<bool()>::CreateLambda([canAdd]() noexcept { return canAdd; }),
         .toolTip = Text(AddParameterPinsToolTip)});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
