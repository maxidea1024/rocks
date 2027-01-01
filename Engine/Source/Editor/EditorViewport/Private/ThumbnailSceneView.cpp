#include <EditorViewport/ThumbnailSceneView.h>

#include <Core/Move.h>
#include <EditorFramework/Rendering/EditorViewSettings.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorViewport/EditorViewportViewFill.h>

namespace rocks::editor {

Result<void> ThumbnailSceneView::Start(World& world, const EditorViewportCamera& camera,
                                       ui::UiTextureId target) noexcept {
    Stop();
    const IntVec2 size = scenes_.RenderTargetSize(target);
    if (size.x <= 0 || size.y <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto registered = scenes_.Views().Add(world, *this);
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    registration_ = Move(registered.Value());
    camera_ = camera;
    target_ = target;
    size_ = size;
    return Result<void>::Success();
}

bool ThumbnailSceneView::IsDrawn() const noexcept {
    return gate_.IsDrawn();
}

bool ThumbnailSceneView::HasFrame() const noexcept {
    return gate_.HasFrame();
}

void ThumbnailSceneView::Stop() noexcept {
    registration_.Reset();
    target_ = ui::NoUiTexture;
    frameIndex_ = 0;
    gate_.Reset();
}

bool ThumbnailSceneView::FillSceneView(render::ViewDesc& view, render::ViewId id) noexcept {
    // 다 그린 타깃은 서비스가 읽는 동안 다시 그리지 않는다.
    if (IsDrawn()) {
        return false;
    }

    FillEditorViewSettings(view);
    // 여러 프레임을 쌓지 않고, 시간에 따라 움직이는 머티리얼은 0초의 모습이다.
    view.post.antiAliasing = render::AntiAliasingMethod::Fxaa;
    view.time = 0.0f;
    view.realTime = 0.0f;
    view.deltaTime = 0.0f;
    const EditorViewportViewInput input{.id = id,
                                        .size = size_,
                                        .target = scenes_.RenderTargetHandle(target_),
                                        .frameIndex = frameIndex_,
                                        .cut = frameIndex_ == 0,
                                        .editorView = false};
    if (!FillEditorViewportView(camera_, input, view)) {
        return false;
    }

    ++frameIndex_;
    gate_.Fill(scenes_.IsContentLoading(), scenes_.AreTexturesSettled());
    return true;
}

void ThumbnailSceneView::OnSceneViewDrawn() noexcept {
    gate_.NoteDrawn();
}

void ThumbnailSceneView::OnSceneChanged() noexcept {
    // 다 그릴 때까지 프레임마다 그린다.
}

} // namespace rocks::editor
