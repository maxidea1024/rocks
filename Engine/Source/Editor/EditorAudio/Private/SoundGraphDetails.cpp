#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphDetails.h"

#include "EditorAudioLog.h"
#include "Members/SoundGraphMemberNameText.h"
#include "Members/SoundGraphMembersView.h"
#include "SoundGraphNodeLayout.h"
#include "SoundGraphPatchGathering.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorAudio/SoundGraphEditorIds.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/GraphEditing/GraphNodeEditing.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphDetails.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <SoundGraphTools/SoundGraphMemberEdits.h>
#include <SoundGraphTools/SoundGraphMembers.h>
#include <SoundGraphTools/SoundGraphNodeEdits.h>
#include <SoundGraphTools/SoundGraphNodeRegistry.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>
#include <ToolElements/Docking/DockManager.h>

namespace rocks::editor {

namespace {

using soundgraph::SoundDocumentNodeType;
using soundgraph::SoundDocumentRole;
using soundgraph::SoundGraphMember;
using soundgraph::SoundGraphMemberEditContext;
using soundgraph::SoundGraphMemberList;
using soundgraph::SoundGraphMemberNameReject;
using soundgraph::SoundGraphMemberNode;

constexpr TextLiteral ChangeTypeTitle =
    Loc("SoundGraphEditor.Members.Edit.ChangeType", "Change Member Type");
constexpr TextLiteral UnreadablePatchText =
    Loc("SoundGraphEditor.Details.UnreadablePatch", "The patch could not be read; see the log");

bool HasNode(Span<const SoundGraphMemberNode> nodes, const GraphDetailsNode& node) noexcept {
    for (const SoundGraphMemberNode& each : nodes) {
        if (each.graph == node.graph && each.node == node.node) {
            return true;
        }
    }

    return false;
}

} // namespace

SoundGraphDetails::SoundGraphDetails(Allocator& allocator) noexcept : allocator_(allocator) {
}

SoundGraphDetails::~SoundGraphDetails() noexcept {
    Release();
}

Result<void> SoundGraphDetails::Initialize(const soundgraph::SoundGraphNodeRegistry& nodes,
                                           bool patch) noexcept {
    SoundGraphNodeLayoutArgs args;
    args.catalog = &nodes.Catalog();
    args.patch = patch;
    args.canEdit = Delegate<bool()>::CreateLambda([this]() noexcept { return CanEdit(); });
    args.setType = Delegate<bool(soundgraph::SoundPinType)>::CreateLambda(
        [this](soundgraph::SoundPinType type) noexcept { return ChangeType(type); });
    auto layout = SharedPtr<SoundGraphNodeLayout>::TryMake(allocator_, allocator_, Move(args));
    if (!layout) {
        return Result<void>::Failure(layout.Error());
    }

    layout_ = Move(layout.Value());
    return Result<void>::Success();
}

Span<const InspectorInstanceLayout> SoundGraphDetails::Layouts() const noexcept {
    return layout_ ? layout_->Layouts() : Span<const InspectorInstanceLayout>();
}

Result<void> SoundGraphDetails::Start(const SoundGraphDetailsArgs& args) noexcept {
    if (!layout_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (details_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.editor == nullptr || args.editor->details.document == nullptr || !args.members ||
        args.target.packages == nullptr || args.target.nodes == nullptr || !args.target.model) {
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
    wiring.tab = SoundGraphEditorDetailsTab;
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

    args_ = args;
    // 창을 짓는 동안만 사는 재료다.
    args_.editor = nullptr;
    details_ = Move(details.Value());
    return Result<void>::Success();
}

void SoundGraphDetails::Stop() noexcept {
    if (details_) {
        details_->Stop();
    }
}

void SoundGraphDetails::Release() noexcept {
    Stop();
    details_ = nullptr;
    layout_.Reset();
    args_ = {};
}

void SoundGraphDetails::OnGraphSelectionChanged() noexcept {
    if (details_) {
        details_->OnSelectionChanged();
    }
}

void SoundGraphDetails::OnMembersChanged() noexcept {
    const GraphDetailsNode member = MemberNode();
    if (member.graph == memberGraph_ && member.node == memberNode_) {
        return;
    }

    memberGraph_ = member.graph;
    memberNode_ = member.node;
    OnGraphSelectionChanged();
}

void SoundGraphDetails::Update() noexcept {
    if (layout_ && args_.target.model) {
        layout_->Sync();
    }
}

bool SoundGraphDetails::CanEdit() const noexcept {
    return args_.target.model && !args_.target.model->IsReadOnly();
}

GraphDetailsNode SoundGraphDetails::MemberNode() const noexcept {
    if (!args_.members) {
        return {};
    }

    const Span<const SoundGraphMemberNode> nodes =
        args_.members->Model().NodesOf(args_.members->SelectedKey());
    return nodes.IsEmpty() ? GraphDetailsNode{}
                           : GraphDetailsNode{.graph = nodes[0].graph, .node = nodes[0].node};
}

bool SoundGraphDetails::ShowsAny(Span<const SoundGraphMemberNode> nodes) const noexcept {
    if (!args_.canvas) {
        return false;
    }

    bool selected = false;
    for (const Guid node : args_.canvas->Selection()) {
        selected = true;
        if (HasNode(nodes, {.graph = args_.canvas->Graph(), .node = node})) {
            return true;
        }
    }

    return !selected && HasNode(nodes, MemberNode());
}

bool SoundGraphDetails::ChangeType(soundgraph::SoundPinType type) noexcept {
    if (!CanEdit()) {
        return false;
    }

    return EditSoundGraph(
        args_.target, allocator_, "change the type of a member", Text(ChangeTypeTitle),
        SoundGraphEditBuilder::CreateLambda([this, type](const SoundGraphEditing& edit) noexcept {
            const SoundGraphMemberEditContext& context = edit.context;
            SoundGraphMemberList list(context.allocator);
            if (auto collected = soundgraph::CollectSoundGraphMembers(
                    context.view.Document(), context.catalog, context.allocator, list);
                !collected) {
                return collected;
            }

            // 이름이 같아도 값이나 활성 상태가 다르면 다른 멤버다. 보이는 노드의 것을 모두 바꾼다.
            bool found = false;
            for (const SoundGraphMember& member : list.members) {
                const Span<const SoundGraphMemberNode> nodes = list.NodesOf(member);
                if (!ShowsAny(nodes)) {
                    continue;
                }

                found = true;
                if (auto changed = soundgraph::ChangeSoundGraphMemberType(
                        context, nodes, type, edit.layout, edit.commands);
                    !changed) {
                    return changed;
                }
            }

            return found ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotFound);
        }));
}

Text SoundGraphDetails::TakeRejectReason() noexcept {
    Text reason = Move(rejectReason_);
    rejectReason_ = Text();
    return reason;
}

Result<void> SoundGraphDetails::OnPropertyChange(GraphNodePropertyChange& change) noexcept {
    rejectReason_ = Text();
    if (change.nodes.IsEmpty()) {
        return Result<void>::Success();
    }

    // 고른 노드는 모두 캔버스가 보이는 그래프의 것이다.
    const Guid graph = change.nodes[0].place.graph;
    EditorPackageSet& packages = *args_.target.packages;
    const ObjectAccessContext access = packages.Access();
    const SoundGraphMemberEditContext context{.view = change.view,
                                              .catalog = args_.target.nodes->Catalog(),
                                              .registry = packages.Registry(),
                                              .access = access,
                                              .allocator = allocator_,
                                              .patch = args_.target.patch};
    Array<soundgraph::SoundNodePropertyEdit> edits(allocator_);
    for (const GraphNodePropertyEdit& edit : change.nodes) {
        if (edit.place.graph != graph) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added =
                edits.TryPushBack({.node = edit.place.node, .properties = edit.properties.View()});
            !added) {
            return added;
        }
    }

    SoundGraphMemberNameReject reject = SoundGraphMemberNameReject::None;
    if (auto shared = soundgraph::ShareSoundGraphMemberEdits(context, graph, edits.View(),
                                                             change.after, reject);
        !shared) {
        rejectReason_ = SoundGraphMemberNameRejectText(reject);
        return shared;
    }

    for (GraphNodePropertyEdit& edit : change.nodes) {
        if (auto adjusted = AdjustPatch(context, change, edit); !adjusted) {
            return adjusted;
        }
    }

    return Result<void>::Success();
}

Result<void> SoundGraphDetails::AdjustPatch(const SoundGraphMemberEditContext& context,
                                            GraphNodePropertyChange& change,
                                            GraphNodePropertyEdit& edit) noexcept {
    const nodegraph::Graph* graph = change.view.FindGraph(edit.place.graph);
    const nodegraph::GraphNode* node =
        graph != nullptr ? change.view.FindNode(*graph, edit.place.node) : nullptr;
    const SoundDocumentNodeType* type =
        node != nullptr ? context.catalog.Find(node->type) : nullptr;
    if (type == nullptr || type->role != SoundDocumentRole::Patch) {
        return Result<void>::Success();
    }

    auto before = soundgraph::ReadSoundPatchId(node->properties.bytes.View(), allocator_);
    auto after = soundgraph::ReadSoundPatchId(edit.properties.View(), allocator_);
    if (!before || !after) {
        return Result<void>::Failure(before ? after.Error() : before.Error());
    }

    const Guid patch = after.Value();
    if (patch == before.Value()) {
        return Result<void>::Success();
    }

    EditorPackageSet& packages = *args_.target.packages;
    soundgraph::SoundGraphPatchSources patches(allocator_);
    if (patch != Guid{}) {
        const Span<const Guid> roots(&patch, 1);
        if (args_.target.patch) {
            auto recursive = CallsSoundGraphPatch(packages.Index(), roots, args_.asset, allocator_);
            if (!recursive) {
                return Result<void>::Failure(recursive.Error());
            }

            if (recursive.Value()) {
                rejectReason_ = Text(RecursivePatchText);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        // 부르는 쪽(GraphNodeEditing)이 이 그래프의 객체를 빌려 쥐고 있다. 여기서 여닫는 것은 다른
        // 패키지뿐이고, 등록부는 객체를 옮기지 않으며 닫기는 그 패키지의 객체만 본다. 그래서
        // change.view는 그대로 유효하다.
        AssetDiagnostic failure;
        if (auto gathered = GatherSoundGraphPatches(packages, roots, allocator_, patches, failure);
            !gathered) {
            Log::Error(LogEditorAudio, "The chosen patch {Asset} could not be read ({Error})",
                       AssetId{failure.asset}, ErrorCodeName(gathered.Error()));
            rejectReason_ = Text(UnreadablePatchText);
            return gathered;
        }

        // 색인은 저장된 관계만 안다. 모은 문서에는 저장하지 않은 편집도 있다.
        if (args_.target.patch && patches.Find(args_.asset.value) != nullptr) {
            rejectReason_ = Text(RecursivePatchText);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto changed = soundgraph::ChangeSoundGraphPatch(context, edit.place.graph, edit.place.node,
                                                     patch, patches, change.before);
    if (!changed) {
        Log::Error(LogEditorAudio,
                   "The pins of the chosen patch {Asset} could not be used ({Error})",
                   AssetId{patch}, ErrorCodeName(changed.Error()));
        rejectReason_ = Text(UnreadablePatchText);
        return Result<void>::Failure(changed.Error());
    }

    edit.properties = Move(changed.Value());
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
