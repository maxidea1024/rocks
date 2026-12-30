#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "GraphTools/MaterialNodeOpener.h"
#include "Preview/MaterialPreview.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphViewModel.h>
#include <UiFramework/Application/Commands.h>

// 머티리얼 편집기 창에서 노드 명령을 확인하는 부분이다(Docs/Design/MaterialEditor 13.4절 ME7b).
namespace rocks::editor {

namespace {

constexpr StringView NodeActionsCheckNode = "Constant3";
constexpr Vec2 NodeActionsCheckPlace{-160, -120};
constexpr StringView NodeActionsMenuCapture = "MaterialNodeMenu.ppm";
constexpr StringView NodeActionsPinMenuCapture = "MaterialPinMenu.ppm";
constexpr StringView NodeActionsColorCapture = "MaterialNodeColorPicker.ppm";

} // namespace

bool MaterialEditorWindow::SelfCheckNodeActions(const PanelSelfCheckContext& context) noexcept {
    if (!preview_->CanSelfCheck(context) || canvas_->Model()->IsReadOnly()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material node actions self check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    const auto draw = [&]() noexcept {
        // self-test의 프레임은 확장의 갱신을 부르지 않을 수 있다.
        Update();
        return context.drawFrames.Execute();
    };
    const auto selected = [this]() noexcept {
        return canvas_->Selection().Count() == 1 ? *canvas_->Selection().begin() : Guid{};
    };
    // 노드 상자의 오른쪽 위 안쪽이다. 메뉴가 노드를 가리지 않는다.
    const auto menuPoint = [this](Guid node) noexcept {
        const Optional<Box2<float>> bounds = canvas_->NodeBounds(node);
        return bounds ? Vec2{bounds->max.x, bounds->min.y} : Vec2{};
    };

    usize edits = 0;
    if (expect(AddNodeFromMenu({}, NodeActionsCheckNode, NodeActionsCheckPlace) && draw(),
               "a color node can be added")) {
        ++edits;
        const Guid color = selected();
        expect(canvas_->OpenNodeContextMenu(color, menuPoint(color)) && draw() &&
                   context.capture.Execute(NodeActionsMenuCapture),
               "the node menu opens");
        canvas_->CloseContextMenu();

        expect(opener_->Open(color) && draw() && canvas_->PopupOpen() &&
                   context.capture.Execute(NodeActionsColorCapture),
               "a double click opens the color picker");
        canvas_->ClosePopup();

        const bool converted = commands_->Execute(MaterialEditorConvertToParameterCommand) &&
                               !(selected() == color) && draw();
        const Guid parameter = selected();
        const GraphNodeElement* element = canvas_->FindNodeElement(parameter);
        if (converted) {
            ++edits;
        }

        if (expect(converted && element != nullptr && !element->Content().outputs.IsEmpty(),
                   "the constant becomes a parameter")) {
            const GraphPinRef pin{.node = parameter,
                                  .pin = element->Content().outputs[0].key,
                                  .direction = nodegraph::PinDirection::Output};
            expect(canvas_->OpenPinContextMenu(pin, menuPoint(parameter)) && draw() &&
                       context.capture.Execute(NodeActionsPinMenuCapture),
                   "the pin menu opens");
            canvas_->CloseContextMenu();
        }
    }

    bool undone = true;
    for (; edits > 0; --edits) {
        undone = canvas_->UndoEdit() && undone;
    }

    expect(undone && draw(), "the node edits can be undone");
    canvas_->ClearSelection();
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
