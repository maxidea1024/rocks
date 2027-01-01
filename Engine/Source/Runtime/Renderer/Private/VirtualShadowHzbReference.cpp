#include <Renderer/VirtualShadowHzbReference.h>

#include <Core/Math/MathUtility.h>
#include <Shared/VirtualShadowPageLayout.h>

namespace rocks::render {

namespace virtual_shadow_hzb_reference {

namespace layout = virtual_shadow_layout;

constexpr uint32 SideOf(uint32 mip) noexcept {
    return layout::VirtualShadowHzbPageTexels >> mip;
}

// 페이지 하나의 texel에서 mip이 시작하는 자리다. mip이 VirtualShadowHzbMips면 페이지의 크기다.
constexpr usize StartOf(uint32 mip) noexcept {
    usize start = 0;
    for (uint32 before = 0; before < mip; ++before) {
        start += usize{SideOf(before)} * SideOf(before);
    }

    return start;
}

constexpr usize PageSize = StartOf(layout::VirtualShadowHzbMips);

} // namespace virtual_shadow_hzb_reference

Result<void> VirtualShadowHzbReference::Resize(uint32 pageCount) noexcept {
    texels_.Clear();
    return texels_.TryResize(usize{pageCount} * virtual_shadow_hzb_reference::PageSize);
}

void VirtualShadowHzbReference::Build(uint32 page, Span<const float> depths) noexcept {
    using namespace virtual_shadow_hzb_reference;
    float* const out = texels_.Data() + page * PageSize;
    for (uint32 mip = 0; mip < layout::VirtualShadowHzbMips; ++mip) {
        // 앞의 mip을 거치지 않고 풀에서 바로 구한다.
        const uint32 covered = layout::VirtualShadowPageTexels / SideOf(mip);
        for (uint32 y = 0; y < SideOf(mip); ++y) {
            for (uint32 x = 0; x < SideOf(mip); ++x) {
                float furthest = depths[(usize{y} * layout::VirtualShadowPageTexels + x) * covered];
                for (uint32 texel = 0; texel < covered * covered; ++texel) {
                    const usize column = x * covered + texel % covered;
                    const usize row = y * covered + texel / covered;
                    furthest =
                        math::Min(furthest, depths[row * layout::VirtualShadowPageTexels + column]);
                }

                out[StartOf(mip) + usize{y} * SideOf(mip) + x] = furthest;
            }
        }
    }
}

float VirtualShadowHzbReference::At(uint32 page, uint32 mip, uint32 x, uint32 y) const noexcept {
    using namespace virtual_shadow_hzb_reference;
    return texels_[page * PageSize + StartOf(mip) + usize{y} * SideOf(mip) + x];
}

} // namespace rocks::render
