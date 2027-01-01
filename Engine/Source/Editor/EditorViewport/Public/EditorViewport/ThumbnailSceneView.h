#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <EditorFramework/Rendering/SceneViewProvider.h>
#include <EditorFramework/Rendering/SceneViewRegistration.h>
#include <EditorViewport/EditorViewportCamera.h>
#include <EditorViewport/ThumbnailFrameGate.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

class ShellSceneRendering;

// World 하나를 렌더 타깃에 한 장 그리는 썸네일 view다(Docs/Design/RocksStrata 52.4절 3). 장면
// 콘텐츠와 텍스처가 모두 준비된 프레임이 이어지면 다 그린 것이다(ThumbnailFrameGate). 보기 모드는
// Lit, 시간은 0이고 편집 표시 (격자·gizmo·외곽선)는 그리지 않는다.
//
// 사용 예(AssetThumbnailJob):
//   ThumbnailSceneView view_{*args.preview.scenes};
//   Draw(target):  return view_.Start(world, camera, target);
//   IsDrawn():     return Result<bool>::Success(view_.IsDrawn());
//
// 수명: scenes는 이 객체보다 오래 산다. world를 닫으면 Stop을 부른다(그 뒤에 불러도 된다). 셸 UI
// 스레드 전용이다.
class ROCKS_EDITORVIEWPORT_API ThumbnailSceneView final : private SceneViewProvider {
public:
    explicit ThumbnailSceneView(ShellSceneRendering& scenes) noexcept : scenes_(scenes) {
    }

    ThumbnailSceneView(const ThumbnailSceneView&) = delete;
    ThumbnailSceneView& operator=(const ThumbnailSceneView&) = delete;

    // target 전체에 그리기 시작한다. 앞의 그리기는 거둔다. 오류: target이 장면 렌더 서비스의 것이
    // 아님 InvalidArgument, SceneViewRegistry::Add의 오류.
    Result<void> Start(World& world, const EditorViewportCamera& camera,
                       ui::UiTextureId target) noexcept;

    // 준비된 콘텐츠로 그린 프레임이 실렸는가다. 참이면 target을 읽어도 된다(더 그리지 않는다).
    bool IsDrawn() const noexcept;

    // target에 이 장면이 한 번이라도 그려졌는가다. 시간에 쫓기는 쪽이 IsDrawn을 기다리지 않고 읽을
    // 때 쓴다. 아직 읽는 콘텐츠는 빠져 있다.
    bool HasFrame() const noexcept;

    // 그리기를 거둔다. 그리고 있지 않으면 아무 일도 없다.
    void Stop() noexcept;

private:
    // --- SceneViewProvider ---
    bool FillSceneView(render::ViewDesc& view, render::ViewId id) noexcept override;
    void OnSceneViewDrawn() noexcept override;
    void OnSceneChanged() noexcept override;

    ShellSceneRendering& scenes_;
    EditorViewportCamera camera_{};
    ui::UiTextureId target_{};
    IntVec2 size_{};
    uint32 frameIndex_ = 0;
    ThumbnailFrameGate gate_{};
    SceneViewRegistration registration_{};
};

} // namespace rocks::editor
