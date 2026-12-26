#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include <EditorMaterial/MaterialEditorIds.h>

#include "EditorMaterialLog.h"
#include "Functions/MaterialFunctionPinRename.h"
#include "GraphTools/MaterialOperatorEdit.h"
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

    const AssetEditorArgs& editor = *args.editor;
    auto nodes = UniquePtr<GraphNodeEditing>::TryMake(allocator_, allocator_, *editor.graphs,
                                                      *editor.graphCommands);
    if (!nodes) {
        return Result<void>::Failure(nodes.Error());
    }

    if (auto started = nodes.Value()->Start(editor.details.document->Id(), editor.details.object);
        !started) {
        return started;
    }

    nodes_ = Move(nodes.Value());
    nodes_->SetOnPending(
        GraphNodeEditing::PendingHandler::CreateLambda([this]() noexcept { ScheduleDetails(); }));
    nodes_->SetOnPropertyChange(GraphNodeEditing::PropertyChangeHandler::CreateLambda(
        [this](GraphNodePropertyChange& change) noexcept { return AdjustNodeEdit(change); }));
    nodes_->SetSuggestions(parameterGroups_.Get());
    // 거절된 편집은 값만 되돌아가 보이므로 알린다(MED25).
    nodes_->SetOnRejected(GraphNodeEditing::RejectedHandler::CreateLambda(
        [this, window = editor.window](StringView, const CommandResult& result) noexcept {
            NotifyNodeEditRejected(window, result);
        }));
    canvas_->SetOnSelectionChanged(
        GraphCanvas::SelectionChangedHandler::CreateLambda([this]() noexcept {
            detailsNode_ = {};
            selectionPending_ = true;
            ScheduleDetails();
        }));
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

    // 이름이 같은 파라미터 노드를 먼저 맞춘다(MED71). 그 노드의 에셋에도 샘플러 종류나 함수 핀이
    // 따라온다.
    nodegraph::GraphIdSource* ids = model_ ? model_->Ids() : nullptr;
    if (ids == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto matched = MatchSameMaterialParameters(allocator_, *nodeCatalog_, *ids, change);
        !matched) {
        return matched;
    }

    return nodeAssets_->Adjust(change);
}

void MaterialEditorWindow::ScheduleDetails() noexcept {
    if (detailsTimer_ || !docks_) {
        return;
    }

    // 통지는 배치나 편집 기록 안에서 올 수 있어 다음 프레임에 한다. 화면 트리에 붙지 않은
    // 창(시험)은 프레임이 없으므로 FlushDetails를 기다린다.
    ui::Application* app = ui::Application::Find(*docks_);
    if (app == nullptr) {
        return;
    }

    auto timer =
        app->StartFrameTimer(SharedPtr<ui::Element>(docks_),
                             Delegate<void(double)>::CreateLambda([this](double) noexcept {
                                 FlushDetails();
                                 // 콜백 안에서 놓아도 된다(다음 프레임부터 멈춘다).
                                 if (!nodes_ || (!selectionPending_ && !nodes_->HasPending())) {
                                     detailsTimer_.Reset();
                                 }
                             }));
    if (!timer) {
        Log::Error(LogEditorMaterial, "The material node details could not be updated ({Error})",
                   ErrorCodeName(timer.Error()));
        return;
    }

    detailsTimer_ = Move(timer.Value());
}

void MaterialEditorWindow::FlushDetails() noexcept {
    if (!nodes_) {
        return;
    }

    if (selectionPending_) {
        auto shown = ShowSelection();
        if (!shown && shown.Error() == ErrorCode::Busy) {
            // 대리 값을 끄는 중이거나 문서를 다른 쪽이 잡고 있다. 다음 프레임에 다시 한다. 끄는
            // 값은 그동안에도 반영한다.
            nodes_->Flush();
            return;
        }

        selectionPending_ = false;
        if (!shown) {
            Log::Error(LogEditorMaterial,
                       "The selected material nodes could not be shown in Details ({Error})",
                       ErrorCodeName(shown.Error()));
            if (auto material = ShowMaterial(); !material) {
                Log::Error(LogEditorMaterial,
                           "The material could not be shown in Details ({Error})",
                           ErrorCodeName(material.Error()));
            }
        }
    }

    nodes_->Flush();
}

Result<bool> MaterialEditorWindow::ShowInDetails(Guid graph, Span<const Guid> items,
                                                 bool comments) noexcept {
    if (auto shown = comments ? nodes_->ShowComments(graph, items) : nodes_->Show(graph, items);
        !shown) {
        return Result<bool>::Failure(shown.Error());
    }

    // 앞 대리 객체는 이미 사라졌다. 대상 바꾸기가 실패해도 다음에는 머티리얼로 돌아가야 한다.
    showingNodes_ = true;
    if (nodes_->Targets().IsEmpty()) {
        const Result<void> material = ShowMaterial();
        return material ? Result<bool>::Success(false) : Result<bool>::Failure(material.Error());
    }

    const Result<void> shown = details_.retarget.Execute({.document = &nodes_->Document(),
                                                          .commands = &nodes_->Commands(),
                                                          .objects = nodes_->Targets(),
                                                          .defaults = nodes_.Get()});
    return shown ? Result<bool>::Success(true) : Result<bool>::Failure(shown.Error());
}

Result<void> MaterialEditorWindow::ShowSelection() noexcept {
    if (detailsNode_) {
        const Guid nodes[] = {detailsNode_->node};
        const auto shown = ShowInDetails(detailsNode_->graph, nodes, false);
        if (!shown || shown.Value()) {
            return shown ? Result<void>::Success() : Result<void>::Failure(shown.Error());
        }

        // 그 노드가 사라졌다.
        detailsNode_ = {};
    }

    Array<Guid> chosen(allocator_);
    for (const Guid node : canvas_->Selection()) {
        if (auto added = chosen.TryPushBack(node); !added) {
            return added;
        }
    }

    // 결과 노드가 들어 있으면 머티리얼이다(결과 노드의 속성이 머티리얼 자신이다).
    if (!chosen.IsEmpty()) {
        auto read = canvas_->Model()->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        const nodegraph::GraphReadView view = read.Value().View();
        const nodegraph::Graph* graph = view.FindGraph(canvas_->Graph());
        for (const Guid node : chosen) {
            const nodegraph::GraphNode* found =
                graph != nullptr ? view.FindNode(*graph, node) : nullptr;
            if (found != nullptr && found->type == outputType_) {
                chosen.Clear();
                break;
            }
        }
    }

    // 노드 없이 주석만 골랐으면 주석이다(함께 골랐으면 노드 — NodeGraph 11.4.12절 GD-V100).
    const bool comments = canvas_->Selection().IsEmpty() && !canvas_->SelectedComments().IsEmpty();
    if (comments) {
        for (const Guid comment : canvas_->SelectedComments()) {
            if (auto added = chosen.TryPushBack(comment); !added) {
                return added;
            }
        }
    }

    if (chosen.IsEmpty()) {
        if (auto shown = ShowMaterial(); !shown) {
            return shown;
        }

        RevealDetails();
        return Result<void>::Success();
    }

    const auto shown = ShowInDetails(canvas_->Graph(), chosen.View(), comments);
    if (!shown) {
        return Result<void>::Failure(shown.Error());
    }

    if (shown.Value()) {
        RevealDetails();
    }

    return Result<void>::Success();
}

void MaterialEditorWindow::ShowNodeInDetails(const GraphNodePlace& place) noexcept {
    if (!nodes_ || released_) {
        return;
    }

    detailsNode_ = place;
    detailsNodeRevision_ = document_->Revision();
    selectionPending_ = true;
    ScheduleDetails();
    // 같은 묶음의 탭에서 누르므로 앞으로 가져오면 보던 표가 가려진다.
    if (docks_->IsOpen(MaterialEditorDetailsTab) && !docks_->IsActive(MaterialEditorDetailsTab)) {
        (void)docks_->FlashTab(MaterialEditorDetailsTab);
    }
}

void MaterialEditorWindow::DropMissingDetailsNode() noexcept {
    if (!detailsNode_ || !CanReadGraph() || detailsNodeRevision_ == document_->Revision()) {
        return;
    }

    auto read = model_->Read();
    if (!read) {
        // 문서를 다른 쪽이 잡고 있으면 다음 프레임에 본다.
        return;
    }

    detailsNodeRevision_ = document_->Revision();
    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* graph = view.FindGraph(detailsNode_->graph);
    if (graph != nullptr && view.FindNode(*graph, detailsNode_->node) != nullptr) {
        return;
    }

    detailsNode_ = {};
    selectionPending_ = true;
    ScheduleDetails();
}

Result<void> MaterialEditorWindow::ShowMaterial() noexcept {
    if (!showingNodes_) {
        return Result<void>::Success();
    }

    if (auto shown = details_.retarget.Execute({}); !shown) {
        return shown;
    }

    showingNodes_ = false;
    // Inspector가 손을 뗀 뒤 대리 객체를 놓는다.
    return nodes_->Show(canvas_->Graph(), {});
}

void MaterialEditorWindow::RevealDetails() noexcept {
    // 닫힌 탭은 열지 않는다. 키보드 초점은 그래프에 둔다(UE FocusDetailsPanel).
    if (!docks_->IsOpen(MaterialEditorDetailsTab) || docks_->IsActive(MaterialEditorDetailsTab)) {
        return;
    }

    if (auto activated = docks_->ActivateTab(MaterialEditorDetailsTab); !activated) {
        Log::Warning(LogEditorMaterial, "The Details tab could not be shown ({Error})",
                     ErrorCodeName(activated.Error()));
        return;
    }

    (void)docks_->FlashTab(MaterialEditorDetailsTab);
}

void MaterialEditorWindow::StopDetails() noexcept {
    detailsTimer_.Reset();
    detailsNode_ = {};
    selectionPending_ = false;
    if (canvas_) {
        canvas_->SetOnSelectionChanged({});
    }

    if (nodes_) {
        // 세부 보기가 열린 끌기를 닫으며 낼 통지가 새 예약을 걸지 않게 한다.
        nodes_->SetOnPending({});
        nodes_->SetOnRejected({});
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
    if (!expect(nodes_ && AddNodeFromMenu({}, MaterialDetailsSelfCheckNode,
                                          MaterialDetailsSelfCheckOffset),
                "a Constant3 node can be added to the material graph")) {
        return false;
    }

    // 새 노드 하나가 골라져 있다: Details는 그 노드의 속성이고 되돌리기 화살표가 없다.
    FlushDetails();
    const ObjectHandle target =
        nodes_->Targets().Size() == 1 ? nodes_->Targets()[0] : ObjectHandle{};
    EditDocument& document = nodes_->Document();
    ObjectRegistry& objects = document.History().Registry();
    PropertyPathBuffer path;
    const bool shown = showingNodes_ && !target.IsNull() &&
                       ParsePropertyPath(objects, objects.OwnerAccess(), target,
                                         MaterialDetailsSelfCheckField, path);
    if (expect(shown, "Details shows the selected Constant3 node")) {
        expect(!nodes_->Differs(target, path.View()),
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
            nodes_->Commands().SetProperty(header, targets, path.View(), value).IsSuccess();
        if (expect(written && nodes_->Differs(target, path.View()),
                   "the Constant3 colour can be changed in Details")) {
            if (context.drawFrames.IsBound() && context.capture.IsBound()) {
                expect(context.drawFrames.Execute() &&
                           context.capture.Execute(MaterialDetailsSelfCheckCapture),
                       "the node details can be captured");
            }

            const bool reset = nodes_->Reset(targets, path.View()).IsOk();
            if (expect(reset && !nodes_->Differs(target, path.View()),
                       "Reset to Default restores the new node colour")) {
                expect(canvas_->UndoEdit(), "the reset is one undo step");
                nodes_->Flush();
                expect(nodes_->Differs(target, path.View()),
                       "undo brings the changed colour back to Details");
            }

            // 끄는 동안 그래프 노드가 따라 바뀌고, 취소하면 돌아온다.
            Array<uint8> before(allocator_);
            const bool known = ReadSelectedNode(before);
            const CommandResult drag =
                nodes_->Commands().BeginInteractive(header, targets, path.View());
            if (expect(known && drag.IsSuccess(),
                       "the Constant3 colour can be dragged in Details")) {
                CommandHeader step = header;
                step.transactionId = drag.transactionId;
                value.float32 = MaterialDetailsSelfCheckDragged;
                const bool moved = nodes_->Commands().UpdateInteractive(step, value).IsSuccess();
                FlushDetails();
                expect(moved && !SelectedNodeIs(before.View()),
                       "the Constant3 node follows the dragged colour");
                const bool canceled = nodes_->Commands().CancelInteractive(step).IsSuccess();
                FlushDetails();
                expect(canceled && SelectedNodeIs(before.View()),
                       "cancelling the drag restores the Constant3 node");
            }

            expect(canvas_->UndoEdit(), "the colour change is one undo step");
            nodes_->Flush();
            expect(!nodes_->Differs(target, path.View()),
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
        const Span<const ObjectHandle> both = nodes_->Targets();
        if (expect(showingNodes_ && both.Size() == 2, "Details shows both selected nodes")) {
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
        const Span<const ObjectHandle> comments = nodes_->Targets();
        PropertyPathBuffer red;
        if (expect(showingNodes_ && comments.Size() == 1 &&
                       ParsePropertyPath(objects, objects.OwnerAccess(), comments[0],
                                         MaterialDetailsSelfCheckComment, red),
                   "Details shows the selected comment")) {
            expect(!nodes_->Differs(comments[0], red.View()),
                   "a new comment has its default colour");
            FieldValue value(allocator_);
            value.kind = ValueKind::Float32;
            value.float32 = MaterialDetailsSelfCheckValue;
            CommandHeader header;
            header.document = document.Id();
            header.expectedRevision = AnyRevision;
            expect(nodes_->Commands().SetProperty(header, comments, red.View(), value).IsSuccess(),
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
    expect(!showingNodes_ && nodes_->Targets().IsEmpty(),
           "Details shows the material while the result node is selected");
    canvas_->ClearSelection();
    FlushDetails();
    expect(!showingNodes_, "Details shows the material while nothing is selected");
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
