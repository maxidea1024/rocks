#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureSurfaceCanvas.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/ThemeColors.h>

namespace rocks::editor {

namespace {

constexpr float SurfaceCanvasMinSize = 128.0f;
// 창 한 단위를 끌 때 도는 각(라디안)이다.
constexpr float SurfaceTurnPerUnit = 0.01f;
constexpr float SurfaceMaxPitch = 1.5f;
constexpr float SurfaceMinDistance = 1.6f;
constexpr float SurfaceMaxDistance = 10.0f;
constexpr float SurfaceZoomStep = 0.9f;

} // namespace

TextureSurfaceCanvas::TextureSurfaceCanvas(Allocator& allocator) noexcept : Element(allocator) {
}

void TextureSurfaceCanvas::Show(ui::UiTextureId texture) noexcept {
    texture_ = texture;
    InvalidatePaint();
}

void TextureSurfaceCanvas::SetOnViewChanged(Delegate<void()>&& changed) noexcept {
    changed_ = Move(changed);
}

void TextureSurfaceCanvas::SetShape(TextureSurfaceShape shape) noexcept {
    if (view_.shape != shape) {
        view_.shape = shape;
        ViewChanged();
    }
}

void TextureSurfaceCanvas::ViewChanged() noexcept {
    changed_.ExecuteIfBound();
}

ui::PointerReply TextureSurfaceCanvas::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    ui::PointerReply reply;
    if (event.type == ui::PointerEventType::Wheel) {
        view_.distance =
            math::Clamp(view_.distance * platform::PlatformMath::Pow(SurfaceZoomStep, event.wheel),
                        SurfaceMinDistance, SurfaceMaxDistance);
        ViewChanged();
        reply.handled = true;
        return reply;
    }

    if (event.type == ui::PointerEventType::Down) {
        reply.handled = true;
        if (event.clickCount == 2) {
            view_ = {.shape = view_.shape};
            ViewChanged();
            return reply;
        }

        isDragging_ = true;
        dragged_ = event.position;
        reply.capture = true;
        return reply;
    }

    if (!isDragging_) {
        return reply;
    }

    reply.handled = true;
    if (event.type == ui::PointerEventType::Move) {
        const Vec2 moved = event.position - dragged_;
        dragged_ = event.position;
        view_.yaw -= moved.x * SurfaceTurnPerUnit;
        view_.pitch = math::Clamp(view_.pitch + moved.y * SurfaceTurnPerUnit, -SurfaceMaxPitch,
                                  SurfaceMaxPitch);
        ViewChanged();
    } else if (event.type == ui::PointerEventType::Up) {
        isDragging_ = false;
        reply.releaseCapture = true;
        // 끄는 동안 거칠게 그린 것을 다시 그린다.
        ViewChanged();
    }

    return reply;
}

void TextureSurfaceCanvas::OnPointerCaptureLost(ui::PointerSource, uint32, uint32) noexcept {
    if (isDragging_) {
        isDragging_ = false;
        ViewChanged();
    }
}

Vec2 TextureSurfaceCanvas::ComputeDesiredSize(float) const noexcept {
    return {SurfaceCanvasMinSize, SurfaceCanvasMinSize};
}

Result<void> TextureSurfaceCanvas::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    if (texture_ == ui::NoUiTexture) {
        const ui::StyleBrush background = ui::StyleBrush::Color(ui::ThemeSlot::Recessed);
        return list.TryAddBrush(GetGeometry(),
                                background.Resolve(list.Theme(), list.ColorContext()),
                                LinearColor::White(), layer);
    }

    ui::Brush brush;
    brush.mode = ui::BrushMode::Image;
    brush.resource = texture_;
    return list.TryAddBrush(GetGeometry(), brush, LinearColor::White(), layer);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
