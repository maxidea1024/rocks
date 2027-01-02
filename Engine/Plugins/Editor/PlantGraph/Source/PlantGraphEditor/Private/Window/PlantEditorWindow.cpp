#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantEditorWindow.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/PreviewSceneTab.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::plant {

PlantEditorWindow::PlantEditorWindow(Allocator& allocator) noexcept
    : allocator_(allocator), preview_(allocator) {
}

PlantEditorWindow::~PlantEditorWindow() noexcept = default;

void PlantEditorWindow::SetValueRange(const PlantValueRange& range) noexcept {
    PlantValueDisplay display = preview_.Display();
    display.range = range;
    preview_.SetDisplay(display);
}

Result<void> PlantEditorWindow::BuildPreviewScene(const editor::AssetEditorArgs& editor,
                                                  editor::EditorViewportModuleApi* viewports,
                                                  ui::DockManager& area, StringView tab,
                                                  StringView beside) noexcept {
    if (viewports == nullptr) {
        return Result<void>::Success();
    }

    auto made = SharedPtr<editor::PreviewSceneTab>::TryMake(allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const PlantPreview* const preview = &preview_;
    if (auto started =
            made.Value()->Start({.viewports = viewports,
                                 .settings = editor.preview.settings,
                                 .commands = editor.preview.commands,
                                 .shaper = editor.details.shaper,
                                 .scene = Delegate<editor::EditorPreviewScene*()>::CreateLambda(
                                     [preview]() noexcept { return preview->Scene(); })});
        !started) {
        return started;
    }

    previewScene_ = Move(made.Value());
    if (auto added = editor::RegisterPreviewSceneTab(allocator_, area, tab, previewScene_);
        !added) {
        return added;
    }

    return area.SetClosedPlace(tab, beside, ui::DockSide::Center);
}

void PlantEditorWindow::ConnectPreviewScene(StringView tab) noexcept {
    if (previewScene_) {
        editor::ConnectPreviewSceneTab(*preview_.Viewport(), docks_, tab);
    }
}

void PlantEditorWindow::ReleasePreview() noexcept {
    if (previewScene_) {
        previewScene_->Release();
    }

    preview_.Release();
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
