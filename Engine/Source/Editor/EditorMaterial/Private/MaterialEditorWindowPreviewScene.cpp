#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "Preview/MaterialPreview.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/PreviewSceneSettings.h>
#include <EditorViewport/PreviewSceneTab.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphSessionModel.h>
#include <ToolElements/Docking/DockManager.h>

// 머티리얼 편집기 창의 Preview Scene Settings 탭이다(Docs/Design/MaterialEditor 12.5a절).
namespace rocks::editor {

namespace {

constexpr StringView MaterialPreviewSceneCapture = "MaterialPreviewScene.ppm";

} // namespace

Result<void> MaterialEditorWindow::RegisterPreviewScene(const MaterialEditorWindowArgs& args,
                                                        ui::DockManager& area) noexcept {
    if (args.viewports == nullptr) {
        return Result<void>::Success();
    }

    auto made = SharedPtr<PreviewSceneTab>::TryMake(allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 탭의 Release가 미리보기의 Release보다 먼저다.
    const MaterialPreview* preview = preview_.Get();
    if (auto started =
            made.Value()->Start({.viewports = args.viewports,
                                 .settings = args.editor->preview.settings,
                                 .commands = args.editor->preview.commands,
                                 .shaper = args.editor->details.shaper,
                                 .scene = Delegate<EditorPreviewScene*()>::CreateLambda(
                                     [preview]() noexcept { return preview->Scene(); })});
        !started) {
        return started;
    }

    previewScene_ = Move(made.Value());
    return RegisterPreviewSceneTab(allocator_, area, MaterialEditorPreviewSceneTab, previewScene_);
}

bool MaterialEditorWindow::SelfCheckPreviewScene(const PanelSelfCheckContext& context) noexcept {
    if (!previewScene_ || !context.drawFrames.IsBound()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "The preview scene settings check failed: {What}", what);
            passed = false;
        }

        return condition;
    };
    const bool closed = !docks_->IsOpen(MaterialEditorPreviewSceneTab);
    preview_->Viewport()->OpenSettings();
    if (!expect(closed && docks_->IsActive(MaterialEditorPreviewSceneTab) &&
                    !docks_->IsActive(MaterialEditorDetailsTab) && context.drawFrames.Execute(),
                "the preview menu opens the tab in front of Details")) {
        return false;
    }

    const PreviewSceneSettings* settings = previewScene_->Settings();
    // 읽기 전용 창의 검사가 같은 이름의 그림을 덮지 않게 한다.
    const bool captures = !canvas_->Model()->IsReadOnly() && context.capture.IsBound();
    expect(settings != nullptr && settings->HasSettings() &&
               (!captures || context.capture.Execute(MaterialPreviewSceneCapture)),
           "the preview scene settings can be edited");
    // 닫으면 오른쪽 탭이 앞에 선다(UE와 같다). 다음 검사를 위해 Details를 앞에 세운다.
    expect(docks_->CloseTab(MaterialEditorPreviewSceneTab).IsOk() &&
               docks_->ActivateTab(MaterialEditorDetailsTab).IsOk() &&
               docks_->IsActive(MaterialEditorDetailsTab) && context.drawFrames.Execute(),
           "the tab closes and Details comes back to the front");
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
