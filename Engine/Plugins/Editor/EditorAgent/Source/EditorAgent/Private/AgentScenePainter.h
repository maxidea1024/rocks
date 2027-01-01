#pragma once

#include "AgentViewPainter.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorViewport/ThumbnailSceneView.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks::ui {

class UiRenderer;

} // namespace rocks::ui

namespace rocks::editor {

class ShellExtensions;
class ShellSceneRendering;
class ShellTryoutState;

// 셸의 장면 렌더로 그린다.
//
// 사용 예:
//   AgentScenePainter painter(allocator, extensions);
//   painter.SetShell(services->scenes, services->renderer, services->tryout);
//   (void)painter.Start(world, camera, {768, 432});
//   ... 프레임마다: if (painter.Progress() == AgentViewProgress::Ready) {
//   (void)painter.Read(image); } painter.SetShell(nullptr, nullptr, nullptr);   // 셸에서 떨어질 때
//
// 게임 스레드 전용이다. extensions는 이 객체보다 오래 산다.
class AgentScenePainter final : public AgentViewPainter {
public:
    AgentScenePainter(Allocator& allocator, ShellExtensions& extensions) noexcept;
    ~AgentScenePainter() noexcept;
    AgentScenePainter(const AgentScenePainter&) = delete;
    AgentScenePainter& operator=(const AgentScenePainter&) = delete;

    // 지금 셸이다. 앞과 다르면 그리던 것을 거둔다. 셸이 사라지기 전에 null로 부른다.
    void SetShell(ShellSceneRendering* scenes, ui::UiRenderer* renderer,
                  const ShellTryoutState* tryout) noexcept;

    Optional<SceneViewCamera> UserCamera() const noexcept override;
    Result<SceneViewCamera> ReadShown(raster::RasterImage& out) noexcept override;
    Result<void> Start(World& world, const EditorViewportCamera& camera,
                       IntVec2 size) noexcept override;
    AgentViewProgress Progress() const noexcept override;
    Result<void> Read(raster::RasterImage& out) noexcept override;
    void Stop() noexcept override;

private:
    Result<void> ReadTarget(ui::UiTextureId target, raster::RasterImage& out) noexcept;
    // 게임 UI를 image 위에 겹친다.
    Result<void> Overlay(ui::UiTextureId target, raster::RasterImage& image) noexcept;

    Allocator& allocator_;
    ShellExtensions& extensions_;
    ShellSceneRendering* scenes_ = nullptr;
    ui::UiRenderer* renderer_ = nullptr;
    const ShellTryoutState* tryout_ = nullptr;
    // 그리는 동안만 있다. 타깃보다 먼저 놓는다.
    UniquePtr<ThumbnailSceneView> view_;
    ui::UiTextureId target_{};
};

} // namespace rocks::editor
