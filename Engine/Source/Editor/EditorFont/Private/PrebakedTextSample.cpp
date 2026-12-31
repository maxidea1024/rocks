#include "PrebakedTextSample.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// Docs/Design/Font 17.8절.
namespace rocks::editor {

namespace {

namespace prebaked_text_sample_file {

bool IsPositive(float value) noexcept {
    return math::IsFinite(value) && value > 0.0f;
}

// 페이지의 거리장 값 0.5가 글자의 경계이고, 0에서 1까지가 반경의 두 배다(16.7절).
ui::PaintDistanceField MakeField(const PrebakedTextSample::Look& look) noexcept {
    const float spread = look.distanceFieldRadius * 2.0f;
    return {.mode = ui::PaintDistanceFieldMode::Sdf,
            .pixelSpread = spread,
            .emSpread = spread / look.emSize,
            .bias = 0.5f,
            .emSize = look.emSize * look.scale};
}

} // namespace prebaked_text_sample_file

} // namespace

using namespace prebaked_text_sample_file;

PrebakedTextSample::PrebakedTextSample(Allocator& allocator) noexcept
    : Element(allocator), glyphs_(allocator), text_(allocator) {
}

Result<void> PrebakedTextSample::Show(const PrebakedTextLayout& line,
                                      Span<const ui::UiTextureId> textures, StringView text,
                                      const Look& look) noexcept {
    const bool isField = look.distanceFieldRadius != 0.0f;
    if (!IsPositive(look.scale) ||
        (isField && (!IsPositive(look.distanceFieldRadius) || !IsPositive(look.emSize)))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<ui::PaintGlyph> glyphs(glyphs_.GetAllocator());
    if (auto reserved = glyphs.TryReserve(line.quads.Size()); !reserved) {
        return reserved;
    }

    const ui::PaintDistanceField field = isField ? MakeField(look) : ui::PaintDistanceField{};
    for (const PrebakedTextQuad& quad : line.quads) {
        if (quad.page >= textures.Size() || textures[quad.page] == ui::NoUiTexture) {
            continue;
        }

        if (auto added = glyphs.TryPushBack(ui::PaintGlyph{.position = quad.position * look.scale,
                                                           .size = quad.size * look.scale,
                                                           .resource = textures[quad.page],
                                                           .uv = quad.uv,
                                                           .distanceField = field});
            !added) {
            return added;
        }
    }

    if (auto assigned = text_.TryAssign(text); !assigned) {
        return assigned;
    }

    glyphs_ = Move(glyphs);
    size_ = line.size * look.scale;
    InvalidateLayout();
    InvalidatePaint();
    return Result<void>::Success();
}

void PrebakedTextSample::Clear() noexcept {
    glyphs_.Clear();
    text_.Clear();
    size_ = {};
    InvalidateLayout();
    InvalidatePaint();
}

Vec2 PrebakedTextSample::ComputeDesiredSize(float) const noexcept {
    return size_;
}

Result<void> PrebakedTextSample::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    return glyphs_.IsEmpty()
               ? Result<void>::Success()
               : list.TryAddGlyphRun(GetGeometry(), glyphs_.View(), list.ForegroundColor(), layer);
}

ui::AccessibleRole PrebakedTextSample::GetAccessibleRole() const noexcept {
    return ui::AccessibleRole::Text;
}

Text PrebakedTextSample::DefaultAccessibleText() const noexcept {
    return Text::FromValue(text_.View());
}

} // namespace rocks::editor
