#include "GraphGestureRules.h"
#include "GraphViewClipboard.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <Localization/Loc.h>
#include <NodeGraphTools/GraphPaste.h>
#include <NodeGraphTools/GraphReconnect.h>
#include <NodeGraphTools/GraphText.h>

// 캔버스 편집 명령이다(Docs/Design/NodeGraph 11.4.8절 NG5f1 GD-V61–GD-V68 — 범위 명령 목록,
// 조각 JSON 클립보드의 Copy·Cut·Paste·Duplicate, Undo·Redo, NG5f2 GD-V72 GraphEditor 목록).

namespace rocks::editor {

namespace {

constexpr TextLiteral EditPasteTitle = Loc("GraphView.Edit.Paste", "Paste");
constexpr TextLiteral EditCutTitle = Loc("GraphView.Edit.Cut", "Cut");
constexpr TextLiteral EditDuplicateTitle = Loc("GraphView.Edit.Duplicate", "Duplicate");
constexpr TextLiteral EditDeleteAndReconnectTitle =
    Loc("GraphView.Edit.DeleteAndReconnect", "Delete and Reconnect");

// 조각 JSON 형식 이름이다(켜짐 질의는 이 글만 찾는다, GD-V64).
constexpr StringView EditFragmentMarker = nodegraph::GraphFragmentFormatName;

// 등록 종류가 capability를 허락하는지다(등록되지 않은 자리 노드는 허락 — CopyGraphFragment·
// mutator 규칙과 같다).
bool EditAllows(const nodegraph::NodeTypeRegistry& registry, Name domain,
                const nodegraph::GraphNode& node, nodegraph::NodeCapabilities capability) noexcept {
    const nodegraph::RegisteredNodeType* type = registry.FindNodeType(domain, node.type);
    return type == nullptr || nodegraph::HasCapability(type->descriptor.capabilities, capability);
}

GraphEditResult EditFailure(ErrorCode error) noexcept {
    GraphEditResult result;
    result.status = CommandStatus::Failed;
    result.error = error;
    return result;
}

} // namespace

Result<void> GraphCanvas::SetCommands(const ui::CommandSet* generic,
                                      const ui::CommandSet* graphEditor,
                                      const ui::BindingManager* bindings) noexcept {
    commands_ = SharedPtr<ui::CommandList>();
    graphEditorCommands_ = SharedPtr<ui::CommandList>();
    if (generic == nullptr || bindings == nullptr) {
        return Result<void>::Success();
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *generic, *bindings);
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    GraphCanvas* self = this;
    const auto map = [&](Guid id, auto execute, auto enabled) noexcept -> Result<void> {
        // 셋에 없는 명령은 그 명령만 뺀다(키·메뉴 항목이 빠진다 — 원인을 남긴다).
        if (generic->Find(id) == nullptr) {
            Log::Warning(LogGraphView, "A graph canvas found no generic command {Command} to map",
                         id);
            return Result<void>::Success();
        }

        return list.Value()->Map(id, {.execute = Delegate<void()>::CreateLambda(execute),
                                      .canExecute = Delegate<bool()>::CreateLambda(enabled)});
    };

    // 몸짓·bracket 중의 Undo·Redo는 받아서 버린다(위로 넘기면 셸 창 목록의 Generic Undo가 다른
    // 문서를 되돌린다 — UE UTransBuffer::CanUndo도 진행 중 transaction이면 거부, GD-V61).
    Result<void> mapped = map(
        GenericUndoCommand,
        [self]() noexcept {
            if (self->EditBusy()) {
                Log::Info(LogGraphView,
                          "A graph canvas ignored {Action} while a graph edit is in progress",
                          "undo");
                return;
            }

            (void)self->UndoEdit();
        },
        [self]() noexcept { return self->EditBusy() || self->CanUndoEdit(); });
    if (mapped) {
        mapped = map(
            GenericRedoCommand,
            [self]() noexcept {
                if (self->EditBusy()) {
                    Log::Info(LogGraphView,
                              "A graph canvas ignored {Action} while a graph edit is in progress",
                              "redo");
                    return;
                }

                (void)self->RedoEdit();
            },
            [self]() noexcept { return self->EditBusy() || self->CanRedoEdit(); });
    }

    if (mapped) {
        mapped = map(
            GenericDeleteCommand,
            [self]() noexcept {
                const GraphEditResult deleted = self->DeleteSelection();
                if (!deleted.IsSuccess()) {
                    Log::Warning(
                        LogGraphView,
                        "A graph canvas could not delete its selection ({Error}, issue {Issue})",
                        ErrorCodeName(deleted.error), static_cast<uint32>(deleted.issue));
                }
            },
            [self]() noexcept { return self->CanDeleteSelection(); });
    }

    if (mapped) {
        mapped = map(
            GenericDuplicateCommand, [self]() noexcept { (void)self->DuplicateSelection(); },
            [self]() noexcept { return self->CanDuplicateSelection(); });
    }

    if (mapped) {
        mapped = map(
            GenericCutCommand, [self]() noexcept { (void)self->CutSelection(); },
            [self]() noexcept { return self->CanCutSelection(); });
    }

    if (mapped) {
        mapped = map(
            GenericCopyCommand, [self]() noexcept { (void)self->CopySelection(); },
            [self]() noexcept { return self->CanCopySelection(); });
    }

    if (mapped) {
        mapped = map(
            GenericPasteCommand, [self]() noexcept { (void)self->PasteClipboard(); },
            [self]() noexcept { return self->CanPasteClipboard(); });
    }

    if (mapped) {
        mapped = map(
            GenericRenameCommand, [self]() noexcept { (void)self->RenameSelectedComment(); },
            [self]() noexcept { return self->CanRenameComment(); });
    }

    if (mapped) {
        // 몸짓 중에는 처리하지 않는다(marquee 미리보기가 놓을 때 결과를 덮는다).
        mapped = map(
            GenericSelectAllCommand, [self]() noexcept { self->SelectAll(); },
            [self]() noexcept { return self->leftGesture_ == LeftGesture::None; });
    }

    if (!mapped) {
        return mapped;
    }

    commands_ = Move(list.Value());
    if (graphEditor == nullptr) {
        Log::Info(LogGraphView, "A graph canvas has no graph editor command set; Delete and "
                                "Reconnect keys are unavailable");
        return Result<void>::Success();
    }

    auto graphList =
        SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *graphEditor, *bindings);
    if (!graphList) {
        commands_ = SharedPtr<ui::CommandList>();
        return Result<void>::Failure(graphList.Error());
    }

    if (graphEditor->Find(GraphDeleteAndReconnectCommand) == nullptr) {
        Log::Warning(LogGraphView, "A graph canvas found no graph editor command {Command} to map",
                     GraphDeleteAndReconnectCommand);
    } else if (auto reconnect = graphList.Value()->Map(
                   GraphDeleteAndReconnectCommand,
                   {.execute = Delegate<void()>::CreateLambda(
                        [self]() noexcept { (void)self->DeleteSelectionAndReconnect(); }),
                    .canExecute = Delegate<bool()>::CreateLambda(
                        [self]() noexcept { return self->CanDeleteSelection(); })});
               !reconnect) {
        commands_ = SharedPtr<ui::CommandList>();
        return reconnect;
    }

    if (graphEditor->Find(GraphCreateCommentCommand) == nullptr) {
        Log::Warning(LogGraphView, "A graph canvas found no graph editor command {Command} to map",
                     GraphCreateCommentCommand);
    } else if (auto comment = graphList.Value()->Map(
                   GraphCreateCommentCommand,
                   {.execute = Delegate<void()>::CreateLambda(
                        [self]() noexcept { self->CreateCommentFromKey(); }),
                    .canExecute = Delegate<bool()>::CreateLambda(
                        [self]() noexcept { return self->CanCreateComment(); })});
               !comment) {
        commands_ = SharedPtr<ui::CommandList>();
        return comment;
    }

    // 정리 명령(11.4.9절 GD-V81)이다.
    if (auto arranged = MapArrangeCommands(*graphEditor, *graphList.Value()); !arranged) {
        commands_ = SharedPtr<ui::CommandList>();
        return arranged;
    }

    // 보기 북마크(11.4.14절 GD-V120)다.
    if (auto jumps = MapQuickJumpCommands(*graphEditor, *graphList.Value()); !jumps) {
        commands_ = SharedPtr<ui::CommandList>();
        return jumps;
    }

    // 그래프 이동(11.4.20절 GD-V157)이다.
    if (auto navigation = MapNavigationCommands(*graphEditor, *graphList.Value()); !navigation) {
        commands_ = SharedPtr<ui::CommandList>();
        return navigation;
    }

    graphEditorCommands_ = Move(graphList.Value());
    return Result<void>::Success();
}

void GraphCanvas::SetClipboard(const GraphCanvasClipboard& clipboard) noexcept {
    clipboard_ = clipboard;
    if (clipboard_.text == nullptr) {
        Log::Info(LogGraphView,
                  "A graph canvas has no clipboard text context; copy and paste are unavailable");
    }
}

ui::Platform GraphCanvas::ClipboardPlatform() const noexcept {
    ui::Platform platform = clipboard_.platform;
    const ui::Platform system = GraphViewClipboard();
    if (platform.readClipboardText == nullptr) {
        platform.readClipboardText = system.readClipboardText;
    }

    if (platform.writeClipboardText == nullptr) {
        platform.writeClipboardText = system.writeClipboardText;
    }

    return platform;
}

Vec2 GraphCanvas::PastePoint() const noexcept {
    return pastePoint_ ? *pastePoint_ : view_.PanelToGraph(GetGeometry().size * 0.5f);
}

bool GraphCanvas::EditBusy() const noexcept {
    return leftGesture_ != LeftGesture::None ||
           (model_.Get() != nullptr && model_->InteractionOwner() != nullptr);
}

bool GraphCanvas::EditIdle() const noexcept {
    return model_.Get() != nullptr && !model_->IsReadOnly() && !EditBusy();
}

void GraphCanvas::ScanSelection(bool& copyable, bool& cuttable, bool& deletable) const noexcept {
    copyable = false;
    cuttable = false;
    deletable = false;
    if (model_.Get() == nullptr || (selection_.IsEmpty() && commentSelection_.IsEmpty())) {
        return;
    }

    // 주석은 언제나 복사하고 지울 수 있다(GD-V97).
    if (!commentSelection_.IsEmpty()) {
        copyable = true;
        cuttable = true;
        deletable = true;
        return;
    }

    auto read = model_->Read();
    if (!read) {
        return;
    }

    const nodegraph::GraphDocument& document = read.Value().Document();
    const nodegraph::NodeTypeRegistry& registry = read.Value().Registry();
    const nodegraph::Graph* graph = read.Value().View().FindGraph(graph_);
    if (graph == nullptr) {
        return;
    }

    for (const nodegraph::GraphNode& node : graph->nodes) {
        if (!selection_.Contains(node.id)) {
            continue;
        }

        const bool copies =
            EditAllows(registry, document.domain, node, nodegraph::NodeCapabilities::CanDuplicate);
        const bool deletes =
            EditAllows(registry, document.domain, node, nodegraph::NodeCapabilities::CanDelete);
        copyable = copyable || copies;
        cuttable = cuttable || (copies && deletes);
        deletable = deletable || deletes;
    }
}

bool GraphCanvas::EditReady(StringView action, bool needsEdit, bool clipboard) const noexcept {
    if (model_.Get() == nullptr) {
        Log::Info(LogGraphView, "A graph canvas cannot {Action} without an open model", action);
        return false;
    }

    if (needsEdit && model_->IsReadOnly()) {
        Log::Info(LogGraphView, "A graph canvas cannot {Action} in a read-only graph", action);
        return false;
    }

    if (clipboard && clipboard_.text == nullptr) {
        Log::Info(LogGraphView, "A graph canvas has no clipboard text context to {Action}", action);
        return false;
    }

    // 몸짓·bracket 중이면 할 것이 없다(로그 없음 — 명령은 꺼져 있다).
    return !needsEdit || !EditBusy();
}

bool GraphCanvas::CanCopySelection() const noexcept {
    if (clipboard_.text == nullptr || model_.Get() == nullptr) {
        return false;
    }

    bool copyable = false;
    bool cuttable = false;
    bool deletable = false;
    ScanSelection(copyable, cuttable, deletable);
    return copyable;
}

bool GraphCanvas::CanCutSelection() const noexcept {
    if (clipboard_.text == nullptr || !EditIdle()) {
        return false;
    }

    bool copyable = false;
    bool cuttable = false;
    bool deletable = false;
    ScanSelection(copyable, cuttable, deletable);
    return cuttable;
}

bool GraphCanvas::CanPasteClipboard() const noexcept {
    if (clipboard_.text == nullptr || !EditIdle()) {
        return false;
    }

    // 표지만 본다(해석은 실행 때 — GD-V64). 읽기 실패는 꺼짐이고 원인을 남긴다(키 경로는 실행이
    // 없으므로 여기서 — 켜짐 질의는 자주 불리므로 같은 오류는 한 번만).
    const ui::Platform platform = ClipboardPlatform();
    if (platform.readClipboardText == nullptr) {
        return false;
    }

    String text(allocator_);
    if (auto loaded = platform.readClipboardText(text); !loaded) {
        if (!pasteProbeError_ || *pasteProbeError_ != loaded.Error()) {
            Log::Warning(LogGraphView,
                         "A graph canvas could not read the clipboard to check for a graph "
                         "fragment ({Error})",
                         ErrorCodeName(loaded.Error()));
            pasteProbeError_ = loaded.Error();
        }

        return false;
    }

    pasteProbeError_.Reset();
    return text.View().Contains(EditFragmentMarker, StringComparison::CaseSensitive);
}

bool GraphCanvas::CanDuplicateSelection() const noexcept {
    return EditIdle() && CanCopySelection();
}

bool GraphCanvas::CanDeleteSelection() const noexcept {
    if (!EditIdle()) {
        return false;
    }

    bool copyable = false;
    bool cuttable = false;
    bool deletable = false;
    ScanSelection(copyable, cuttable, deletable);
    return deletable;
}

bool GraphCanvas::CanUndoEdit() const noexcept {
    return EditIdle() && model_->CanUndo();
}

bool GraphCanvas::CanRedoEdit() const noexcept {
    return EditIdle() && model_->CanRedo();
}

bool GraphCanvas::CaptureSelection(nodegraph::GraphFragment& fragment) noexcept {
    Array<Guid> comments(allocator_);
    if (auto collected = CollectSelectedComments(comments); !collected) {
        Log::Warning(LogGraphView, "A graph canvas could not collect comments to copy ({Error})",
                     ErrorCodeName(collected.Error()));
        return false;
    }

    return CaptureNodes(graph_, selection_, comments.View(), fragment);
}

bool GraphCanvas::CaptureNodes(Guid from, const OrderedSet<Guid>& picked, Span<const Guid> comments,
                               nodegraph::GraphFragment& fragment) noexcept {
    Array<Guid> nodes(allocator_);
    auto read = model_->Read();
    if (!read) {
        Log::Warning(LogGraphView, "A graph canvas could not read its model to copy ({Error})",
                     ErrorCodeName(read.Error()));
        return false;
    }

    const nodegraph::GraphDocument& document = read.Value().Document();
    const nodegraph::NodeTypeRegistry& registry = read.Value().Registry();
    const nodegraph::Graph* graph = read.Value().View().FindGraph(from);
    if (graph == nullptr) {
        return false;
    }

    // 그래프 순서로 모은다(결정적). 복제 금지 종류는 뺀다(UE CanDuplicateNode).
    for (const nodegraph::GraphNode& node : graph->nodes) {
        if (!picked.Contains(node.id) || !EditAllows(registry, document.domain, node,
                                                     nodegraph::NodeCapabilities::CanDuplicate)) {
            continue;
        }

        if (auto pushed = nodes.TryPushBack(Guid(node.id)); !pushed) {
            Log::Warning(LogGraphView, "A graph canvas could not collect nodes to copy ({Error})",
                         ErrorCodeName(pushed.Error()));
            return false;
        }
    }

    if (nodes.IsEmpty() && comments.IsEmpty()) {
        return false;
    }

    auto copied =
        nodegraph::CopyGraphFragment(document, &read.Value().Layout(), registry, from, nodes.View(),
                                     comments, clipboard_.sourceAsset, fragment);
    if (!copied) {
        Log::Warning(LogGraphView, "A graph canvas could not copy {Count} nodes ({Error})",
                     static_cast<uint64>(nodes.Size()), ErrorCodeName(copied.Error()));
        return false;
    }

    return true;
}

bool GraphCanvas::WriteFragment(const nodegraph::GraphFragment& fragment) noexcept {
    StringBuilder<> text(allocator_);
    if (auto written = nodegraph::WriteGraphFragmentJson(*clipboard_.text, fragment, {}, text);
        !written) {
        Log::Warning(LogGraphView, "A graph canvas could not write the copied nodes ({Error})",
                     ErrorCodeName(written.Error()));
        return false;
    }

    const ui::Platform platform = ClipboardPlatform();
    if (platform.writeClipboardText == nullptr) {
        Log::Warning(LogGraphView, "A graph canvas has no clipboard to write the copied nodes to");
        return false;
    }

    if (auto stored = platform.writeClipboardText(text.View()); !stored) {
        Log::Warning(LogGraphView, "A graph canvas could not write the clipboard ({Error})",
                     ErrorCodeName(stored.Error()));
        return false;
    }

    return true;
}

bool GraphCanvas::ReadFragment(nodegraph::GraphFragment& fragment) noexcept {
    const ui::Platform platform = ClipboardPlatform();
    if (platform.readClipboardText == nullptr) {
        Log::Warning(LogGraphView, "A graph canvas has no clipboard to paste from");
        return false;
    }

    String text(allocator_);
    if (auto loaded = platform.readClipboardText(text); !loaded) {
        Log::Warning(LogGraphView, "A graph canvas could not read the clipboard ({Error})",
                     ErrorCodeName(loaded.Error()));
        return false;
    }

    if (!text.View().Contains(EditFragmentMarker, StringComparison::CaseSensitive)) {
        Log::Info(LogGraphView, "The clipboard holds no graph fragment to paste");
        return false;
    }

    nodegraph::GraphTextDiagnostics diagnostics(allocator_);
    auto parsed =
        nodegraph::ReadGraphFragmentJson(*clipboard_.text, text.View(), fragment, diagnostics);
    if (parsed) {
        return true;
    }

    if (parsed.Error() != ErrorCode::InvalidArgument) {
        Log::Warning(LogGraphView, "A graph canvas could not read the pasted fragment ({Error})",
                     ErrorCodeName(parsed.Error()));
        return false;
    }

    if (diagnostics.items.IsEmpty()) {
        Log::Info(LogGraphView, "The clipboard text is not a graph fragment");
        return false;
    }

    const nodegraph::GraphTextDiagnostic& first = diagnostics.items[0];
    Log::Info(LogGraphView,
              "The clipboard text is not a graph fragment ({Code} at {Line}:{Column}: {Message})",
              nodegraph::GraphTextCodeName(first.code), first.line, first.column,
              first.message.View());
    return false;
}

bool GraphCanvas::PasteFragment(const nodegraph::GraphFragment& fragment, Vec2 graphPoint,
                                const Text& title) noexcept {
    // 노드 위치 평균이 붙이는 점에 오게 옮기고 옮김 양을 격자에 맞춘다(UE PasteNodesHere — 노드
    // 사이 상대 자리를 지킨다, GD-V64). 왼쪽 위는 BuildPasteCommands와 같이 노드·주석에서 본다.
    Vec2 sum{};
    usize count = 0;
    Optional<Vec2> topLeft;
    const auto include = [&](Vec2 position, bool averaged) noexcept {
        if (averaged) {
            sum = sum + position;
            ++count;
        }

        topLeft = topLeft ? Vec2{position.x < topLeft->x ? position.x : topLeft->x,
                                 position.y < topLeft->y ? position.y : topLeft->y}
                          : position;
    };
    for (const nodegraph::GraphFragmentNode& node : fragment.nodes) {
        include(node.layout.position, true);
    }

    for (const nodegraph::CommentBox& comment : fragment.comments) {
        include(comment.position, fragment.nodes.IsEmpty());
    }

    if (count == 0 || !topLeft) {
        Log::Info(LogGraphView, "The graph fragment has nothing to paste");
        return false;
    }

    const Vec2 average = sum * (1.0f / static_cast<float>(count));
    const Vec2 shift = SnapToGraphGrid(graphPoint - average);
    const nodegraph::GraphPasteOptions options{
        .targetAsset = clipboard_.sourceAsset, .graph = graph_, .position = *topLeft + shift};
    nodegraph::GraphIdSource* ids = model_->Ids();
    if (ids == nullptr) {
        Log::Warning(LogGraphView, "A graph canvas has no id source to paste nodes");
        return false;
    }

    nodegraph::GraphPasteResult result(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            Log::Warning(LogGraphView, "A graph canvas could not read its model to paste ({Error})",
                         ErrorCodeName(read.Error()));
            return false;
        }

        if (!(fragment.domain == read.Value().Document().domain)) {
            Log::Info(LogGraphView, "The graph fragment belongs to another graph domain");
            return false;
        }

        auto built = nodegraph::BuildPasteCommands(fragment, read.Value().Document(),
                                                   read.Value().Registry(), options, *ids, result);
        if (!built) {
            Log::Warning(LogGraphView, "A graph canvas could not build the paste ({Error})",
                         ErrorCodeName(built.Error()));
            return false;
        }
    }

    // 바깥 간선을 잇지 않은 것은 붙여넣기의 정상 결과라(UE도 조각 밖 연결을 버린다 — schema가
    // 허락할 때만 잇는다) Info다. 그 밖에 뺀 노드·간선은 Warning이다(GD-V64).
    for (const nodegraph::GraphDiagnostic& diagnostic : result.diagnostics.items) {
        if (diagnostic.code ==
            static_cast<uint32>(nodegraph::GraphPasteCode::ExternalEdgeDropped)) {
            Log::Info(LogGraphView,
                      "Paste did not reconnect an outside link of graph node {Node}: {Message}",
                      diagnostic.node, diagnostic.message.View());
            continue;
        }

        Log::Warning(LogGraphView,
                     "Paste left out part of graph node {Node} (code {Code}): {Message}",
                     diagnostic.node, diagnostic.code, diagnostic.message.View());
    }

    if (result.commands.Size() == 0) {
        Log::Info(LogGraphView, "Nothing from the graph fragment could be pasted");
        return false;
    }

    // 통지 처리기가 모델·그래프를 바꿀 수 있어 쥐고 실행한다(ChooseAction과 같다).
    const SharedPtr<GraphViewModel> model = model_;
    const Guid target = graph_;
    const GraphEditResult executed = model->Execute(result.commands, title);
    if (!executed.IsSuccess()) {
        Log::Warning(LogGraphView, "A graph canvas could not paste nodes ({Error}, issue {Issue})",
                     ErrorCodeName(executed.error), static_cast<uint32>(executed.issue));
        return false;
    }

    if (model_.Get() != model.Get() || graph_ != target) {
        return true;
    }

    // 붙인 노드와 주석만 선택한다(UE).
    Array<Guid> pasted(allocator_);
    Array<Guid> pastedComments(allocator_);
    Result<void> reserved = pasted.TryReserve(result.nodes.Size());
    if (reserved) {
        reserved = pastedComments.TryReserve(result.comments.Size());
    }

    if (!reserved) {
        Log::Warning(LogGraphView, "A graph canvas could not select the pasted nodes ({Error})",
                     ErrorCodeName(reserved.Error()));
        return true;
    }

    // 예약했으므로 실패하지 않는다.
    for (const nodegraph::GraphIdMapping& mapping : result.nodes) {
        (void)pasted.TryPushBack(Guid(mapping.to));
    }

    for (const nodegraph::GraphIdMapping& mapping : result.comments) {
        (void)pastedComments.TryPushBack(Guid(mapping.to));
    }

    SetSelection(pasted.View(), pastedComments.View());
    return true;
}

bool GraphCanvas::CopySelection() noexcept {
    if (!EditReady("copy", false, true)) {
        return false;
    }

    nodegraph::GraphFragment fragment(allocator_);
    return CaptureSelection(fragment) && WriteFragment(fragment);
}

bool GraphCanvas::CopyNode(Guid graph, Guid node) noexcept {
    if (!EditReady("copy a node", false, true)) {
        return false;
    }

    OrderedSet<Guid> only(allocator_);
    if (auto added = only.Add(node); !added) {
        Log::Warning(LogGraphView, "A graph canvas could not copy node {Node} ({Error})", node,
                     ErrorCodeName(added.Error()));
        return false;
    }

    nodegraph::GraphFragment fragment(allocator_);
    return CaptureNodes(graph, only, {}, fragment) && WriteFragment(fragment);
}

void GraphCanvas::SetOnPreparePaste(PreparePasteHandler&& handler) noexcept {
    onPreparePaste_ = Move(handler);
}

void GraphCanvas::SetOnConfirmDelete(ConfirmDeleteHandler&& handler) noexcept {
    onConfirmDelete_ = Move(handler);
}

bool GraphCanvas::AsksBeforeDelete(DeleteKind kind, Span<const Guid> doomed,
                                   Guid pressed) noexcept {
    // 고칠 수 없으면 묻지 않는다. 지우는 길이 까닭을 알린다.
    if (deleteConfirmed_ || !onConfirmDelete_.IsBound() || doomed.IsEmpty() ||
        model_->IsReadOnly() || EditBusy()) {
        return false;
    }

    return onConfirmDelete_.Execute(
        doomed, Delegate<void()>::CreateLambda(
                    [this, kind, pressed]() noexcept { RunConfirmedDelete(kind, pressed); }));
}

void GraphCanvas::RunConfirmedDelete(DeleteKind kind, Guid pressed) noexcept {
    // 묻는 사이에 창이 모델을 뗐을 수 있다.
    if (model_.Get() == nullptr) {
        return;
    }

    deleteConfirmed_ = true;
    GraphEditResult deleted;
    switch (kind) {
    case DeleteKind::Selection:
        deleted = DeleteSelection();
        break;
    case DeleteKind::Cut:
        (void)CutSelection();
        break;
    case DeleteKind::Reconnect:
        // 실패의 까닭은 그 길이 남긴다.
        (void)DeleteSelectionAndReconnect();
        break;
    case DeleteKind::Pressed:
        DeletePressedNode(pressed);
        break;
    }

    deleteConfirmed_ = false;
    if (!deleted.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not delete its selection ({Error}, issue {Issue})",
                     ErrorCodeName(deleted.error), static_cast<uint32>(deleted.issue));
    }
}

bool GraphCanvas::CutSelection() noexcept {
    if (!EditReady("cut", true, true)) {
        return false;
    }

    // 지울 노드는 복제할 수 있고 지울 수 있는 선택 노드다(UE DeleteSelectedDuplicatableNodes).
    Array<Guid> doomed(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            Log::Warning(LogGraphView, "A graph canvas could not read its model to cut ({Error})",
                         ErrorCodeName(read.Error()));
            return false;
        }

        const nodegraph::GraphDocument& document = read.Value().Document();
        const nodegraph::NodeTypeRegistry& registry = read.Value().Registry();
        const nodegraph::Graph* graph = read.Value().View().FindGraph(graph_);
        if (graph == nullptr) {
            return false;
        }

        for (const nodegraph::GraphNode& node : graph->nodes) {
            if (!selection_.Contains(node.id) ||
                !EditAllows(registry, document.domain, node,
                            nodegraph::NodeCapabilities::CanDuplicate) ||
                !EditAllows(registry, document.domain, node,
                            nodegraph::NodeCapabilities::CanDelete)) {
                continue;
            }

            if (auto pushed = doomed.TryPushBack(Guid(node.id)); !pushed) {
                Log::Warning(LogGraphView,
                             "A graph canvas could not collect nodes to cut ({Error})",
                             ErrorCodeName(pushed.Error()));
                return false;
            }
        }
    }

    Array<Guid> comments(allocator_);
    if (auto collected = CollectSelectedComments(comments); !collected) {
        Log::Warning(LogGraphView, "A graph canvas could not collect comments to cut ({Error})",
                     ErrorCodeName(collected.Error()));
        return false;
    }

    if (doomed.IsEmpty() && comments.IsEmpty()) {
        return false;
    }

    // 클립보드에 쓰지 못하면 지우지 않는다(노드를 잃지 않게).
    nodegraph::GraphFragment fragment(allocator_);
    if (!CaptureSelection(fragment) || !WriteFragment(fragment)) {
        return false;
    }

    // 클립보드에는 썼으므로 할 일은 있었다.
    if (AsksBeforeDelete(DeleteKind::Cut, doomed.View())) {
        return true;
    }

    nodegraph::GraphCommandList list(allocator_);
    Result<void> added = Result<void>::Success();
    if (!doomed.IsEmpty()) {
        added = list.RemoveNodes(graph_, doomed.View());
    }

    if (added) {
        added = AppendCommentRemovals(comments.View(), list);
    }

    if (!added) {
        Log::Warning(LogGraphView, "A graph canvas could not build the cut ({Error})",
                     ErrorCodeName(added.Error()));
        return false;
    }

    const SharedPtr<GraphViewModel> model = model_;
    const Guid target = graph_;
    const GraphEditResult executed = model->Execute(list, Text(EditCutTitle));
    if (!executed.IsSuccess()) {
        Log::Warning(LogGraphView, "A graph canvas could not cut nodes ({Error}, issue {Issue})",
                     ErrorCodeName(executed.error), static_cast<uint32>(executed.issue));
        return false;
    }

    // 통지 처리기가 모델·그래프를 바꿨으면 옛 선택을 되살리지 않는다.
    if (model_.Get() != model.Get() || graph_ != target) {
        return true;
    }

    // 남은 노드는 선택에 남는다(UE RemainingNodes).
    OrderedSet<Guid> remaining(allocator_);
    for (const Guid& id : selection_) {
        bool removed = false;
        for (const Guid& gone : doomed) {
            removed = removed || gone == id;
        }

        if (removed) {
            continue;
        }

        if (auto kept = remaining.Add(id); !kept) {
            Log::Warning(LogGraphView,
                         "A graph canvas could not keep its remaining selection "
                         "({Error})",
                         ErrorCodeName(kept.Error()));
            return true;
        }
    }

    CommitSelection(Move(remaining), OrderedSet<Guid>(allocator_));
    return true;
}

bool GraphCanvas::PasteClipboard() noexcept {
    return PasteClipboardAt(PastePoint());
}

bool GraphCanvas::PasteClipboardAt(Vec2 graphPoint) noexcept {
    if (!EditReady("paste", true, true)) {
        return false;
    }

    nodegraph::GraphFragment fragment(allocator_);
    if (!ReadFragment(fragment)) {
        return false;
    }

    onPreparePaste_.ExecuteIfBound(fragment);
    return PasteFragment(fragment, graphPoint, Text(EditPasteTitle));
}

bool GraphCanvas::DuplicateSelection() noexcept {
    if (!EditReady("duplicate", true, true)) {
        return false;
    }

    // Copy(클립보드를 덮는다 — UE) 뒤 방금 담은 조각을 붙인다(클립보드를 다시 읽지 않는다).
    nodegraph::GraphFragment fragment(allocator_);
    if (!CaptureSelection(fragment) || !WriteFragment(fragment)) {
        return false;
    }

    onPreparePaste_.ExecuteIfBound(fragment);
    return PasteFragment(fragment, PastePoint(), Text(EditDuplicateTitle));
}

bool GraphCanvas::UndoEdit() noexcept {
    if (!EditReady("undo", true, false) || !CanUndoEdit()) {
        return false;
    }

    const GraphEditResult undone = model_->Undo();
    if (!undone.IsSuccess()) {
        Log::Warning(LogGraphView, "A graph canvas could not undo ({Error}, issue {Issue})",
                     ErrorCodeName(undone.error), static_cast<uint32>(undone.issue));
        return false;
    }

    return true;
}

bool GraphCanvas::RedoEdit() noexcept {
    if (!EditReady("redo", true, false) || !CanRedoEdit()) {
        return false;
    }

    const GraphEditResult redone = model_->Redo();
    if (!redone.IsSuccess()) {
        Log::Warning(LogGraphView, "A graph canvas could not redo ({Error}, issue {Issue})",
                     ErrorCodeName(redone.error), static_cast<uint32>(redone.issue));
        return false;
    }

    return true;
}

GraphEditResult GraphCanvas::DeleteSelectionAndReconnect() noexcept {
    if (model_.Get() == nullptr) {
        return EditFailure(ErrorCode::NotReady);
    }

    // 읽기 전용·몸짓 중이면 사본 시험 실행 전에 멈춘다(읽기 전용은 Info).
    if (!EditReady("delete and reconnect", true, false)) {
        return RefusedEdit();
    }

    if (selection_.IsEmpty() && commentSelection_.IsEmpty()) {
        return {};
    }

    Array<Guid> doomed(allocator_);
    if (auto collected = CollectDeletableSelection(doomed); !collected) {
        return EditFailure(collected.Error());
    }

    Array<Guid> comments(allocator_);
    if (auto collected = CollectSelectedComments(comments); !collected) {
        return EditFailure(collected.Error());
    }

    // 지울 노드가 없으면 이을 것도 없다. 고른 주석만 지운다(GD-V97).
    if (doomed.IsEmpty()) {
        return DeleteSelection();
    }

    if (AsksBeforeDelete(DeleteKind::Reconnect, doomed.View())) {
        return {};
    }

    // 다시 잇기 계산은 지금 문서 사본으로 시험 실행한다(GD-V74 — 켜짐 질의에서는 하지 않는다).
    nodegraph::GraphReconnectResult result(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            return EditFailure(read.Error());
        }

        if (auto built = nodegraph::BuildDeleteAndReconnectCommands(
                read.Value().Document(), read.Value().Layout(), read.Value().Registry(), graph_,
                doomed.View(), allocator_, result);
            !built) {
            Log::Warning(LogGraphView,
                         "A graph canvas could not work out how to reconnect {Count} deleted nodes "
                         "({Error})",
                         static_cast<uint64>(doomed.Size()), ErrorCodeName(built.Error()));
            return EditFailure(built.Error());
        }
    }

    if (auto added = AppendCommentRemovals(comments.View(), result.commands); !added) {
        return EditFailure(added.Error());
    }

    // 실행 중 통지가 모델을 바꿀 수 있어 지역 참조로 쥔다.
    const SharedPtr<GraphViewModel> model = model_;
    const GraphEditResult executed =
        model->Execute(result.commands, Text(EditDeleteAndReconnectTitle));
    if (!executed.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not delete and reconnect its selection ({Error}, "
                     "issue {Issue})",
                     ErrorCodeName(executed.error), static_cast<uint32>(executed.issue));
        return executed;
    }

    // 잇지 못한 쌍은 정상 결과라 Info다(schema 거부·순환·고아 핀·자리 노드). 편집이 된 뒤에만
    // 남긴다.
    for (const nodegraph::GraphDiagnostic& diagnostic : result.diagnostics.items) {
        Log::Info(LogGraphView,
                  "A graph canvas did not reconnect a link into graph node {Node} (code {Code}): "
                  "{Message}",
                  diagnostic.node, diagnostic.code, diagnostic.message.View());
    }

    return executed;
}

} // namespace rocks::editor
