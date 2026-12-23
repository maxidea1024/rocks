#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Rendering/SceneViewProvider.h>
#include <EditorFramework/Rendering/SceneViewRegistration.h>
#include <EditorFramework/Thumbnails/AssetThumbnailStage.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorViewportCamera.h>

namespace rocks::editor {

class ShellSceneRendering;

// 자세를 담는 원근 카메라다(52.1절 UE 값: 화각 30도, 반지름 × 1.15가 화면에 차는 거리, 48 cm 이상).
EditorViewportCamera ThumbnailCamera(const AssetThumbnailPose& pose) noexcept;

// 미리보기 장면으로 만든 썸네일 무대다(Docs/Design/RocksStrata 52.4절 3). 빛·하늘·바닥은 기본
// 프로필이고 사용자 설정을 따르지 않는다. EditorViewport 모듈이 셸에 등록한다.
class EditorThumbnailStage final : public AssetThumbnailStage, private SceneViewProvider {
public:
    // 장면을 만든다. 오류: 셸 장면 재료가 없음 NotReady, 장면 만들기의 오류.
    static Result<UniquePtr<AssetThumbnailStage>>
    Make(Allocator& allocator, const AssetEditorPreviewArgs& preview) noexcept;

    // Make가 쓴다.
    EditorThumbnailStage(ShellSceneRendering& scenes,
                         UniquePtr<EditorPreviewScene>&& scene) noexcept;
    ~EditorThumbnailStage() noexcept override;

    // --- AssetThumbnailStage ---
    World& GetWorld() noexcept override;
    Result<void> Frame(const AssetThumbnailPose& pose) noexcept override;
    Result<void> Draw(ui::UiTextureId target) noexcept override;
    bool IsDrawn() const noexcept override;
    void Stop() noexcept override;

private:
    // --- SceneViewProvider ---
    bool FillSceneView(render::ViewDesc& view, render::ViewId id) noexcept override;
    void OnSceneViewDrawn() noexcept override;
    void OnSceneChanged() noexcept override;

    ShellSceneRendering& scenes_;
    UniquePtr<EditorPreviewScene> scene_;
    EditorViewportCamera camera_{};
    ui::UiTextureId target_{};
    IntVec2 size_{};
    uint32 frameIndex_ = 0;
    // 콘텐츠가 모두 준비된 뒤 이어서 그린 프레임 수다.
    uint32 settledFrames_ = 0;
    // 방금 채운 view가 모두 준비된 콘텐츠를 그리는가다.
    bool isSettledFill_ = false;
    // 장면보다 먼저 놓는다.
    SceneViewRegistration registration_{};
};

} // namespace rocks::editor
