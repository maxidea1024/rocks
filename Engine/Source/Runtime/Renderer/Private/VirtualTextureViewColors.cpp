#include <Renderer/VirtualTextureViewColors.h>

#include <Core/Math/MathUtility.h>
#include <Shared/VirtualTextureViewColors.h>

namespace rocks::render {

namespace {

namespace colors = virtual_texture_view_colors;

static_assert(VirtualTextureLevelColorCount == colors::VirtualTextureLevelColorCount);

Vec3 ColorOf(const float (&values)[3]) noexcept {
    return Vec3(values[0], values[1], values[2]);
}

} // namespace

Vec3 VirtualTextureResidencyColor(uint32 difference) noexcept {
    const uint32 last = colors::VirtualTextureResidencyColorCount - 1;
    return ColorOf(colors::VirtualTextureResidencyColors[math::Min(difference, last)]);
}

Vec3 VirtualTextureLevelColor(uint32 level) noexcept {
    return ColorOf(colors::VirtualTextureLevelColors[level % VirtualTextureLevelColorCount]);
}

Vec3 VirtualTextureUnreadColor() noexcept {
    return ColorOf(colors::VirtualTextureUnreadColor);
}

} // namespace rocks::render
