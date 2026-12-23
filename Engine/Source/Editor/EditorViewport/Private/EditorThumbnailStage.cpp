#include "EditorThumbnailStage.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/PreviewWorldHost.h>
#include <EditorViewport/AssetPreviewSettings.h>

// 에셋 썸네일 무대다(Docs/Design/RocksStrata 52.4절 3).
namespace rocks::editor {

namespace {

// UE 썸네일 카메라다(ThumbnailHelpers.cpp — 화각, 원근으로 넘치는 만큼의 여유, 최소 거리 cm).
constexpr double ThumbnailFovDegrees = 30.0;
constexpr double ThumbnailBoundsScale = 1.15;
constexpr double ThumbnailMinimumDistance = 48.0;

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
    : scene_(Move(scene)), view_(scenes) {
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
    return view_.Start(scene_->GetWorld(), camera_, target);
}

bool EditorThumbnailStage::IsDrawn() const noexcept {
    return view_.IsDrawn();
}

void EditorThumbnailStage::Stop() noexcept {
    view_.Stop();
}

} // namespace rocks::editor
