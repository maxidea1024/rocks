#include "AnimationPreviewSceneTab.h"

#include "AnimationPreview.h"
#include "AnimationPreviewPanel.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/PreviewSceneTab.h>

namespace rocks::editor {

Result<SharedPtr<PreviewSceneTab>> AddAnimationPreviewSceneTab(
    Allocator& allocator, ui::DockManager& area, StringView tab, const AssetEditorArgs& editor,
    EditorViewportModuleApi* viewports, const SharedPtr<AnimationPreviewPanel>& panel,
    Delegate<Result<SharedPtr<ui::Element>>(const SharedPtr<ui::Element>&)>&& wrap) noexcept {
    using Made = Result<SharedPtr<PreviewSceneTab>>;
    if (!panel || panel->Preview() == nullptr) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    if (viewports == nullptr) {
        return Made::Success({});
    }

    auto made = SharedPtr<PreviewSceneTab>::TryMake(allocator);
    if (!made) {
        return made;
    }

    if (auto started = made.Value()->Start(
            {.viewports = viewports,
             .settings = editor.preview.settings,
             .commands = editor.preview.commands,
             .shaper = editor.details.shaper,
             .scene = Delegate<EditorPreviewScene*()>::CreateLambda(
                 [weak = WeakPtr<AnimationPreviewPanel>(panel)]() noexcept -> EditorPreviewScene* {
                     const SharedPtr<AnimationPreviewPanel> shown = weak.Lock();
                     const AnimationPreview* const preview = shown ? shown->Preview() : nullptr;
                     return preview != nullptr ? preview->Scene() : nullptr;
                 }),
             .wrap = Move(wrap)});
        !started) {
        return Made::Failure(started.Error());
    }

    if (auto registered = RegisterPreviewSceneTab(allocator, area, tab, made.Value());
        !registered) {
        return Made::Failure(registered.Error());
    }

    return made;
}

} // namespace rocks::editor
