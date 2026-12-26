#pragma once

#include <Core/Math/IntVector.h>
#include <EditorFramework/Rendering/SceneViewTarget.h>
#include <UiCore/Element.h>

namespace rocks::editor {

class ShellSceneRendering;

// Tryout 게임 화면 요소다(Docs/Design/RocksStrata 53.2절 STD351 — UE의 FSceneViewport 자리).
// TryoutGameScreen이 세션마다 만들고, 레벨 viewport가 편집 화면 자리에 끼운다. 배치 크기의 렌더
// 타깃을 쥐고 받은 자리를 다 채운다. 게임 장면이 아직 없으면 검은 화면이다.
//
// 사용 예:
//   auto view = SharedPtr<TryoutGameView>::TryMake(allocator, allocator, &scenes);
//   viewports.Show(view.Value());
//   ... view를 채울 때: view.outputTarget = view.Value()->TargetHandle();
//   ... 장면 프레임이 받아들여진 뒤: view.Value()->NoteDrawn();
//
// 수명: scenes는 이 요소보다 오래 산다. 셸 UI 스레드 전용이다.
class TryoutGameView final : public ui::Element {
    ROCKS_UI_ELEMENT(TryoutGameView, Element)

public:
    TryoutGameView(Allocator& allocator, ShellSceneRendering* scenes) noexcept;

    // 화면 크기(물리 픽셀)다. 배치 전이거나 접혔으면 0이다.
    IntVec2 PixelSize() const noexcept {
        return pixelSize_;
    }

    // 지금 화면 크기의 렌더 타깃 handle이다. 타깃이 없으면(장면 렌더가 없거나 만들지 못함) 빈
    // handle이다. 크기를 바꾸면 달라지므로 프레임마다 읽는다.
    render::RenderHandle TargetHandle() const noexcept {
        return target_.Handle(pixelSize_);
    }

    // 렌더 타깃의 UI 텍스처다(self-test 갈무리 — 없으면 빈 id).
    ui::UiTextureId Texture() const noexcept {
        return target_.Texture();
    }

    // 장면 프레임이 타깃을 그렸다. 그 뒤로 장면을 보인다.
    void NoteDrawn() noexcept;

    // 그린 장면을 버리고 검은 화면으로 돌아간다(World가 바뀔 때).
    void DropImage() noexcept;

    // 장면을 보이고 있는지다.
    bool HasImage() const noexcept {
        return image_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    SceneViewTarget target_;
    IntVec2 pixelSize_{};
    // 타깃에 지금 World의 장면이 그려졌다.
    bool image_ = false;
};

} // namespace rocks::editor
