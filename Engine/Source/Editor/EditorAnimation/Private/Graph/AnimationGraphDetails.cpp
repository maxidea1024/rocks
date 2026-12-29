#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphDetails.h"

#include "../AssetObject.h"
#include "../EditorAnimationLog.h"
#include "AnimationGraphAssetLayout.h"
#include "AnimationGraphAssetMatch.h"
#include "AnimationGraphNodeLayout.h"
#include "AnimationGraphSignatures.h"
#include "Members/AnimationGraphMembersView.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/Nodes/AnimationTransitionMode.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphNodeEdits.h>
#include <AnimationGraphTools/AnimationGraphSignature.h>
#include <AnimationGraphTools/AnimationTransitionGraph.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/GraphEditing/GraphNodeEditing.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphDetails.h>
#include <GraphView/GraphNodeNameText.h>
#include <GraphView/GraphViewModel.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphNodeName.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Docking/DockManager.h>

namespace rocks::editor {

namespace animation_graph_details {

constexpr StringView NameField = "name";
constexpr StringView GraphField = "graph";
constexpr StringView ModeField = "mode";

constexpr TextLiteral RecursiveCallText =
    Loc("AnimationGraphEditor.Details.RecursiveCall", "An animation graph cannot call itself");
constexpr TextLiteral UnreadableGraphText =
    Loc("AnimationGraphEditor.Details.UnreadableGraph",
        "The animation graph could not be read; see the log");
constexpr TextLiteral NoBlendGraphText =
    Loc("AnimationGraphEditor.Details.NoBlendGraph",
        "The graph that blends the two states could not be created; see the log");

// 속성 Record의 name만 바꾼다.
Result<void> WriteName(const AnimationNodeType& type, StringView name, Allocator& allocator,
                       Array<uint8>& properties) noexcept {
    auto reader = OpenAnimationNodeProperties(type, properties.View(), allocator);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    nodegraph::NodePropertyWriter writer(allocator, type.properties());
    const StringView changed[] = {NameField};
    auto written = writer.CopyFieldsExcept(reader.Value(), changed);
    written = written ? writer.WriteText(NameField, name) : Move(written);
    if (!written) {
        return written;
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    properties = Move(bytes.Value());
    return Result<void>::Success();
}

Result<AssetId> ReadCalledGraph(const AnimationNodeType& type, Span<const uint8> properties,
                                Allocator& allocator) noexcept {
    auto reader = OpenAnimationNodeProperties(type, properties, allocator);
    if (!reader) {
        return Result<AssetId>::Failure(reader.Error());
    }

    const auto graph = reader.Value().ReadGuid(GraphField, Guid{});
    return graph ? Result<AssetId>::Success(AssetId{graph.Value()})
                 : Result<AssetId>::Failure(graph.Error());
}

// 전이의 섞는 방식이 Custom인지다.
Result<bool> IsCustomBlend(const AnimationNodeType& type, Span<const uint8> properties,
                           Allocator& allocator) noexcept {
    auto reader = OpenAnimationNodeProperties(type, properties, allocator);
    if (!reader) {
        return Result<bool>::Failure(reader.Error());
    }

    const auto mode = reader.Value().ReadInteger(
        ModeField, static_cast<int64>(AnimationTransitionMode::Standard));
    return mode ? Result<bool>::Success(mode.Value() ==
                                        static_cast<int64>(AnimationTransitionMode::Custom))
                : Result<bool>::Failure(mode.Error());
}

// 바꾸기 전 문서의 노드다. 없으면 null이다.
const nodegraph::GraphNode* FindNode(const GraphNodePropertyChange& change,
                                     const GraphNodePlace& place) noexcept {
    const nodegraph::Graph* const graph = change.view.FindGraph(place.graph);
    return graph != nullptr ? change.view.FindNode(*graph, place.node) : nullptr;
}

} // namespace animation_graph_details

AnimationGraphDetails::AnimationGraphDetails(Allocator& allocator) noexcept
    : allocator_(allocator), lists_(allocator), cells_(allocator) {
}

AnimationGraphDetails::~AnimationGraphDetails() noexcept {
    Release();
}

Result<void> AnimationGraphDetails::Initialize() noexcept {
    auto nodeLayout = SharedPtr<AnimationGraphNodeLayout>::TryMake(allocator_, allocator_);
    if (!nodeLayout) {
        return Result<void>::Failure(nodeLayout.Error());
    }

    auto assetLayout = SharedPtr<AnimationGraphAssetLayout>::TryMake(allocator_, allocator_);
    if (!assetLayout) {
        return Result<void>::Failure(assetLayout.Error());
    }

    nodeLayout_ = Move(nodeLayout.Value());
    assetLayout_ = Move(assetLayout.Value());
    layouts_[0] = nodeLayout_->MakeLayout();
    layouts_[1] = assetLayout_->MakeLayout();
    return Result<void>::Success();
}

Span<const InspectorInstanceLayout> AnimationGraphDetails::Layouts() const noexcept {
    return nodeLayout_ ? Span<const InspectorInstanceLayout>(layouts_, LayoutCount)
                       : Span<const InspectorInstanceLayout>();
}

Result<void> AnimationGraphDetails::Start(AnimationGraphDetailsArgs&& args) noexcept {
    if (!nodeLayout_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (details_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.editor == nullptr || args.editor->details.document == nullptr ||
        args.packages == nullptr || args.nodes == nullptr || args.signatures == nullptr ||
        !args.model || !args.canvas || !args.members) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto details = UniquePtr<GraphDetails>::TryMake(allocator_, allocator_);
    if (!details) {
        return Result<void>::Failure(details.Error());
    }

    const AssetEditorArgs& editor = *args.editor;
    GraphDetailsArgs wiring;
    wiring.graphs = editor.graphs;
    wiring.commands = editor.graphCommands;
    wiring.document = editor.details.document->Id();
    wiring.object = editor.details.object;
    wiring.canvas = args.canvas;
    wiring.docks = args.docks;
    wiring.tab = AnimationGraphEditorDetailsTab;
    wiring.content = args.content;
    wiring.window = editor.window;
    wiring.fallback =
        GraphDetailsArgs::FallbackNode::CreateLambda([this]() noexcept { return MemberNode(); });
    wiring.propertyChange = GraphNodeEditing::PropertyChangeHandler::CreateLambda(
        [this](GraphNodePropertyChange& change) noexcept { return OnPropertyChange(change); });
    wiring.rejectReason = GraphDetailsArgs::RejectReason::CreateLambda(
        [this](const CommandResult&) noexcept { return TakeRejectReason(); });
    if (auto started = details.Value()->Start(Move(wiring)); !started) {
        return started;
    }

    details_ = Move(details.Value());
    object_ = editor.details.object;
    args_ = Move(args);
    // 창을 짓는 동안만 사는 재료다.
    args_.editor = nullptr;
    args_.content = nullptr;
    lists_.Start({.packages = args_.packages,
                  .nodes = args_.nodes,
                  .model = args_.model,
                  .object = object_});
    details_->Nodes()->SetSuggestions(&lists_);
    nodeLayout_->Start({.packages = args_.packages,
                        .nodes = args_.nodes,
                        .signatures = args_.signatures,
                        .shown = details_->Nodes(),
                        .lists = &lists_,
                        .cells = &cells_,
                        .model = args_.model,
                        .members = args_.members,
                        .asset = args_.asset,
                        .notify = Move(args_.notify),
                        .openSlotManager = Move(args_.openSlotManager),
                        .openGraph = Move(args_.openGraph),
                        .editBlendGraph = Move(args_.editBlendGraph)});
    assetLayout_->Start({.packages = args_.packages,
                         .names = &args_.nodes->Names(),
                         .cells = &cells_,
                         .members = args_.members,
                         .asset = args_.asset,
                         .object = object_});
    running_ = true;
    return Result<void>::Success();
}

void AnimationGraphDetails::Stop() noexcept {
    running_ = false;
    cells_.Clear();
    if (details_) {
        details_->Stop();
    }
}

void AnimationGraphDetails::Release() noexcept {
    Stop();
    if (nodeLayout_) {
        nodeLayout_->Release();
    }

    if (assetLayout_) {
        assetLayout_->Release();
    }

    details_.Reset();
    for (InspectorInstanceLayout& layout : layouts_) {
        layout = {};
    }

    nodeLayout_.Reset();
    assetLayout_.Reset();
    lists_.Stop();
    args_ = {};
    object_ = {};
}

// ---- 고른 것 ----

void AnimationGraphDetails::OnGraphSelectionChanged() noexcept {
    if (details_) {
        details_->OnSelectionChanged();
    }
}

void AnimationGraphDetails::SetCanvas(const SharedPtr<GraphCanvas>& canvas) noexcept {
    if (details_) {
        args_.canvas = canvas;
        details_->SetCanvas(canvas);
    }
}

GraphDetailsNode AnimationGraphDetails::MemberNode() const noexcept {
    const AnimationGraphMember* const member =
        args_.members ? args_.members->Model().Find(args_.members->SelectedKey()) : nullptr;
    // 주 그래프와 파라미터에는 노드가 없다. 에셋의 배치가 파라미터를 보인다.
    return member != nullptr
               ? GraphDetailsNode{.graph = member->place.graph, .node = member->place.node}
               : GraphDetailsNode{};
}

bool AnimationGraphDetails::NeedsUpdate() const noexcept {
    return running_ &&
           (args_.members->SelectedKey() != shownMember_ ||
            (details_->ShowsNodes() ? nodeLayout_->NeedsSync() : assetLayout_->NeedsSync()));
}

void AnimationGraphDetails::Update() noexcept {
    if (!running_) {
        return;
    }

    if (const uint64 member = args_.members->SelectedKey(); member != shownMember_) {
        shownMember_ = member;
        details_->OnSelectionChanged();
    }

    // 보이지 않는 배치를 맞추면 보이는 줄을 다시 짓게 된다.
    if (details_->ShowsNodes()) {
        nodeLayout_->Sync();
    } else {
        assetLayout_->Sync();
    }
}

// ---- 고친 값 ----

Text AnimationGraphDetails::TakeRejectReason() noexcept {
    Text reason = Move(rejectReason_);
    rejectReason_ = Text();
    return reason;
}

Result<void> AnimationGraphDetails::OnPropertyChange(GraphNodePropertyChange& change) noexcept {
    rejectReason_ = Text();
    for (GraphNodePropertyEdit& edit : change.nodes) {
        auto adjusted = AdjustName(change, edit);
        adjusted = adjusted ? AdjustCall(change, edit) : Move(adjusted);
        adjusted = adjusted ? AdjustBlend(change, edit) : Move(adjusted);
        if (!adjusted) {
            return adjusted;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphDetails::AdjustName(GraphNodePropertyChange& change,
                                               GraphNodePropertyEdit& edit) noexcept {
    using namespace animation_graph_details;
    const nodegraph::GraphNode* const node = FindNode(change, edit.place);
    const AnimationNodeType* const type =
        node != nullptr ? args_.nodes->Catalog().Find(node->type) : nullptr;
    if (type == nullptr) {
        // 주석이나 이 카탈로그에 없는 종류다.
        return Result<void>::Success();
    }

    String before(allocator_);
    const auto hasName = nodegraph::ReadGraphNodeName(change.view, *node, allocator_, before);
    if (!hasName || !hasName.Value()) {
        return hasName ? Result<void>::Success() : Result<void>::Failure(hasName.Error());
    }

    String name(allocator_);
    {
        auto reader = OpenAnimationNodeProperties(*type, edit.properties.View(), allocator_);
        if (!reader) {
            return Result<void>::Failure(reader.Error());
        }

        const auto text = reader.Value().ReadText(NameField);
        auto copied = text ? name.TryAssign(text.Value()) : Result<void>::Failure(text.Error());
        if (!copied) {
            return copied;
        }
    }

    if (name.View() == before.View()) {
        return Result<void>::Success();
    }

    // 이 노드의 이름을 쓰는 명령도 들어간다. 뒤따르는 속성 쓰기가 같은 이름을 덮어쓴다.
    const auto check = nodegraph::BuildGraphNodeRename(
        change.view, edit.place.graph, edit.place.node, name.View(), allocator_, change.before);
    if (!check) {
        return Result<void>::Failure(check.Error());
    }

    if (!check.Value().IsValid()) {
        rejectReason_ = NodeNameIssueText(check.Value());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView trimmed = name.View().TrimAscii();
    return trimmed == name.View() ? Result<void>::Success()
                                  : WriteName(*type, trimmed, allocator_, edit.properties);
}

Result<void> AnimationGraphDetails::AdjustCall(GraphNodePropertyChange& change,
                                               GraphNodePropertyEdit& edit) noexcept {
    using namespace animation_graph_details;
    const nodegraph::GraphNode* const node = FindNode(change, edit.place);
    const AnimationNodeType* const type =
        node != nullptr ? args_.nodes->Catalog().Find(node->type) : nullptr;
    if (type == nullptr || type->kind != AnimationNodeKind::CallGraph) {
        return Result<void>::Success();
    }

    const auto before = ReadCalledGraph(*type, node->properties.bytes.View(), allocator_);
    const auto after = ReadCalledGraph(*type, edit.properties.View(), allocator_);
    if (!before || !after) {
        return Result<void>::Failure(before ? after.Error() : before.Error());
    }

    // 그래프를 비우면 핀을 그대로 둔다. 다시 고르면 선이 남는다.
    const AssetId called = after.Value();
    if (called == before.Value() || called.IsNull()) {
        return Result<void>::Success();
    }

    auto fitted = FitCall(called, change, edit);
    if (!fitted && rejectReason_.IsEmpty()) {
        Log::Error(LogEditorAnimation,
                   "The animation graph {Asset} chosen for a node of {Graph} could not be used "
                   "({Error})",
                   called, args_.asset, ErrorCodeName(fitted.Error()));
        rejectReason_ = Text(UnreadableGraphText);
    }

    return fitted;
}

Result<void> AnimationGraphDetails::AdjustBlend(GraphNodePropertyChange& change,
                                                const GraphNodePropertyEdit& edit) noexcept {
    using namespace animation_graph_details;
    const nodegraph::GraphNode* const node = FindNode(change, edit.place);
    const AnimationNodeType* const type =
        node != nullptr ? args_.nodes->Catalog().Find(node->type) : nullptr;
    if (type == nullptr || type->kind != AnimationNodeKind::StateTransition) {
        return Result<void>::Success();
    }

    const auto before = IsCustomBlend(*type, node->properties.bytes.View(), allocator_);
    const auto after = IsCustomBlend(*type, edit.properties.View(), allocator_);
    if (!before || !after) {
        return Result<void>::Failure(before ? after.Error() : before.Error());
    }

    if (before.Value() || !after.Value()) {
        return Result<void>::Success();
    }

    nodegraph::GraphIdSource* const ids = args_.model->Ids();
    auto added = ids != nullptr
                     ? AppendTransitionGraph(change.view, edit.place.node, *ids, change.after)
                     : Result<void>::Failure(ErrorCode::NotReady);
    if (added || added.Error() == ErrorCode::AlreadyExists) {
        // 앞서 만든 그래프가 남아 있으면 그것을 쓴다.
        return Result<void>::Success();
    }

    Log::Error(LogEditorAnimation,
               "The blend graph of a transition in the animation graph {Asset} could not be "
               "created ({Error})",
               args_.asset, ErrorCodeName(added.Error()));
    rejectReason_ = Text(NoBlendGraphText);
    return added;
}

Result<void> AnimationGraphDetails::FitCall(AssetId called, GraphNodePropertyChange& change,
                                            GraphNodePropertyEdit& edit) noexcept {
    using namespace animation_graph_details;
    EditorPackageSet& packages = *args_.packages;
    const auto calls = CallsAnimationGraph(packages, called, args_.asset, allocator_);
    if (!calls) {
        return Result<void>::Failure(calls.Error());
    }

    if (calls.Value()) {
        rejectReason_ = Text(RecursiveCallText);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 부르는 쪽(GraphNodeEditing)이 이 그래프의 객체를 빌려 쥐고 있다. 여기서 여는 것은 다른
    // 패키지뿐이고 등록부는 객체를 옮기지 않으므로 change.view는 그대로 유효하다.
    if (auto opened = OpenAssetObject(packages, called); !opened) {
        return Result<void>::Failure(opened.Error());
    }

    AnimationGraphSignature signature(allocator_);
    if (auto resolved =
            args_.signatures->Resolve(packages, called, args_.asset, *args_.nodes, signature);
        !resolved) {
        return resolved;
    }

    // 색인은 저장된 관계만 안다. 서명은 저장하지 않은 편집도 본다.
    if (signature.recursive) {
        rejectReason_ = Text(RecursiveCallText);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return ReadObject<AnimationGraph>(
        packages.Registry(), packages.Access(), object_, [&](const AnimationGraph& graph) noexcept {
            const AnimationGraphNodeContext context{change.view.Document(), graph.layout,
                                                    args_.nodes->Catalog(), args_.nodes->Names(),
                                                    allocator_};
            const auto changed =
                BuildAnimationCallGraphChange(context, {edit.place.graph, edit.place.node},
                                              signature, edit.properties, change.before);
            return changed ? Result<void>::Success() : Result<void>::Failure(changed.Error());
        });
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
