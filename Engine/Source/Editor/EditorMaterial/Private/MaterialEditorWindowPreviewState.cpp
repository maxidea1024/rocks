#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "GraphTools/MaterialGraphTools.h"
#include "MaterialEditorIcons.h"
#include "MaterialSelfCheckMenus.h"
#include "Preview/MaterialPreview.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphViewModel.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>

// 머티리얼 편집기 창의 Preview State self-check다(Docs/Design/MaterialEditor 14.3절 ME8a).
namespace rocks::editor {

namespace {

// 결과의 첫 입력에 이을 품질 스위치와 그 두 입력에 이을 색이다.
constexpr StringView PreviewStateCheckSwitch = "Quality Switch";
constexpr StringView PreviewStateCheckColor = "Constant3";
constexpr Vec2 PreviewStateCheckSwitchPlace{-240, 0};

struct PreviewStateCheckInput {
    StringView pin;
    Vec2 place;
};

constexpr PreviewStateCheckInput PreviewStateCheckInputs[] = {{"Default", {-460, -130}},
                                                              {"Low", {-460, 90}}};
constexpr usize PreviewStateCheckInputCount =
    sizeof(PreviewStateCheckInputs) / sizeof(PreviewStateCheckInput);
constexpr StringView PreviewStateCapture = "MaterialPreviewState.ppm";
constexpr StringView PreviewStateMenuCapture = "MaterialPreviewStateMenu.ppm";

} // namespace

bool MaterialEditorWindow::SelfCheckPreviewState(const PanelSelfCheckContext& context) noexcept {
    if (!preview_->CanSelfCheck(context) || canvas_->Model()->IsReadOnly()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material preview state self check failed: {Check}",
                       what);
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
    const auto pinName = [this](StringView key) noexcept {
        auto read = canvas_->Model()->Read();
        const auto name = read ? read.Value().Registry().Names().TryFind(key)
                               : Result<Name>::Failure(read.Error());
        return name ? name.Value() : Name();
    };

    const Optional<GraphPinRef> result = ResultFirstInput();
    if (!expect(result.HasValue(), "the result node has an input pin")) {
        return false;
    }

    const MaterialGraphChoice kept = tools_->PreviewState().Choice();
    const GraphViewTransform view = canvas_->View();
    canvas_->ClearSelection();
    usize edits = 0;
    Guid colors[PreviewStateCheckInputCount]{};
    usize wired = 0;
    const GraphPinRef resultPins[] = {*result};
    if (AddNodeFromMenu(resultPins, PreviewStateCheckSwitch, PreviewStateCheckSwitchPlace)) {
        ++edits;
        const Guid switchNode = selected();
        for (const PreviewStateCheckInput& input : PreviewStateCheckInputs) {
            const GraphPinRef pins[] = {
                {switchNode, pinName(input.pin), nodegraph::PinDirection::Input}};
            if (!AddNodeFromMenu(pins, PreviewStateCheckColor, input.place)) {
                break;
            }

            ++edits;
            colors[wired] = selected();
            ++wired;
        }
    }

    canvas_->ClearSelection();
    canvas_->FitAll();
    if (expect(wired == PreviewStateCheckInputCount, "a quality switch with two inputs is added")) {
        expect(commands_->Execute(MaterialEditorQualityEpicCommand) &&
                   commands_->IsChecked(MaterialEditorQualityEpicCommand) &&
                   !commands_->IsChecked(MaterialEditorQualityAllCommand) && draw() &&
                   !canvas_->IsUnused(colors[0]) && canvas_->IsUnused(colors[1]),
               "Epic quality follows the Default input");
        expect(context.capture.Execute(PreviewStateCapture), "the preview state can be captured");
        expect(CaptureComboMenu(FindIconCombo(WindowRoot(), MaterialEditorPreviewStateIcon),
                                PreviewStateMenuCapture, context),
               "the Preview State menu opens");
        expect(commands_->Execute(MaterialEditorQualityLowCommand) && draw() &&
                   canvas_->IsUnused(colors[0]) && !canvas_->IsUnused(colors[1]),
               "Low quality follows its own input");
        expect(commands_->Execute(MaterialEditorQualityAllCommand) && draw() &&
                   !canvas_->IsUnused(colors[0]) && !canvas_->IsUnused(colors[1]),
               "every node is plain again");
    }

    bool undone = true;
    for (; edits > 0; --edits) {
        undone = canvas_->UndoEdit() && undone;
    }

    expect(undone, "the added nodes can be undone");
    canvas_->SetView(view);
    tools_->PreviewState().SetQuality(kept.quality);
    tools_->PreviewState().SetTier(kept.tier);
    tools_->PreviewState().SetHidesDisabled(kept.followsStaticSwitches);
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
