#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include <EditorMaterial/MaterialEditorIds.h>

#include "EditorMaterialLog.h"
#include "Functions/MaterialFunctionPinRename.h"
#include "GraphTools/MaterialOperatorEdit.h"
#include "GraphTools/MaterialPinElements.h"
#include "GraphTools/MaterialReroutes.h"
#include "MaterialNodeAssets.h"
#include "Parameters/MaterialParameterGroups.h"
#include "Parameters/MaterialSameParameters.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/GraphEditing/GraphNodeEditing.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphDetails.h>
#include <GraphView/GraphSessionModel.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/PropertyPath.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Notifications/NotificationInfo.h>

// 머티리얼 편집기 창의 Details 대상이다(Docs/Design/MaterialEditor 7.3절 6 — ME2b): 그래프에서 고른
// 노드나 주석을 보이고, 고른 것이 없거나 결과 노드면 머티리얼을 보인다.
namespace rocks::editor {

namespace {

// self-check가 고치는 값이다: Constant3의 빨강(대리 객체의 필드 경로)과 새 값.
constexpr StringView MaterialDetailsSelfCheckNode = "Constant3";
// 새 노드 자리다(패널 가운데에서 떨어진 거리). 가운데의 결과 노드와 겹치지 않아야 화면에서 주석
// 상자까지 다 보인다.
constexpr Vec2 MaterialDetailsSelfCheckOffset{280.0f, 0.0f};
// 섞인 선택에 더하는 속성 없는 노드다. 두 노드가 함께 갖는 필드는 설명뿐이다.
constexpr StringView MaterialDetailsSelfCheckOther = "Multiply";
constexpr StringView MaterialDetailsSelfCheckShared = "description";
constexpr StringView MaterialDetailsSelfCheckField = "properties.constant.r";
constexpr float MaterialDetailsSelfCheckValue = 0.75f;
// 끌기로 지나가는 값이다.
constexpr float MaterialDetailsSelfCheckDragged = 0.25f;
constexpr StringView MaterialDetailsSelfCheckCapture = "MaterialNodeDetails.ppm";
// 주석 색의 빨강과 그 화면이다.
constexpr StringView MaterialDetailsSelfCheckComment = "properties.color.r";
constexpr StringView MaterialDetailsSelfCheckCommentCapture = "MaterialCommentDetails.ppm";

// 노드 편집이 거절됐을 때의 알림이다.
constexpr TextLiteral MaterialNodeEditRejectedText =
    Loc("MaterialEditor.Details.EditRejected", "The node could not be changed");

} // namespace

void MaterialEditorWindow::NotifyNodeEditRejected(AssetEditorWindow* window,
                                                  const CommandResult& result) noexcept {
    // 자기를 다시 부르게 될 함수는 그 까닭만 알린다.
    if (NotifyRefusedCall() || window == nullptr) {
        return;
    }

    ui::NotificationInfo notice(allocator_);
    notice.text = Text(MaterialNodeEditRejectedText);
    notice.subText =
        Text::FromValue(result.issue != CommandIssue::None ? CommandIssueName(result.issue)
                                                           : ErrorCodeName(result.error));
    notice.defaultState = ui::NotificationCompletionState::Fail;
    window->Notify(Move(notice), true);
}

Result<void> MaterialEditorWindow::BuildNodeDetails(const MaterialEditorWindowArgs& args) noexcept {
    if (!details_.retarget.IsBound()) {
        // 대상을 바꾸지 못하는 세부 내용이면 늘 머티리얼을 보인다.
        Log::Warning(LogEditorMaterial,
                     "The asset details cannot change their target; the material editor shows no "
                     "node properties");
        return Result<void>::Success();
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
    wiring.canvas = canvas_;
    wiring.docks = docks_;
    wiring.tab = MaterialEditorDetailsTab;
    wiring.content = &details_;
    wiring.window = editor.window;
    // 결과 노드의 속성은 머티리얼 자신이다.
    wiring.showsNode = GraphDetailsArgs::ShowsNodeCheck::CreateLambda(
        [this](const nodegraph::GraphNode& node) noexcept { return node.type != outputType_; });
    wiring.propertyChange = GraphNodeEditing::PropertyChangeHandler::CreateLambda(
        [this](GraphNodePropertyChange& change) noexcept { return AdjustNodeEdit(change); });
    wiring.rejected = GraphDetailsArgs::RejectedHandler::CreateLambda(
        [this, window = editor.window](const CommandResult& result) noexcept {
            NotifyNodeEditRejected(window, result);
        });
    if (auto started = details.Value()->Start(Move(wiring)); !started) {
        return started;
    }

    nodeDetails_ = Move(details.Value());
    nodeDetails_->Nodes()->SetSuggestions(parameterGroups_.Get());
    canvas_->SetOnSelectionChanged(GraphCanvas::SelectionChangedHandler::CreateLambda(
        [this]() noexcept { nodeDetails_->OnSelectionChanged(); }));
    return Result<void>::Success();
}

Result<void> MaterialEditorWindow::AdjustNodeEdit(GraphNodePropertyChange& change) noexcept {
    if (auto named = KeepRerouteNamesUnique(allocator_, change); !named) {
        return named;
    }

    if (auto named = KeepFunctionPinNamesUnique(allocator_, *nodeCatalog_, change); !named) {
        return named;
    }

    if (auto fitted = FitMaterialOperatorInputs(allocator_, *nodeCatalog_, change); !fitted) {
        return fitted;
    }

    nodegraph::GraphIdSource* ids = model_ ? model_->Ids() : nullptr;
    if (ids == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto kept = KeepPinElementsDistinct(allocator_, *nodeCatalog_, *ids, change); !kept) {
        return kept;
    }

    // 이름이 같은 파라미터 노드를 먼저 맞춘다(MED71). 그 노드의 에셋에도 샘플러 종류나 함수 핀이
    // 따라온다.
    if (auto matched = MatchSameMaterialParameters(allocator_, *nodeCatalog_, *ids, change);
        !matched) {
        return matched;
    }

    return nodeAssets_->Adjust(change);
}

GraphNodeEditing* MaterialEditorWindow::NodeDetails() const noexcept {
    return nodeDetails_ ? nodeDetails_->Nodes() : nullptr;
}

bool MaterialEditorWindow::IsShowingNodes() const noexcept {
    return nodeDetails_ && nodeDetails_->ShowsNodes();
}

void MaterialEditorWindow::FlushDetails() noexcept {
    if (nodeDetails_) {
        nodeDetails_->Flush();
    }
}

void MaterialEditorWindow::ShowNodeInDetails(const GraphNodePlace& place) noexcept {
    if (nodeDetails_ && !released_) {
        detailsNodeRevision_ = document_->Revision();
        nodeDetails_->ShowNode(place);
    }
}

void MaterialEditorWindow::DropMissingDetailsNode() noexcept {
    if (!nodeDetails_ || !CanReadGraph() || detailsNodeRevision_ == document_->Revision()) {
        return;
    }

    // 문서를 다른 쪽이 잡고 있으면 다음 프레임에 본다.
    if (nodeDetails_->DropMissingNode()) {
        detailsNodeRevision_ = document_->Revision();
    }
}

void MaterialEditorWindow::StopDetails() noexcept {
    if (canvas_) {
        canvas_->SetOnSelectionChanged({});
    }

    if (nodeDetails_) {
        nodeDetails_->Stop();
    }
}

bool MaterialEditorWindow::ReadSelectedNode(Array<uint8>& out) const noexcept {
    out.Clear();
    const OrderedSet<Guid>& selection = canvas_->Selection();
    auto read = canvas_->Model()->Read();
    if (!read || selection.Count() != 1) {
        return false;
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* graph = view.FindGraph(canvas_->Graph());
    const nodegraph::GraphNode* found =
        graph != nullptr ? view.FindNode(*graph, *selection.begin()) : nullptr;
    return found != nullptr && out.TryAppend(found->properties.bytes.View()).IsOk();
}

bool MaterialEditorWindow::SelectedNodeIs(Span<const uint8> bytes) const noexcept {
    Array<uint8> current(allocator_);
    if (!ReadSelectedNode(current) || current.Size() != bytes.Size()) {
        return false;
    }

    for (usize index = 0; index < bytes.Size(); ++index) {
        if (current[index] != bytes[index]) {
            return false;
        }
    }

    return true;
}

bool MaterialEditorWindow::SelfCheckNodeDetails(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material node details self check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    canvas_->ClearSelection();
    if (!expect(nodeDetails_ && AddNodeFromMenu({}, MaterialDetailsSelfCheckNode,
                                                MaterialDetailsSelfCheckOffset),
                "a Constant3 node can be added to the material graph")) {
        return false;
    }

    // 새 노드 하나가 골라져 있다: Details는 그 노드의 속성이고 되돌리기 화살표가 없다.
    FlushDetails();
    const ObjectHandle target =
        NodeDetails()->Targets().Size() == 1 ? NodeDetails()->Targets()[0] : ObjectHandle{};
    EditDocument& document = NodeDetails()->Document();
    ObjectRegistry& objects = document.History().Registry();
    PropertyPathBuffer path;
    const bool shown = IsShowingNodes() && !target.IsNull() &&
                       ParsePropertyPath(objects, objects.OwnerAccess(), target,
                                         MaterialDetailsSelfCheckField, path);
    if (expect(shown, "Details shows the selected Constant3 node")) {
        expect(!NodeDetails()->Differs(target, path.View()),
               "a new Constant3 node has its default colour");

        // 색을 바꾸면 undo 하나가 남고 되돌리기가 기준값으로 돌린다(역시 undo 하나).
        FieldValue value(allocator_);
        value.kind = ValueKind::Float32;
        value.float32 = MaterialDetailsSelfCheckValue;
        CommandHeader header;
        header.document = document.Id();
        header.expectedRevision = AnyRevision;
        const ObjectHandle targets[] = {target};
        const bool written =
            NodeDetails()->Commands().SetProperty(header, targets, path.View(), value).IsSuccess();
        if (expect(written && NodeDetails()->Differs(target, path.View()),
                   "the Constant3 colour can be changed in Details")) {
            if (context.drawFrames.IsBound() && context.capture.IsBound()) {
                expect(context.drawFrames.Execute() &&
                           context.capture.Execute(MaterialDetailsSelfCheckCapture),
                       "the node details can be captured");
            }

            const bool reset = NodeDetails()->Reset(targets, path.View()).IsOk();
            if (expect(reset && !NodeDetails()->Differs(target, path.View()),
                       "Reset to Default restores the new node colour")) {
                expect(canvas_->UndoEdit(), "the reset is one undo step");
                NodeDetails()->Flush();
                expect(NodeDetails()->Differs(target, path.View()),
                       "undo brings the changed colour back to Details");
            }

            // 끄는 동안 그래프 노드가 따라 바뀌고, 취소하면 돌아온다.
            Array<uint8> before(allocator_);
            const bool known = ReadSelectedNode(before);
            const CommandResult drag =
                NodeDetails()->Commands().BeginInteractive(header, targets, path.View());
            if (expect(known && drag.IsSuccess(),
                       "the Constant3 colour can be dragged in Details")) {
                CommandHeader step = header;
                step.transactionId = drag.transactionId;
                value.float32 = MaterialDetailsSelfCheckDragged;
                const bool moved =
                    NodeDetails()->Commands().UpdateInteractive(step, value).IsSuccess();
                FlushDetails();
                expect(moved && !SelectedNodeIs(before.View()),
                       "the Constant3 node follows the dragged colour");
                const bool canceled = NodeDetails()->Commands().CancelInteractive(step).IsSuccess();
                FlushDetails();
                expect(canceled && SelectedNodeIs(before.View()),
                       "cancelling the drag restores the Constant3 node");
            }

            expect(canvas_->UndoEdit(), "the colour change is one undo step");
            NodeDetails()->Flush();
            expect(!NodeDetails()->Differs(target, path.View()),
                   "undo brings the default colour back to Details");
        }
    }

    // 종류가 다른 노드를 함께 고르면 대상은 둘이고 함께 갖는 필드는 설명뿐이다.
    const OrderedSet<Guid>& selection = canvas_->Selection();
    const Guid first = selection.Count() == 1 ? *selection.begin() : Guid{};
    if (expect(AddNodeFromMenu({}, MaterialDetailsSelfCheckOther) && selection.Count() == 1,
               "a Multiply node can be added to the material graph")) {
        const Guid mixed[] = {first, *selection.begin()};
        canvas_->SetSelection(mixed);
        FlushDetails();
        const Span<const ObjectHandle> both = NodeDetails()->Targets();
        if (expect(IsShowingNodes() && both.Size() == 2, "Details shows both selected nodes")) {
            usize described = 0;
            usize coloured = 0;
            for (const ObjectHandle node : both) {
                PropertyPathBuffer shared;
                described += ParsePropertyPath(objects, objects.OwnerAccess(), node,
                                               MaterialDetailsSelfCheckShared, shared)
                                 ? 1u
                                 : 0u;
                PropertyPathBuffer own;
                coloured += ParsePropertyPath(objects, objects.OwnerAccess(), node,
                                              MaterialDetailsSelfCheckField, own)
                                ? 1u
                                : 0u;
            }

            expect(described == both.Size() && coloured == 1,
                   "different nodes share only the description");
        }

        expect(canvas_->UndoEdit(), "one undo removes the Multiply node of the details check");
    }

    // 주석만 고르면 주석의 속성이다. 색을 바꾸면 상자가 따라 바뀐다(undo 하나).
    const Guid framed[] = {first};
    canvas_->SetSelection(framed);
    if (expect(canvas_->CreateComment(), "a comment can be created around the selected node")) {
        // 이름 칸은 초점을 잃으면 닫힌다(글을 바꾸지 않았으므로 undo가 없다).
        if (ui::Application* app = ui::Application::Find(*docks_); app != nullptr) {
            (void)app->SetFocus(0, *canvas_);
        }

        FlushDetails();
        const Span<const ObjectHandle> comments = NodeDetails()->Targets();
        PropertyPathBuffer red;
        if (expect(IsShowingNodes() && comments.Size() == 1 &&
                       ParsePropertyPath(objects, objects.OwnerAccess(), comments[0],
                                         MaterialDetailsSelfCheckComment, red),
                   "Details shows the selected comment")) {
            expect(!NodeDetails()->Differs(comments[0], red.View()),
                   "a new comment has its default colour");
            FieldValue value(allocator_);
            value.kind = ValueKind::Float32;
            value.float32 = MaterialDetailsSelfCheckValue;
            CommandHeader header;
            header.document = document.Id();
            header.expectedRevision = AnyRevision;
            expect(NodeDetails()
                       ->Commands()
                       .SetProperty(header, comments, red.View(), value)
                       .IsSuccess(),
                   "the comment colour can be changed in Details");
            if (context.drawFrames.IsBound() && context.capture.IsBound()) {
                expect(context.drawFrames.Execute() &&
                           context.capture.Execute(MaterialDetailsSelfCheckCommentCapture),
                       "the comment details can be captured");
            }

            expect(canvas_->UndoEdit(), "the comment colour change is one undo step");
        }

        expect(canvas_->UndoEdit(), "one undo removes the comment of the details check");
        // 사라진 주석은 다음 배치에서 선택에서 빠진다.
        if (context.drawFrames.IsBound()) {
            expect(context.drawFrames.Execute() && canvas_->SelectedComments().IsEmpty(),
                   "the removed comment leaves the selection");
        }
    }

    expect(canvas_->UndoEdit(), "one undo removes the Constant3 node of the details check");

    // 결과 노드가 든 선택과 빈 선택은 머티리얼이다.
    canvas_->SelectAll();
    FlushDetails();
    expect(!IsShowingNodes() && NodeDetails()->Targets().IsEmpty(),
           "Details shows the material while the result node is selected");
    canvas_->ClearSelection();
    FlushDetails();
    expect(!IsShowingNodes(), "Details shows the material while nothing is selected");
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
