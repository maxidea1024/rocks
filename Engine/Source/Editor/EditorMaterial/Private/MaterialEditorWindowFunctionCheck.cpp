#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "Functions/MaterialFunctionDeleteQuestion.h"
#include "NodePreviews/MaterialNodeViewing.h"
#include "Preview/MaterialPreview.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <ToolElements/Dialogs/MessageDialog.h>

// 머티리얼 함수를 고치는 창을 확인하는 부분이다(Docs/Design/MaterialEditor 15.10절 ME9d2).
namespace rocks::editor {

namespace {

constexpr StringView FunctionCheckCapture = "MaterialFunctionEditor.ppm";
constexpr StringView LayerCheckCapture = "MaterialLayerEditor.ppm";
constexpr StringView QuestionCheckCapture = "MaterialFunctionDeleteQuestion.ppm";
// 출력에 이을 노드의 메뉴 이름이다. 속성 집합은 조명을 받은 모습으로, 숫자는 색으로 보인다.
constexpr StringView FunctionCheckValue = "Texture Coordinate";
constexpr StringView LayerCheckValue = "Make Attributes";
constexpr StringView FunctionCheckInput = "Function Input";
constexpr Vec2 FunctionCheckValuePlace{-260, -40};
constexpr Vec2 FunctionCheckInputPlace{-260, 140};
// Yes와 No를 묻는 창의 단추 차례다.
constexpr usize YesButton = 0;
constexpr usize NoButton = 1;

} // namespace

bool MaterialEditorWindow::SelfCheckFunction(const PanelSelfCheckContext& context) noexcept {
    if (canvas_->Model()->IsReadOnly() || !preview_->CanSelfCheck(context)) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material function self check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    const bool isFunction = subjectKind_ == MaterialSubjectKind::Function;
    // 처음 보이는 것은 출력이고 Home이 그리로 간다.
    const Guid output = viewing_->DefaultNode();
    canvas_->ClearSelection();
    if (!expect(!(output == Guid{}) && viewing_->ViewedNode() == output,
                "the window shows the output") ||
        !expect(commands_->Execute(MaterialEditorHomeCommand) && context.drawFrames.Execute() &&
                    canvas_->Selection().Count() == 1 && canvas_->IsSelected(output),
                "Home goes to the output")) {
        return false;
    }

    // 이은 값이 메시에 보인다.
    usize edits = 0;
    const Optional<GraphPinRef> input = FirstInputOf(output);
    const GraphPinRef pins[] = {input ? *input : GraphPinRef{}};
    if (expect(input.HasValue() &&
                   AddNodeFromMenu(pins, isFunction ? FunctionCheckValue : LayerCheckValue,
                                   FunctionCheckValuePlace) &&
                   canvas_->Selection().Count() == 1 &&
                   HasEdge(*canvas_->Selection().begin(), *input),
               "a value is wired to the output")) {
        ++edits;
    }

    if (expect(AddNodeFromMenu({}, FunctionCheckInput, FunctionCheckInputPlace) &&
                   canvas_->Selection().Count() == 1,
               "an input is added")) {
        ++edits;
        if (isFunction) {
            expect(SelfCheckDeleteQuestion(context), "deleting the input asks first");
        } else {
            expect(SelfCheckLayerOutput(output), "the layer output cannot be deleted");
        }
    }

    canvas_->ClearSelection();
    Update();
    expect(preview_->SelfCheckPicture(context,
                                      isFunction ? FunctionCheckCapture : LayerCheckCapture, false),
           "the preview shows the output");
    // 셰이더를 만들지 못하면 앞의 모습과 알림이 남는다.
    expect(preview_->Notice() == MaterialPreviewNotice::None,
           "the preview shows the latest version of the output");
    for (; edits != 0; --edits) {
        expect(canvas_->UndoEdit(), "the added nodes can be undone");
    }

    canvas_->ClearSelection();
    Update();
    return passed;
}

bool MaterialEditorWindow::SelfCheckDeleteQuestion(const PanelSelfCheckContext& context) noexcept {
    usize nodes = 0;
    usize results = 0;
    if (!context.captureModal.IsBound()) {
        return true;
    }

    if (!CountNodes(nodes, results)) {
        return false;
    }

    const usize before = nodes;
    const auto press = [this, &context](usize button) noexcept {
        ui::MessageDialog* dialog = deleteQuestion_->Dialog();
        return dialog != nullptr && dialog->PressButton(button).IsOk() &&
               context.drawFrames.Execute() && !deleteQuestion_->IsAsking();
    };
    // 물음에 답할 때까지, 그리고 No면 그대로다.
    (void)canvas_->DeleteSelection();
    const bool asked = deleteQuestion_->IsAsking() && CountNodes(nodes, results) &&
                       nodes == before && context.captureModal.Execute(QuestionCheckCapture);
    const bool kept = press(NoButton) && CountNodes(nodes, results) && nodes == before;
    if (!asked || !kept) {
        return false;
    }

    (void)canvas_->DeleteSelection();
    const bool deleted = press(YesButton) && CountNodes(nodes, results) && nodes + 1 == before;
    return deleted && canvas_->UndoEdit() && CountNodes(nodes, results) && nodes == before;
}

bool MaterialEditorWindow::SelfCheckLayerOutput(Guid output) noexcept {
    const Guid selected[] = {output};
    canvas_->SetSelection(selected);
    return !canvas_->CanDeleteSelection();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
