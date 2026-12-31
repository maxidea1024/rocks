#pragma once

#include "TextureSurfaceRenderer.h"

#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <UiCore/Element.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks::editor {

// 3D 미리보기의 그림을 보이고 카메라를 움직이는 요소다(Docs/Design/TextureGraph.ko.md 7.3절). 끌면
// 도형을 돌리고, 휠은 다가가고, 두 번 누르면 처음 자리로 간다. 텍스처는 TextureSurfacePreview의
// 것이다. UI 스레드 전용이다.
//
// 사용 예:
//   auto canvas = SharedPtr<TextureSurfaceCanvas>::TryMake(allocator, allocator);
//   canvas.Value()->SetOnViewChanged(Delegate<void()>::CreateLambda([this]() noexcept { ... }));
//   canvas.Value()->Show(texture);
class TextureSurfaceCanvas final : public ui::Element {
    ROCKS_UI_ELEMENT(TextureSurfaceCanvas, ui::Element)

public:
    explicit TextureSurfaceCanvas(Allocator& allocator) noexcept;

    // 자리에 꽉 차게 보인다. NoUiTexture면 바탕만 보인다.
    void Show(ui::UiTextureId texture) noexcept;
    void SetOnViewChanged(Delegate<void()>&& changed) noexcept;
    void SetShape(TextureSurfaceShape shape) noexcept;

    const TextureSurfaceView& View() const noexcept {
        return view_;
    }

    bool IsDragging() const noexcept {
        return isDragging_;
    }

    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(ui::PointerSource source, uint32 pointer,
                              uint32 user) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    void ViewChanged() noexcept;

    ui::UiTextureId texture_ = ui::NoUiTexture;
    TextureSurfaceView view_;
    Delegate<void()> changed_;
    bool isDragging_ = false;
    Vec2 dragged_{};
};

} // namespace rocks::editor
