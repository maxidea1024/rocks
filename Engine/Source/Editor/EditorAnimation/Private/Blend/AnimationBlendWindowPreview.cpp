#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationBlendWindow.h"

#include "../Preview/AnimationPreview.h"
#include "../Preview/AnimationPreviewPanel.h"
#include "../Preview/AnimationPreviewSceneTab.h"
#include "../Preview/AnimationSkeletonTreeTab.h"
#include "AnimationBlendCommands.h"
#include "AnimationBlendGrid.h"
#include "Preview/AnimationBlendPreview.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorAnimation/AnimationBlendEditorIds.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/PreviewSceneTab.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Layout/VerticalStack.h>

// 블렌드 창의 미리 보기 연결이다(Docs/Design/AnimationBlend 10.11.5절): Viewport 탭, 격자 화면
// 아래의 재생 막대, Preview Scene Settings 탭, 창의 명령.
namespace rocks::editor {

namespace animation_blend_window_preview {

// 오른쪽 기둥에서 Preview Scene Settings의 몫이다.
constexpr float SceneShare = 0.6f;

} // namespace animation_blend_window_preview

Result<void> AnimationBlendWindow::BuildPreview(const AnimationBlendWindowArgs& args) noexcept {
    auto made = SharedPtr<AnimationBlendPreview>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    preview_ = Move(made.Value());
    if (auto built = preview_->Build(
            {.editor = args.editor,
             .viewports = args.viewports,
             .skeletons = args.skeletons,
             .edits = &edits_,
             .asset = asset_,
             .notify = Delegate<void(Text&&, Text&&)>::CreateLambda(
                 [this](Text&& text, Text&& detail) noexcept { Notify(text, detail, true); })});
        !built) {
        return built;
    }

    auto list = MakeAnimationBlendCommandList(allocator_, args.commandSet, *args.editor->bindings,
                                              preview_);
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    windowCommands_ = Move(list.Value());
    if (auto connected = preview_->Connect(windowCommands_); !connected) {
        return connected;
    }

    grid_->View().SetOnPreviewMoved(AnimationBlendGridView::PreviewHandler::CreateLambda(
        [this](Vec2d input) noexcept { preview_->SetInput(input); }));
    ShowPreviewInput();
    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>> AnimationBlendWindow::MakeGridContent() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!stack) {
        return Made::Failure(stack.Error());
    }

    Result<void> added = stack.Value()->TryAddSlot(SharedPtr<ui::Element>(grid_), ui::Fill(1.0f));
    if (added) {
        added = stack.Value()->TryAddSlot(preview_->PlaybackBar(), ui::Auto);
    }

    return added ? Made::Success(SharedPtr<ui::Element>(stack.Value()))
                 : Made::Failure(added.Error());
}

Result<void> AnimationBlendWindow::BuildSkeletonTree(const AnimationBlendWindowArgs& args,
                                                     ui::DockManager& area) noexcept {
    auto tree = AddAnimationSkeletonTreeTab(allocator_, area, AnimationBlendSkeletonTreeTab,
                                            *args.editor, preview_->Panel());
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    skeletonTree_ = Move(tree.Value());
    return Result<void>::Success();
}

Result<void> AnimationBlendWindow::BuildPreviewScene(const AnimationBlendWindowArgs& args,
                                                     ui::DockManager& area) noexcept {
    auto scene = AddAnimationPreviewSceneTab(allocator_, area, AnimationBlendPreviewSceneTab,
                                             *args.editor, args.viewports, preview_->Panel());
    if (!scene) {
        return Result<void>::Failure(scene.Error());
    }

    previewScene_ = Move(scene.Value());
    return previewScene_ ? area.Dock(AnimationBlendPreviewSceneTab, AnimationBlendAssetBrowserTab,
                                     ui::DockSide::Top, animation_blend_window_preview::SceneShare)
                         : Result<void>::Success();
}

void AnimationBlendWindow::ConnectPreviewScene() noexcept {
    if (previewScene_) {
        ConnectPreviewSceneTab(*preview_->Preview()->Viewport(), docks_,
                               AnimationBlendPreviewSceneTab);
    }
}

void AnimationBlendWindow::UpdatePreview() noexcept {
    preview_->Update();
    ShowPreviewInput();
}

void AnimationBlendWindow::ShowPreviewInput() noexcept {
    grid_->View().SetPreview(preview_->Input(), preview_->SmoothedInput());
}

void AnimationBlendWindow::ReleasePreview() noexcept {
    // 만들다 실패한 창에는 앞의 것만 있다.
    if (grid_) {
        grid_->View().SetOnPreviewMoved({});
    }

    if (skeletonTree_) {
        skeletonTree_->Release();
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
