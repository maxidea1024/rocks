#include "MaterialFlatView.h"

#include "../EditorMaterialLog.h"
#include "MaterialFlatPixels.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiCore/InputMetrics.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Materials/MaterialBrush.h>

namespace rocks::editor {

namespace {

constexpr LinearColor FlatBackdrop{0.0f, 0.0f, 0.0f, 1.0f};
constexpr LinearColor FlatImageTint{1.0f, 1.0f, 1.0f, 1.0f};
// 경계선의 굵기(픽셀)다.
constexpr int32 FlatBorderPixels = 1;
// 바탕 위의 층이다.
constexpr int32 FlatBackgroundLayer = 1;
constexpr int32 FlatImageLayer = 2;

} // namespace

MaterialFlatView::MaterialFlatView(Allocator& allocator, ui::UiRenderer& renderer) noexcept
    : Element(allocator), allocator_(allocator), checker_(allocator, renderer) {
    SetClipping(ui::ElementClipping::ClipToBounds);
}

MaterialFlatView::~MaterialFlatView() noexcept = default;

Result<void> MaterialFlatView::Initialize(ui::MenuAnchor::MenuFactory&& menu,
                                          Delegate<void()>&& onZoomed) noexcept {
    auto anchor = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!anchor) {
        return Result<void>::Failure(anchor.Error());
    }

    if (auto added = TryAddChild(anchor.Value()); !added) {
        return added;
    }

    menu_ = Move(anchor.Value());
    menu_->SetMenuFactory(Move(menu));
    onZoomed_ = Move(onZoomed);
    return Result<void>::Success();
}

void MaterialFlatView::Release() noexcept {
    onZoomed_ = {};
    if (menu_) {
        menu_->DisconnectMenu();
    }

    brush_.Reset();
    checker_.Release();
    InvalidatePaint();
}

void MaterialFlatView::SetBrush(SharedPtr<ui::MaterialBrush> brush) noexcept {
    brush_ = Move(brush);
    InvalidatePaint();
}

void MaterialFlatView::SetLook(const MaterialFlatLook& look) noexcept {
    if (look == look_) {
        return;
    }

    look_ = look;
    layout_.SetBorder(look.showsBorder ? FlatBorderPixels : 0);
    UpdateChecker();
    InvalidatePaint();
}

void MaterialFlatView::SetImageSize(IntVec2 size) noexcept {
    layout_.SetImageSize(size);
    InvalidatePaint();
}

void MaterialFlatView::ResetZoom() noexcept {
    layout_.Reset();
    InvalidatePaint();
}

void MaterialFlatView::UpdateChecker() noexcept {
    if (look_.background != MaterialPreviewBackground::Checkerboard) {
        checker_.Release();
        return;
    }

    const float cell = static_cast<float>(look_.checkerSize) * layout_.Scale() * 0.5f;
    if (checker_.Set(look_.checkerColors, math::RoundToInt32(cell))) {
        InvalidatePaint();
    }
}

bool MaterialFlatView::TakePainted() noexcept {
    const bool painted = isPainted_;
    isPainted_ = false;
    return painted;
}

Vec2 MaterialFlatView::ComputeDesiredSize(float) const noexcept {
    // 독 칸이 크기를 정한다.
    return {};
}

Result<void> MaterialFlatView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const MaterialFlatPixels pixels(geometry);
    if (!(pixels.Size() == layout_.Viewport()) || pixels.Scale() != layout_.Scale()) {
        layout_.SetViewport(pixels.Size(), pixels.Scale());
        UpdateChecker();
        InvalidatePaint();
    }

    return menu_ ? menu_->ArrangeIfNeeded(
                       geometry.MakeChild({}, ui::AffineTransform2D{1, 0, 0, 1, 0, 0}, {}, {}))
                 : Result<void>::Success();
}

Result<void> MaterialFlatView::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    isPainted_ = true;
    const auto fill = [&](const ui::Geometry& at, const LinearColor& color, int32 above) noexcept {
        return list.TryAddBox({.geometry = at, .color = color, .layer = layer + above});
    };
    if (auto drawn = fill(GetGeometry(), FlatBackdrop, 0); !drawn || !brush_) {
        return drawn;
    }

    const MaterialFlatPixels pixels(GetGeometry());
    const IntVec2 origin = layout_.Origin();
    const IntVec2 size = layout_.Size();
    if (look_.showsBorder) {
        const LinearColor color = LinearColor::FromSRGB(look_.borderColor);
        const int32 wide = size.x + 2 * FlatBorderPixels;
        const IntVec2 corner{origin.x - FlatBorderPixels, origin.y - FlatBorderPixels};
        const struct {
            IntVec2 at;
            IntVec2 size;
        } lines[] = {{corner, {wide, FlatBorderPixels}},
                     {{corner.x, origin.y + size.y}, {wide, FlatBorderPixels}},
                     {{corner.x, origin.y}, {FlatBorderPixels, size.y}},
                     {{origin.x + size.x, origin.y}, {FlatBorderPixels, size.y}}};
        for (const auto& line : lines) {
            if (auto drawn = fill(pixels.Rect(line.at, line.size), color, FlatBackgroundLayer);
                !drawn) {
                return drawn;
            }
        }
    }

    const Result<void> behind =
        look_.background == MaterialPreviewBackground::Checkerboard
            ? checker_.Paint(list, layer + FlatBackgroundLayer, pixels, origin, size)
            : fill(pixels.Rect(origin, size), LinearColor::FromSRGB(look_.backgroundColor),
                   FlatBackgroundLayer);
    if (!behind || !brush_->IsRendererAlive()) {
        return behind ? Result<void>::Success() : Result<void>::Failure(behind.Error());
    }

    return list.TryAddBrush(pixels.Rect(origin, size), brush_->MakeBrush(), FlatImageTint,
                            layer + FlatImageLayer);
}

Optional<Vec2d> MaterialFlatView::PixelOf(Vec2 position) const noexcept {
    ui::AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return {};
    }

    const Vec2 local = inverse.Apply(position);
    const double scale = static_cast<double>(layout_.Scale());
    return Optional<Vec2d>(Vec2d{local.x * scale, local.y * scale});
}

void MaterialFlatView::OpenMenu(Vec2d pixel, uint32 user) noexcept {
    if (!menu_) {
        return;
    }

    const double scale = static_cast<double>(layout_.Scale());
    const Vec2 local{static_cast<float>(pixel.x / scale), static_cast<float>(pixel.y / scale)};
    if (auto opened = menu_->OpenAt(local, user, ui::FocusCause::Pointer); !opened) {
        Log::Warning(LogEditorMaterial, "The material preview menu could not open ({Error})",
                     ErrorCodeName(opened.Error()));
    }
}

ui::PointerReply MaterialFlatView::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    const Optional<Vec2d> at = PixelOf(event.position);
    if (!at) {
        return {};
    }

    ui::PointerReply reply;
    switch (event.type) {
    case ui::PointerEventType::Down:
        reply.handled = true;
        if (!isDragging_ && (event.button == input::MouseButton::Right ||
                             event.button == input::MouseButton::Middle)) {
            isDragging_ = true;
            dragButton_ = event.button;
            dragPixel_ = *at;
            dragTravel_ = 0.0f;
        }

        reply.capture = isDragging_;
        break;
    case ui::PointerEventType::Move: {
        if (!isDragging_) {
            break;
        }

        reply.handled = true;
        if (!layout_.CanPan()) {
            // 밀 곳이 없으면 끌기가 아니라 클릭이다(떼면 메뉴가 열린다).
            break;
        }

        const Vec2d delta{at->x - dragPixel_.x, at->y - dragPixel_.y};
        const bool wasClick = dragTravel_ <= ui::PointerDragThreshold;
        if (wasClick) {
            dragTravel_ = static_cast<float>(math::Sqrt(delta.x * delta.x + delta.y * delta.y)) /
                          layout_.Scale();
            if (dragTravel_ <= ui::PointerDragThreshold) {
                break;
            }
        }

        // 문턱까지의 움직임도 함께 옮긴다. 누른 자리가 포인터를 따라간다.
        dragPixel_ = *at;
        if (layout_.Pan(delta)) {
            InvalidatePaint();
        }

        break;
    }
    case ui::PointerEventType::Up:
        if (!isDragging_) {
            break;
        }

        reply.handled = true;
        if (event.button != dragButton_) {
            reply.capture = true;
            break;
        }

        isDragging_ = false;
        reply.releaseCapture = true;
        if (dragButton_ == input::MouseButton::Right && dragTravel_ <= ui::PointerDragThreshold) {
            OpenMenu(*at, event.userId);
        }

        break;
    case ui::PointerEventType::Wheel: {
        reply.handled = true;
        wheelRemainder_ += event.wheel;
        const int32 steps = static_cast<int32>(wheelRemainder_);
        if (steps == 0) {
            break;
        }

        wheelRemainder_ -= static_cast<float>(steps);
        if (layout_.ZoomBy(steps, *at)) {
            InvalidatePaint();
        }

        // 한계에 닿아도 배율 글이 또렷해진다.
        onZoomed_.ExecuteIfBound();
        break;
    }
    case ui::PointerEventType::Cancel:
        isDragging_ = false;
        break;
    }

    return reply;
}

void MaterialFlatView::OnPointerCaptureLost(ui::PointerSource, uint32, uint32) noexcept {
    isDragging_ = false;
}

input::MouseCursor MaterialFlatView::QueryMouseCursor(Vec2) const noexcept {
    return isDragging_ && dragTravel_ > ui::PointerDragThreshold && layout_.CanPan()
               ? input::MouseCursor::Move
               : input::MouseCursor::Arrow;
}

} // namespace rocks::editor
