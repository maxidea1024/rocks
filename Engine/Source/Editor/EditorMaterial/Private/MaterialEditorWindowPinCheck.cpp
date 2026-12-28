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
#include <GraphView/GraphNodeInnerPins.h>
#include <GraphView/GraphViewModel.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Menus/MenuPanel.h>

// 머티리얼 편집기 창의 노드 단추와 안쪽 핀 self-check다(Docs/Design/MaterialEditor 15.9절).
namespace rocks::editor {

namespace {

constexpr StringView PinCheckOperator = "Operator";
constexpr StringView PinCheckConvert = "Convert";
constexpr StringView PinCheckBreak = "Break Float3";
// 있던 노드와 겹치지 않게 떨어뜨린다.
constexpr Vec2 PinCheckOperatorPlace{-420, 260};
constexpr Vec2 PinCheckConvertPlace{-160, 260};
constexpr Vec2 PinCheckBreakPlace{-420, 420};
constexpr StringView PinCheckCapture = "MaterialOperatorPins.ppm";
constexpr StringView PinCheckMenuCapture = "MaterialOperatorMenu.ppm";
constexpr StringView PinCheckTypesCapture = "MaterialConvertTypes.ppm";
constexpr StringView PinCheckInnerCapture = "MaterialConvertPins.ppm";

// 벡터를 나눈 노드에서 첫 성분을 둘째 출력에 옮겨 잇는다. 문서를 고쳤으면 참이다.
template <typename Drag, typename Draw, typename Expect>
bool SelfCheckInnerPins(GraphCanvas& canvas, Guid node, const Drag& drag, const Draw& draw,
                        const Expect& expect) noexcept {
    // 옮긴 화면을 한 번 그려야 포인터가 새 자리의 핀을 찾는다.
    const bool isReady = !(node == Guid{}) && canvas.JumpToNode(node) && draw();
    const GraphNodeElement* element = isReady ? canvas.FindNodeElement(node) : nullptr;
    if (!expect(element != nullptr && element->Content().innerLinks.Size() == 3 &&
                    element->Content().outputs.Size() == 3,
                "the new node connects its parts")) {
        return false;
    }

    const GraphInnerPinRef from{element->Content().inputs[0].key, nodegraph::PinDirection::Input,
                                0};
    const GraphInnerPinRef to{element->Content().outputs[1].key, nodegraph::PinDirection::Output,
                              0};
    const Optional<Box2<float>> start = element->InnerPinBox(from);
    const Optional<Box2<float>> end = element->InnerPinBox(to);
    const bool isDragged = start && end && drag(node, start->Center(), end->Center());
    element = canvas.FindNodeElement(node);
    const GraphInnerLink link{from.pin, from.component, to.pin, to.component};
    usize matches = 0;
    if (element != nullptr) {
        for (const GraphInnerLink& each : element->Content().innerLinks) {
            matches += each == link ? 1 : 0;
        }
    }

    const bool isMoved = isDragged && matches == 1 && element->Content().innerLinks.Size() == 3;
    expect(isMoved, "a part can be connected to another output");
    return isMoved;
}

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
    // node 로컬 점 from을 실제 포인터로 누르고 to에서 놓는다.
    const auto drag = [&](Guid node, Vec2 from, Vec2 to) noexcept {
        ui::Application* const app = ui::Application::Find(*canvas_);
        const GraphNodeElement* element = canvas_->FindNodeElement(node);
        if (app == nullptr || element == nullptr) {
            return false;
        }

        const Vec2 origin = element->GraphPosition();
        const struct {
            ui::PointerEventType type;
            Vec2 at;
        } steps[] = {{ui::PointerEventType::Move, from},
                     {ui::PointerEventType::Down, from},
                     {ui::PointerEventType::Move, to},
                     {ui::PointerEventType::Up, to}};
        for (const auto& step : steps) {
            const Vec2 panel = canvas_->View().GraphToPanel(origin + step.at);
            ui::PointerEvent event{step.type, canvas_->GetGeometry().render.Apply(panel)};
            event.button = input::MouseButton::Left;
            if (!app->RoutePointer(event)) {
                return false;
            }
        }

        return draw();
    };
    const auto click = [&](Guid node, Vec2 local) noexcept { return drag(node, local, local); };
    const auto add = [&](StringView name, Vec2 place) noexcept {
        const bool added = AddNodeFromMenu({}, name, place) && draw();
        return added && canvas_->Selection().Count() == 1 ? *canvas_->Selection().begin() : Guid{};
    };

    // 낮은 배율의 노드는 단추를 받지 않는다. 창 크기에 따라 앞 검사가 남긴 배율이 다르므로 1:1로
    // 맞추고 끝나면 되돌린다.
    const GraphViewTransform keptView = canvas_->View();
    GraphViewTransform actualView = keptView;
    actualView.SetZoomAmount(1.0f);
    canvas_->SetView(actualView);

    usize edits = 0;
    const Guid sum = add(PinCheckOperator, PinCheckOperatorPlace);
    edits += sum == Guid{} ? 0 : 1;
    const Guid convert = add(PinCheckConvert, PinCheckConvertPlace);
    edits += convert == Guid{} ? 0 : 1;
    const Guid split = add(PinCheckBreak, PinCheckBreakPlace);
    edits += split == Guid{} ? 0 : 1;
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

        // 좁은 창에서도 단추가 화면 안에 오게 한다.
        const bool hasTypes = canvas_->JumpToNode(convert) && draw() && shown(convert) != nullptr &&
                              shown(convert)->Layout().addInput.isShown &&
                              shown(convert)->Layout().addOutput.isShown;
        expect(hasTypes && click(convert, shown(convert)->Layout().addOutput.box.Center()) &&
                   canvas_->ContextMenuOpen() && context.capture.Execute(PinCheckTypesCapture),
               "the convert node offers the pin types");
        canvas_->CloseContextMenu();
        edits += SelfCheckInnerPins(*canvas_, split, drag, draw, expect) ? 1 : 0;
        expect(context.capture.Execute(PinCheckInnerCapture), "the inner pins can be captured");
    }

    bool undone = true;
    for (; edits > 0; --edits) {
        undone = canvas_->UndoEdit() && undone;
    }

    expect(undone && draw(), "the node buttons' edits can be undone");
    canvas_->ClearSelection();
    canvas_->SetView(keptView);
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
