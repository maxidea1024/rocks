#include "AssistantPicture.h"

#include "AgentPicture.h"
#include "AssistantStyle.h"

#include <Core/Math/MathUtility.h>
#include <RasterCodec/RasterDecode.h>
#include <UiCore/Geometry.h>
#include <UiCore/Rendering/UiRenderer.h>

namespace rocks::editor {

namespace {

// 배율이 큰 화면에서도 또렷하게 두 배로 올린다.
constexpr float TextureScale = 2.0f;

} // namespace

AssistantPicture::AssistantPicture(Allocator& allocator, ui::UiRenderer& renderer) noexcept
    : Frame(allocator), allocator_(allocator), renderer_(renderer) {
}

AssistantPicture::~AssistantPicture() noexcept {
    if (texture_ != ui::NoUiTexture) {
        renderer_.ReleaseTexture(texture_);
    }
}

Result<void> AssistantPicture::Build(Span<const uint8> file, Vec2 maxSize) noexcept {
    raster::RasterImage image(allocator_);
    raster::RasterImage small(allocator_);
    Result<void> made = ReadAgentPicture(allocator_, file, {}, image);
    if (!made) {
        return made;
    }

    const Vec2 full(static_cast<float>(image.width), static_cast<float>(image.height));
    const float fit = math::Min(maxSize.x / full.x, maxSize.y / full.y);
    const Vec2 size = full * math::Min(fit, 1.0f);
    const auto side = static_cast<uint32>(math::Ceil(math::Max(size.x, size.y) * TextureScale));
    made = ShrinkAgentPicture(allocator_, image, math::Max(side, 1u), small);
    if (!made) {
        return made;
    }

    auto texture = renderer_.CreateTexture({.width = small.width, .height = small.height},
                                           small.pixels.View());
    if (!texture) {
        return Result<void>::Failure(texture.Error());
    }

    texture_ = texture.Value();
    ui::StyleBrush brush = ui::StyleBrush::RoundedBox(
        LinearColor{1, 1, 1, 1}, AssistantStyle::ChipRadius, LinearColor{0, 0, 0, 0}, 0.0f);
    brush.resource = texture_;
    size_ = {math::Max(size.x, 1.0f), math::Max(size.y, 1.0f)};
    return SetStyleBrush(brush);
}

Vec2 AssistantPicture::MeasureForWidth(float width) noexcept {
    return SizeIn(width);
}

Vec2 AssistantPicture::SizeIn(float width) const noexcept {
    return size_.x > 0 ? size_ * math::Min(1.0f, math::Max(0.0f, width) / size_.x) : size_;
}

Vec2 AssistantPicture::ComputeDesiredSize(float) const noexcept {
    return {size_.x, height_ > 0 ? height_ : size_.y};
}

Result<void> AssistantPicture::Arrange(const ui::Geometry& geometry) noexcept {
    const float height = SizeIn(geometry.size.x).y;
    if (height > 0 && height != height_) {
        height_ = height;
        InvalidateLayout();
    }

    return Frame::Arrange(geometry);
}

} // namespace rocks::editor
