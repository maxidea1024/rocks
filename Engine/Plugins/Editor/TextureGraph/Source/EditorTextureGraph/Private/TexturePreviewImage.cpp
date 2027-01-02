#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TexturePreviewImage.h"

#include "EditorTextureGraphLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiCore/Geometry.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

constexpr float PreviewProblemIconSize = 24.0f;
constexpr uint32 PreviewTileCount = 2;
constexpr float MaxPreviewZoom = 32.0f;
// 휠 한 칸의 배율이다.
constexpr float PreviewZoomStep = 1.25f;

ui::Geometry PreviewBox(const ui::Geometry& area, Vec2 size, Vec2 at) noexcept {
    return area.MakeChild(size, {1, 0, 0, 1, at.x, at.y}, {}, {});
}

} // namespace

TexturePreviewImage::TexturePreviewImage(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                         float size) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), size_(size) {
}

TexturePreviewImage::~TexturePreviewImage() noexcept = default;

void TexturePreviewImage::ShowTexture(ui::UiTextureId texture, float aspect) noexcept {
    SetReason(Text());
    hasProblem_ = false;
    texture_ = texture;
    aspect_ = aspect > 0.0f ? aspect : 1.0f;
    InvalidatePaint();
}

void TexturePreviewImage::ShowProblem(const Text& reason) noexcept {
    texture_ = ui::NoUiTexture;
    hasProblem_ = true;
    SetReason(reason);
    InvalidatePaint();
}

void TexturePreviewImage::Clear() noexcept {
    ShowTexture(ui::NoUiTexture, 1.0f);
}

void TexturePreviewImage::SetTiled(bool tiled) noexcept {
    if (tiled_ != tiled) {
        tiled_ = tiled;
        InvalidatePaint();
    }
}

void TexturePreviewImage::SetReason(const Text& reason) noexcept {
    // 처음부터 까닭이 없었으면 뗄 것도 없다.
    if (reason.IsEmpty() && !hasProblem_) {
        return;
    }

    if (auto set = ui::SetTextToolTip(*this, allocator_, shaper_, reason); !set) {
        Log::Warning(LogEditorTextureGraph,
                     "The reason of a texture preview could not be shown ({Error})",
                     ErrorCodeName(set.Error()));
    }
}

void TexturePreviewImage::SetZoomable(bool zoomable) noexcept {
    isZoomable_ = zoomable;
    zoom_ = 1.0f;
    offset_ = {};
    SetClipToBounds(zoomable);
    InvalidatePaint();
}

Vec2 TexturePreviewImage::FittedSize() const noexcept {
    const Vec2 area = GetGeometry().size;
    const float width = math::Min(area.x, area.y * aspect_);
    return {width, width / aspect_};
}

bool TexturePreviewImage::FromCenter(Vec2 position, Vec2& out) const noexcept {
    ui::AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return false;
    }

    out = inverse.Apply(position) - GetGeometry().size * 0.5f;
    return true;
}

void TexturePreviewImage::ClampOffset() noexcept {
    const Vec2 spare = (FittedSize() * zoom_ - GetGeometry().size) * 0.5f;
    const Vec2 limit(math::Max(spare.x, 0.0f), math::Max(spare.y, 0.0f));
    offset_ =
        Vec2(math::Clamp(offset_.x, -limit.x, limit.x), math::Clamp(offset_.y, -limit.y, limit.y));
}

ui::PointerReply TexturePreviewImage::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    ui::PointerReply reply;
    Vec2 at;
    if (!isZoomable_ || !FromCenter(event.position, at)) {
        return reply;
    }

    if (event.type == ui::PointerEventType::Wheel) {
        // 포인터 아래의 화소가 그 자리에 머문다.
        const float before = zoom_;
        zoom_ = math::Clamp(zoom_ * platform::PlatformMath::Pow(PreviewZoomStep, event.wheel), 1.0f,
                            MaxPreviewZoom);
        offset_ = at - (at - offset_) * (zoom_ / before);
        ClampOffset();
        InvalidatePaint();
        reply.handled = true;
        return reply;
    }

    if (event.type == ui::PointerEventType::Down) {
        reply.handled = true;
        if (event.clickCount == 2) {
            zoom_ = 1.0f;
            offset_ = {};
            InvalidatePaint();
            return reply;
        }

        isDragging_ = true;
        dragged_ = at;
        reply.capture = true;
        return reply;
    }

    if (!isDragging_) {
        return reply;
    }

    reply.handled = true;
    if (event.type == ui::PointerEventType::Move) {
        offset_ += at - dragged_;
        dragged_ = at;
        ClampOffset();
        InvalidatePaint();
    } else if (event.type == ui::PointerEventType::Up) {
        isDragging_ = false;
        reply.releaseCapture = true;
    }

    return reply;
}

void TexturePreviewImage::OnPointerCaptureLost(ui::PointerSource, uint32, uint32) noexcept {
    isDragging_ = false;
}

Vec2 TexturePreviewImage::ComputeDesiredSize(float) const noexcept {
    return {size_, size_};
}

Result<void> TexturePreviewImage::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::Geometry& area = GetGeometry();
    const Vec2 size = FittedSize() * zoom_;
    const Vec2 at = (area.size - size) * 0.5f + offset_;
    if (texture_ != ui::NoUiTexture) {
        ui::Brush brush;
        brush.mode = ui::BrushMode::Image;
        brush.resource = texture_;
        const uint32 tiles = tiled_ ? PreviewTileCount : 1;
        const Vec2 tile = size / static_cast<float>(tiles);
        for (uint32 index = 0; index < tiles * tiles; ++index) {
            const Vec2 offset(tile.x * static_cast<float>(index % tiles),
                              tile.y * static_cast<float>(index / tiles));
            if (auto added = list.TryAddBrush(PreviewBox(area, tile, at + offset), brush,
                                              LinearColor::White(), layer);
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    const auto draw = [&](const ui::Geometry& box, const ui::StyleBrush& brush) noexcept {
        return list.TryAddBrush(box, brush.Resolve(list.Theme(), list.ColorContext()),
                                LinearColor::White(), layer);
    };
    if (auto background =
            draw(PreviewBox(area, size, at), ui::StyleBrush::Color(ui::ThemeSlot::Recessed));
        !background || !hasProblem_) {
        return background;
    }

    const Vec2 icon(PreviewProblemIconSize, PreviewProblemIconSize);
    return draw(PreviewBox(area, icon, (area.size - icon) * 0.5f),
                ui::StyleBrush::Svg(ui::icons::Warning, icon, ui::ThemeSlot::Warning));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
