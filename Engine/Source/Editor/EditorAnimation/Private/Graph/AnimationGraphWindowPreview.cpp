#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphWindow.h"

#include "../Preview/AnimationPreviewSceneTab.h"
#include "AnimationGraphApplying.h"
#include "Preview/AnimationGraphPreview.h"
#include "Preview/AnimationGraphPreviewParameters.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/PreviewSceneTab.h>
#include <GraphView/GraphSessionModel.h>
#include <Inspector/InspectorValueEditors.h>
#include <Object/ObjectRegistry.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Docking/DockManager.h>

// 그래프 창의 미리 보기 연결이다(Docs/Design/AnimationGraph 23.6, 23.9절): Viewport 탭의 내용과
// Preview Scene Settings 탭.
namespace rocks::editor {

Result<void> AnimationGraphWindow::BuildPreview(const AnimationGraphWindowArgs& args) noexcept {
    auto made = SharedPtr<AnimationGraphPreview>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    preview_ = Move(made.Value());
    Result<void> built = preview_->Build({.editor = args.editor,
                                          .viewports = args.viewports,
                                          .nodes = documents_,
                                          .model = model_,
                                          .asset = asset_,
                                          .object = object_,
                                          .notify = Delegate<void(Text&&, Text&&)>::CreateRaw(
                                              this, &AnimationGraphWindow::NotifyProblem)});
    if (!built) {
        return built;
    }

    auto parameters = SharedPtr<AnimationGraphPreviewParameters>::TryMake(allocator_, allocator_);
    if (!parameters) {
        return Result<void>::Failure(parameters.Error());
    }

    previewParameters_ = Move(parameters.Value());
    return previewParameters_->Initialize(
        {.preview = preview_,
         .names = assets_->Packages().Registry().Names(),
         .ui = {.shaper = args.editor->details.shaper,
                .platform = {.readClipboardText = &platform::ReadClipboardText,
                             .writeClipboardText = &platform::WriteClipboardText},
                .fontSize = InspectorValueFontSize}});
}

Result<void> AnimationGraphWindow::BuildPreviewScene(const AnimationGraphWindowArgs& args,
                                                     ui::DockManager& area) noexcept {
    auto scene = AddAnimationPreviewSceneTab(allocator_, area, AnimationGraphEditorPreviewSceneTab,
                                             *args.editor, args.viewports, preview_->Panel());
    if (!scene) {
        return Result<void>::Failure(scene.Error());
    }

    previewScene_ = Move(scene.Value());
    if (!previewScene_) {
        return Result<void>::Success();
    }

    // Details 뒤에 둔다.
    Result<void> docked = area.Dock(AnimationGraphEditorPreviewSceneTab,
                                    AnimationGraphEditorDetailsTab, ui::DockSide::Center);
    return docked ? area.ActivateTab(AnimationGraphEditorDetailsTab) : Move(docked);
}

void AnimationGraphWindow::ConnectPreviewScene() noexcept {
    if (previewScene_) {
        ConnectPreviewSceneTab(*preview_->Preview()->Viewport(), docks_,
                               AnimationGraphEditorPreviewSceneTab);
    }
}

void AnimationGraphWindow::ReleasePreview() noexcept {
    // 고치던 칸이 미리 보기에 값을 쓸 수 있어 먼저 놓는다.
    if (previewParameters_) {
        previewParameters_->Release();
    }

    if (previewScene_) {
        previewScene_->Release();
    }

    if (preview_) {
        preview_->Release();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
