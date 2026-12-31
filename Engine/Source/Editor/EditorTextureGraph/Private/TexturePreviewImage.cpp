#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TexturePreviewImage.h"

#include "EditorTextureGraphLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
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

Vec2 TexturePreviewImage::ComputeDesiredSize(float) const noexcept {
    return {size_, size_};
}

Result<void> TexturePreviewImage::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::Geometry& area = GetGeometry();
    const float width = math::Min(area.size.x, area.size.y * aspect_);
    const Vec2 size(width, width / aspect_);
    const Vec2 at = (area.size - size) * 0.5f;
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
