#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "Apply/MaterialApplyFlow.h"
#include "EditorMaterialLog.h"
#include "Functions/MaterialFunctionOutputs.h"
#include "GraphTools/MaterialNodeActions.h"
#include "MaterialDiagnosis.h"
#include "NodePreviews/MaterialNodeViewing.h"
#include "NodeTitles/MaterialAssetTitles.h"
#include "Preview/MaterialPreview.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphContextMenuContext.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <UiFramework/Menus/MenuBuilder.h>

// 머티리얼 편집기 창에서 노드 하나를 뷰포트로 보는 부분이다(Docs/Design/MaterialEditor 12.5b절
// ME6d3).
namespace rocks::editor {

namespace {

constexpr TextLiteral NodeViewingStartText =
    Loc("MaterialEditor.NodeMenu.StartPreviewingNode", "Start Previewing Node");
constexpr TextLiteral NodeViewingStartToolTip =
    Loc("MaterialEditor.NodeMenu.StartPreviewingNodeToolTip",
        "Makes the preview viewport start previewing this node");
constexpr TextLiteral NodeViewingStopText =
    Loc("MaterialEditor.NodeMenu.StopPreviewingNode", "Stop Previewing Node");
constexpr TextLiteral NodeViewingStopToolTip =
    Loc("MaterialEditor.NodeMenu.StopPreviewingNodeToolTip",
        "Stops the preview viewport from previewing this node");

// self-check가 보는 노드다. 메시 위에 좌표가 색으로 보여 머티리얼과 뚜렷이 다르다.
constexpr StringView NodeViewingCheckNode = "Texture Coordinate";
constexpr Vec2 NodeViewingCheckPlace{-160, 120};
constexpr StringView NodeViewingCapture = "MaterialPreviewingNode.ppm";
// 되돌린 그림에 남아도 되는 차이다(노드를 볼 때 바뀐 넓이에 대한 몫 — 화면 떨림 정도).
constexpr float NodeViewingCheckRest = 0.25f;

} // namespace

Result<void> MaterialEditorWindow::BuildNodeViewing(const MaterialEditorWindowArgs& args) noexcept {
    auto made = SharedPtr<MaterialNodeViewing>::TryMake(
        allocator_, allocator_,
        MaterialNodeViewing::Args{
            .model = SharedPtr<GraphViewModel>(model_),
            .catalog = *args.nodes,
            .readRevision = Delegate<uint64()>::CreateLambda(
                [this]() noexcept { return document_->Revision(); }),
            .isAvailable = Delegate<bool()>::CreateLambda([this]() noexcept {
                // 사본이 없으면 노드로 바꿀 수 없다.
                return apply_->IsStarted() && apply_->HasPreview();
            }),
            .show = Delegate<bool(Guid, const Text&)>::CreateLambda(
                [this](Guid node, const Text& banner) noexcept { return ShowNode(node, banner); }),
            .readDefault = IsFunctionWindow()
                               ? Delegate<Guid(Guid)>::CreateLambda([this](Guid current) noexcept {
                                     return ReadShownOutput(current);
                                 })
                               : Delegate<Guid(Guid)>(),
            .titles = titles_});
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    viewing_ = Move(made.Value());
    canvas_->SetOnExtendContextMenu(GraphCanvas::ExtendContextMenuHandler::CreateLambda(
        [this](const GraphContextMenuContext& context, ui::MenuBuilder& menu) noexcept {
            ExtendGraphMenu(context, menu);
        }));
    UpdateNodeViewing();
    return Result<void>::Success();
}

Guid MaterialEditorWindow::ReadShownOutput(Guid current) const noexcept {
    auto read = model_->Read();
    Array<Guid> outputs(allocator_);
    const Result<void> listed =
        read ? ListMaterialFunctionOutputs(read.Value().Document(), read.Value().Layout(),
                                           read.Value().Registry().Names(), outputs)
             : Result<void>::Failure(read.Error());
    if (!listed) {
        Log::Warning(LogEditorMaterial,
                     "The outputs of the material function {Asset} could not be read ({Error})",
                     asset_, ErrorCodeName(listed.Error()));
        return current;
    }

    // 노드를 옮긴다고 보이는 출력이 바뀌지 않게, 있는 동안은 그대로 둔다.
    if (outputs.Contains(current)) {
        return current;
    }

    return outputs.IsEmpty() ? Guid{} : outputs[0];
}

void MaterialEditorWindow::ExtendGraphMenu(const GraphContextMenuContext& context,
                                           ui::MenuBuilder& menu) const noexcept {
    if (context.kind == GraphContextMenuKind::Pin) {
        MaterialNodeActions::AddPinEntries(actions_, context, menu);
        return;
    }

    // 부르는 쪽의 마지막 묶음이다(UE MaterialEditorMenuFavorites).
    if (context.kind == GraphContextMenuKind::Node && context.section.IsEmpty() && actions_ &&
        commands_) {
        actions_->AddFavoriteEntry(context, *commands_, menu);
        return;
    }

    if (context.kind != GraphContextMenuKind::Node ||
        !(context.section == GraphContextMenuSections::NodeActionsStart)) {
        return;
    }

    if (actions_ && commands_) {
        actions_->AddNodeEntries(context, *commands_, menu);
    }

    if (viewing_->HasMenuEntry(context.node)) {
        const WeakPtr<MaterialNodeViewing> weak(viewing_);
        const bool isViewing = viewing_->IsViewing(context.node);
        const bool isShownFirst = isViewing && viewing_->IsViewingDefault();
        const Guid node = context.node;
        // 여러 노드를 골랐으면 하지 않는다(UE OnPreviewNode).
        const bool isSingle = context.selection.Size() == 1;
        ui::MenuAction action{
            .execute = Delegate<void()>::CreateLambda([weak, node]() noexcept {
                if (const SharedPtr<MaterialNodeViewing> target = weak.Lock()) {
                    target->Toggle(node);
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda([weak, isSingle, isShownFirst]() noexcept {
                const SharedPtr<MaterialNodeViewing> target = weak.Lock();
                // 처음 보이는 출력은 멈춰도 그대로다.
                return isSingle && target && target->IsAvailable() && !isShownFirst;
            }),
            .toolTip = Text(isViewing ? NodeViewingStopToolTip : NodeViewingStartToolTip)};
        menu.AddEntry(Text(isViewing ? NodeViewingStopText : NodeViewingStartText), Move(action));
    }

    AddRealtimePreviewEntry(canvas_, context, menu);
}

bool MaterialEditorWindow::ShowNode(Guid node, const Text& banner) noexcept {
    // 미리보기가 사본의 갱신을 기다리므로 사본을 먼저 바꾼다.
    if (!apply_->SetViewedNode(node)) {
        return false;
    }

    preview_->SetViewedNode(node, banner);
    canvas_->SetPreviewedNode(node);
    if (diagnosis_) {
        diagnosis_->SetViewedNode(node);
    }

    return true;
}

void MaterialEditorWindow::UpdateNodeViewing() noexcept {
    if (CanReadGraph()) {
        viewing_->Update();
    }

    // 새 에셋은 처음 저장한 뒤에 사본이 생긴다.
    const bool isAvailable = viewing_->IsAvailable();
    if (isAvailable == offersNodeViewing_) {
        return;
    }

    offersNodeViewing_ = isAvailable;
    canvas_->SetOnPreviewNode(
        isAvailable ? GraphCanvas::PreviewNodeHandler::CreateLambda(
                          [weak = WeakPtr<MaterialNodeViewing>(viewing_)](Guid node) noexcept {
                              if (const SharedPtr<MaterialNodeViewing> viewing = weak.Lock()) {
                                  viewing->Toggle(node);
                              }
                          })
                    : GraphCanvas::PreviewNodeHandler());
}

void MaterialEditorWindow::ReleaseNodeViewing() noexcept {
    if (!viewing_) {
        return;
    }

    canvas_->SetOnExtendContextMenu({});
    canvas_->SetOnPreviewNode({});
    canvas_->SetPreviewedNode({});
    offersNodeViewing_ = false;
    // 명령이 약하게 잡으므로 객체는 남긴다.
    viewing_->Release();
}

bool MaterialEditorWindow::SelfCheckNodeViewing(const PanelSelfCheckContext& context) noexcept {
    if (!viewing_->IsAvailable() || !preview_->CanSelfCheck(context)) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material node viewing self check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    canvas_->ClearSelection();
    const bool added = AddNodeFromMenu({}, NodeViewingCheckNode, NodeViewingCheckPlace) &&
                       canvas_->Selection().Count() == 1;
    if (!expect(added, "a node can be added")) {
        return false;
    }

    const Guid node = *canvas_->Selection().begin();
    canvas_->ClearSelection();
    Update();
    if (expect(preview_->SelfCheckPicture(context, {}, false), "the preview shows the material")) {
        const bool compares = context.keptImage.IsBound();
        const bool kept = !compares || context.keptImage.Execute(true, 0) >= 0.0f;
        viewing_->Toggle(node);
        expect(viewing_->ViewedNode() == node && canvas_->PreviewedNode() == node,
               "the node is marked");
        expect(preview_->SelfCheckPicture(context, NodeViewingCapture, true),
               "the preview shows the node");
        // 노드의 셰이더를 만들지 못하면 앞의 모습과 알림이 남는다.
        expect(preview_->Notice() == MaterialPreviewNotice::None,
               "the preview shows the latest version of the node");
        const float away = compares ? context.keptImage.Execute(false, 0) : 0.0f;
        // 숨은 데스크톱에는 마우스 아래의 노드가 없으므로 이 명령은 멈춘다.
        expect(commands_->Execute(MaterialEditorPreviewHoveredNodeCommand),
               "the hovered node command can run");
        expect(viewing_->ViewedNode() == Guid{} && canvas_->PreviewedNode() == Guid{},
               "the node can be stopped");
        expect(preview_->SelfCheckPicture(context, {}, true), "the preview changes again");
        const float back = compares ? context.keptImage.Execute(false, 0) : 0.0f;
        expect(kept && back >= 0.0f && back <= away * NodeViewingCheckRest,
               "the preview goes back to the material");
    }

    // 지운 노드는 더 보지 않는다.
    viewing_->Toggle(node);
    expect(canvas_->UndoEdit(), "the added node can be undone");
    Update();
    expect(viewing_->ViewedNode() == Guid{}, "a removed node is not shown any more");
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
