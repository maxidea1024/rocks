#include "EditorThumbnailStage.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/EditorViewSettings.h>
#include <EditorFramework/Rendering/PreviewWorldHost.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorViewport/AssetPreviewSettings.h>
#include <EditorViewport/EditorViewportViewFill.h>

// 에셋 썸네일 무대다(Docs/Design/RocksStrata 52.4절 3).
namespace rocks::editor {

namespace {

// UE 썸네일 카메라다(ThumbnailHelpers.cpp — 화각, 원근으로 넘치는 만큼의 여유, 최소 거리 cm).
constexpr double ThumbnailFovDegrees = 30.0;
constexpr double ThumbnailBoundsScale = 1.15;
constexpr double ThumbnailMinimumDistance = 48.0;
// 콘텐츠가 다 올라온 뒤 그려야 하는 프레임 수다(마지막으로 올라온 자원이 실린 다음 프레임까지).
constexpr uint32 ThumbnailSettledFrames = 2;

} // namespace

EditorViewportCamera ThumbnailCamera(const AssetThumbnailPose& pose) noexcept {
    EditorViewportCamera camera;
    camera.fovDegrees = ThumbnailFovDegrees;
    const Rotator<double> rotation(pose.pitch, pose.yaw, 0.0);
    const double halfFov = math::DegreesToRadians(ThumbnailFovDegrees * 0.5);
    const double distance = math::Max(pose.radius * ThumbnailBoundsScale / math::Tan(halfFov),
                                      ThumbnailMinimumDistance);
    const Vec3d center = pose.bounds.Center();
    camera.perspective = {
        .location = center - rotation.Vector() * distance, .rotation = rotation, .lookAt = center};
    return camera;
}

Result<UniquePtr<AssetThumbnailStage>>
EditorThumbnailStage::Make(Allocator& allocator, const AssetEditorPreviewArgs& preview) noexcept {
    using Made = Result<UniquePtr<AssetThumbnailStage>>;
    if (preview.worlds == nullptr || preview.scenes == nullptr || !preview.worlds->IsReady()) {
        return Made::Failure(ErrorCode::NotReady);
    }

    const AssetPreviewProfile profile(allocator);
    auto scene = EditorPreviewScene::Create(allocator, *preview.worlds, "AssetThumbnail", profile);
    if (!scene) {
        return Made::Failure(scene.Error());
    }

    auto stage =
        UniquePtr<EditorThumbnailStage>::TryMake(allocator, *preview.scenes, Move(scene.Value()));
    return stage ? Made::Success(UniquePtr<AssetThumbnailStage>(Move(stage.Value())))
                 : Made::Failure(stage.Error());
}

EditorThumbnailStage::EditorThumbnailStage(ShellSceneRendering& scenes,
                                           UniquePtr<EditorPreviewScene>&& scene) noexcept
    : scenes_(scenes), scene_(Move(scene)) {
}

EditorThumbnailStage::~EditorThumbnailStage() noexcept = default;

World& EditorThumbnailStage::GetWorld() noexcept {
    return scene_->GetWorld();
}

Result<void> EditorThumbnailStage::Frame(const AssetThumbnailPose& pose) noexcept {
    const bool isFinite = math::IsFinite(pose.radius) && math::IsFinite(pose.pitch) &&
                          math::IsFinite(pose.yaw) && pose.radius >= 0.0;
    if (!isFinite) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto fitted = scene_->FitToTarget(pose.bounds); !fitted) {
        return fitted;
    }

    camera_ = ThumbnailCamera(pose);
    return Result<void>::Success();
}

Result<void> EditorThumbnailStage::Draw(ui::UiTextureId target) noexcept {
    Stop();
    const IntVec2 size = scenes_.RenderTargetSize(target);
    if (size.x <= 0 || size.y <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto registered = scenes_.Views().Add(scene_->GetWorld(), *this);
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    registration_ = Move(registered.Value());
    target_ = target;
    size_ = size;
    return Result<void>::Success();
}

bool EditorThumbnailStage::IsDrawn() const noexcept {
    return settledFrames_ >= ThumbnailSettledFrames;
}

void EditorThumbnailStage::Stop() noexcept {
    registration_.Reset();
    target_ = ui::NoUiTexture;
    frameIndex_ = 0;
    settledFrames_ = 0;
    isSettledFill_ = false;
}

bool EditorThumbnailStage::FillSceneView(render::ViewDesc& view, render::ViewId id) noexcept {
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
    isSettledFill_ = !scenes_.IsContentLoading();
    return true;
}

void EditorThumbnailStage::OnSceneViewDrawn() noexcept {
    settledFrames_ = isSettledFill_ ? settledFrames_ + 1 : 0;
}

void EditorThumbnailStage::OnSceneChanged() noexcept {
    // 다 그릴 때까지 프레임마다 그린다.
}

} // namespace rocks::editor
