#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPreview.h"

#include "../EditorMaterialLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <Platform/Clock.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <UiFramework/Menus/MenuRow.h>
#include <WorldIntegration/Materials/MaterialRenderCache.h>

// 머티리얼 미리보기의 self-check다(Docs/Design/MaterialEditor 6장·12.6절 ME6b).
namespace rocks::editor {

namespace {

constexpr StringView MaterialPreviewCaptureName = "MaterialPreview.ppm";
constexpr StringView MaterialPreviewCubeCaptureName = "MaterialPreviewCube.ppm";
constexpr StringView MaterialPreviewShaderBallCaptureName = "MaterialShaderBall.ppm";
constexpr StringView MaterialPreviewSlotsCaptureName = "MaterialSlots.ppm";
// self-test가 메시·머티리얼 준비를 기다리는 상한(초)이다(실패 판정만 — 준비 신호로 끝난다).
constexpr double MaterialPreviewReadySeconds = 300.0;
// 구를 큐브로 바꿨을 때 바뀌어야 하는 창 그림의 몫이다(창의 5분의 1인 미리보기에서 두 도형의
// 윤곽·명암이 다른 넓이보다 작고 툴바 아이콘보다 크다).
constexpr float MaterialPreviewMinimumChange = 0.003f;

// 도형 콤보를 찾는다. 콤보는 지금 도형의 아이콘을 보인다.
ui::ToolBarComboButton* FindShapeCombo(ui::Element& root, const ui::VectorImageKey& icon) noexcept {
    if (auto* combo = ui::ElementCast<ui::ToolBarComboButton>(&root);
        combo != nullptr && combo->Block() != nullptr && combo->Block()->icon == icon) {
        return combo;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        ui::Element* child = root.ChildAt(index);
        ui::ToolBarComboButton* found = child != nullptr ? FindShapeCombo(*child, icon) : nullptr;
        if (found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

// root 아래 마지막 하위 메뉴 줄이다(도형 메뉴의 "Material Slots").
ui::MenuRow* LastSubMenuRow(ui::Element& root) noexcept {
    for (usize index = root.ChildCount(); index > 0; --index) {
        ui::Element* child = root.ChildAt(index - 1);
        ui::MenuRow* found = child != nullptr ? LastSubMenuRow(*child) : nullptr;
        if (found != nullptr) {
            return found;
        }
    }

    auto* row = ui::ElementCast<ui::MenuRow>(&root);
    return row != nullptr && row->HasSubMenu() ? row : nullptr;
}

// 슬롯 하위 메뉴까지 열어 그 화면을 남긴다.
bool CaptureSlotMenu(ui::Element& viewport, MaterialPreviewShape shape,
                     const PanelSelfCheckContext& context) noexcept {
    ui::ToolBarComboButton* combo =
        FindShapeCombo(viewport, MaterialPreviewShapeInfoOf(shape).icon);
    if (combo == nullptr || !combo->Open() || !context.drawFrames.Execute() ||
        combo->MenuContent() == nullptr) {
        return false;
    }

    ui::MenuRow* slots = LastSubMenuRow(*combo->MenuContent());
    const bool shown = slots != nullptr && slots->Open() && context.drawFrames.Execute() &&
                       slots->IsOpen() && context.capture.Execute(MaterialPreviewSlotsCaptureName);
    combo->Close();
    return shown;
}

} // namespace

bool MaterialPreview::WaitUntilShown(const PanelSelfCheckContext& context) noexcept {
    const double frequency = static_cast<double>(platform::MonotonicTickFrequency());
    const uint64 start = platform::MonotonicTicks();
    const auto isShown = [this]() noexcept {
        MaterialRenderInfo info;
        const MaterialRenderCache* materials = scenes_->Materials();
        return !viewport_->IsFramePending() && viewport_->Hint() == EditorPreviewHint::None &&
               viewport_->View().HasSceneImage() && !scenes_->IsContentLoading() &&
               materials != nullptr && materials->Find(shownAsset_, info) &&
               info.state == MaterialRenderState::Ready;
    };
    while (!isShown()) {
        const double elapsed = static_cast<double>(platform::MonotonicTicks() - start) / frequency;
        if (problem_ != MaterialPreviewProblem::None || elapsed > MaterialPreviewReadySeconds ||
            !context.drawFrames.Execute()) {
            return false;
        }
    }

    // 마지막으로 올라온 자원까지 그린 다음 프레임을 찍는다.
    return context.drawFrames.Execute();
}

bool MaterialPreview::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound() || !scene_ ||
        scenes_ == nullptr) {
        return true;
    }

    // 사용자 설정은 건드리지 않는다(Choose가 아니라 Show).
    const MaterialPreviewChoice before = choice_;
    const bool canCompare = context.imageChange.IsBound();
    bool passed = WaitUntilShown(context) && context.capture.Execute(MaterialPreviewCaptureName) &&
                  (!canCompare || context.imageChange.Execute() >= 0.0f);
    if (passed) {
        Show({.shape = MaterialPreviewShape::Cube});
        passed = WaitUntilShown(context) &&
                 context.capture.Execute(MaterialPreviewCubeCaptureName) &&
                 (!canCompare || context.imageChange.Execute() >= MaterialPreviewMinimumChange);
    }

    if (passed) {
        Show({.shape = MaterialPreviewShape::ShaderBall});
        passed = WaitUntilShown(context) &&
                 context.capture.Execute(MaterialPreviewShaderBallCaptureName) &&
                 (!canCompare || context.imageChange.Execute() >= MaterialPreviewMinimumChange) &&
                 CaptureSlotMenu(*viewport_, choice_.shape, context);
    }

    Show(before);

    if (!passed) {
        Log::Error(LogEditorMaterial, "The material preview did not show its material");
    }

    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
