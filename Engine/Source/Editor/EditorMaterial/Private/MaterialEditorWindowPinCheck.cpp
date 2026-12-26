#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "Preview/MaterialPreview.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphViewModel.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Menus/MenuPanel.h>

// 머티리얼 편집기 창의 노드 단추 self-check다(Docs/Design/MaterialEditor 15.9절).
namespace rocks::editor {

namespace {

constexpr StringView PinCheckOperator = "Operator";
constexpr StringView PinCheckConvert = "Convert";
// 있던 노드와 겹치지 않게 떨어뜨린다.
constexpr Vec2 PinCheckOperatorPlace{-420, 260};
constexpr Vec2 PinCheckConvertPlace{-160, 260};
constexpr StringView PinCheckCapture = "MaterialOperatorPins.ppm";
constexpr StringView PinCheckMenuCapture = "MaterialOperatorMenu.ppm";
constexpr StringView PinCheckTypesCapture = "MaterialConvertTypes.ppm";

} // namespace

bool MaterialEditorWindow::SelfCheckNodeControls(const PanelSelfCheckContext& context) noexcept {
    if (!preview_->CanSelfCheck(context) || canvas_->Model()->IsReadOnly()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material node buttons self check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    const auto draw = [&]() noexcept {
        Update();
        return context.drawFrames.Execute();
    };
    // node 로컬 점을 실제 포인터로 누른다.
    const auto click = [&](Guid node, Vec2 local) noexcept {
        ui::Application* const app = ui::Application::Find(*canvas_);
        const GraphNodeElement* element = canvas_->FindNodeElement(node);
        if (app == nullptr || element == nullptr) {
            return false;
        }

        const Vec2 panel = canvas_->View().GraphToPanel(element->GraphPosition() + local);
        ui::PointerEvent event{ui::PointerEventType::Move,
                               canvas_->GetGeometry().render.Apply(panel)};
        event.button = input::MouseButton::Left;
        for (const ui::PointerEventType type :
             {ui::PointerEventType::Move, ui::PointerEventType::Down, ui::PointerEventType::Up}) {
            event.type = type;
            if (!app->RoutePointer(event)) {
                return false;
            }
        }

        return draw();
    };
    const auto add = [&](StringView name, Vec2 place) noexcept {
        const bool added = AddNodeFromMenu({}, name, place) && draw();
        return added && canvas_->Selection().Count() == 1 ? *canvas_->Selection().begin() : Guid{};
    };

    usize edits = 0;
    const Guid sum = add(PinCheckOperator, PinCheckOperatorPlace);
    edits += sum == Guid{} ? 0 : 1;
    const Guid convert = add(PinCheckConvert, PinCheckConvertPlace);
    edits += convert == Guid{} ? 0 : 1;
    if (expect(!(sum == Guid{}) && !(convert == Guid{}) && canvas_->JumpToNode(sum) && draw(),
               "the nodes can be added")) {
        const auto shown = [this](Guid node) noexcept { return canvas_->FindNodeElement(node); };
        const bool hasButton = shown(sum) != nullptr && shown(sum)->Layout().addInput.isShown;
        const usize inputs = shown(sum) != nullptr ? shown(sum)->Content().inputs.Size() : 0;
        if (expect(hasButton && click(sum, shown(sum)->Layout().addInput.box.Center()),
                   "the operator has an Add Input button")) {
            const bool grew =
                shown(sum) != nullptr && shown(sum)->Content().inputs.Size() == inputs + 1;
            edits += grew ? 1 : 0;
            expect(grew, "Add Input adds a pin");
        }

        expect(context.capture.Execute(PinCheckCapture), "the node buttons can be captured");
        const bool hasMenu = shown(sum) != nullptr && shown(sum)->Layout().hasMenuButton;
        expect(hasMenu && click(sum, shown(sum)->Layout().menuButton.Center()) &&
                   canvas_->ContextMenuOpen() && context.capture.Execute(PinCheckMenuCapture),
               "the operator menu opens");
        canvas_->CloseContextMenu();

        const bool hasTypes = shown(convert) != nullptr &&
                              shown(convert)->Layout().addInput.isShown &&
                              shown(convert)->Layout().addOutput.isShown;
        expect(hasTypes && click(convert, shown(convert)->Layout().addOutput.box.Center()) &&
                   canvas_->ContextMenuOpen() && context.capture.Execute(PinCheckTypesCapture),
               "the convert node offers the pin types");
        canvas_->CloseContextMenu();
    }

    bool undone = true;
    for (; edits > 0; --edits) {
        undone = canvas_->UndoEdit() && undone;
    }

    expect(undone && draw(), "the node buttons' edits can be undone");
    canvas_->ClearSelection();
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
