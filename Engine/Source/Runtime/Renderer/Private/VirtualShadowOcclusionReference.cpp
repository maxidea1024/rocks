#include <Renderer/VirtualShadowOcclusionReference.h>

#include <Core/Math/MathUtility.h>
#include <Shared/VirtualShadowPageLayout.h>

#include "VirtualShadowPageCells.h"

namespace rocks::render {

namespace virtual_shadow_occlusion_reference {

using namespace virtual_shadow_cells;
using Page = VirtualShadowPageReference::Page;

// 2^-20과 2^-9다.
constexpr double DepthSlack = 1.0 / 1048576.0;
constexpr double DistanceTexels = 1.0 / 512.0;
// 이보다 많은 페이지에 걸친 상자는 보지 않는다.
constexpr int32 MaxPages = 4;
// 읽는 사각형의 한 변(HZB의 texel)이다.
constexpr int32 MaxTexels = 4;

// 양 끝을 포함하는 사각형이다.
struct Rect {
    int32 low[2] = {};
    int32 high[2] = {};
};

// mip에서 그릴 페이지를 감싼 사각형이다. 없으면 low가 high보다 크다.
Rect DrawnPages(Span<const uint32> flags, uint32 map, uint32 mip) noexcept {
    const usize base = usize{map} * layout::VirtualShadowMapRectWords +
                       (mip * layout::VirtualShadowRectKinds + layout::VirtualShadowRectDraw) *
                           layout::VirtualShadowRectWords;
    Rect rect;
    for (uint32 axis = 0; axis < 2; ++axis) {
        rect.low[axis] = static_cast<int32>(layout::VirtualShadowMapPages) -
                         static_cast<int32>(flags[base + axis]);
        rect.high[axis] = static_cast<int32>(flags[base + 2 + axis]) - 1;
    }

    return rect;
}

// 페이지 하나에서 상자보다 확실히 가까운 것이 사각형(페이지 안의 mip 0 texel)을 모두 덮는가다.
bool HidesIn(const VirtualShadowHzbReference& hzb, uint32 page, uint32 mip, const Rect& texels,
             double depth) noexcept {
    for (int32 y = texels.low[1] >> mip; y <= texels.high[1] >> mip; ++y) {
        for (int32 x = texels.low[0] >> mip; x <= texels.high[0] >> mip; ++x) {
            const float furthest =
                hzb.At(page, mip, static_cast<uint32>(x), static_cast<uint32>(y));
            if (depth >= static_cast<double>(furthest)) {
                return false;
            }
        }
    }

    return true;
}

} // namespace virtual_shadow_occlusion_reference

VirtualShadowOcclusionSlack VirtualShadowOcclusionSlackOf(const VirtualShadowMap& map,
                                                          const Vec3d& camera,
                                                          double depth) noexcept {
    using namespace virtual_shadow_occlusion_reference;
    if (map.projection.orthographic) {
        return {DepthSlack, 1.0};
    }

    const double away = (map.projection.origin - camera).Length() * depth / map.projection.nearZ;
    return {depth * DepthSlack * (1.0 + away), 1.0 + away * DistanceTexels};
}

VirtualShadowOcclusion FindVirtualShadowOcclusion(const VirtualShadowOcclusionInputs& inputs,
                                                  const VirtualShadowOcclusionBox& box) noexcept {
    using namespace virtual_shadow_occlusion_reference;
    constexpr double PageTexels = layout::VirtualShadowPageTexels;
    constexpr int32 HzbTexels = layout::VirtualShadowHzbPageTexels;
    const VirtualShadowMap& map = inputs.maps[box.map];
    const Rect drawn = DrawnPages(inputs.flags, box.map, box.mip);
    Rect pages;
    for (uint32 axis = 0; axis < 2; ++axis) {
        pages.low[axis] =
            math::Max(math::FloorToInt32(box.low[axis] / PageTexels), drawn.low[axis]);
        pages.high[axis] =
            math::Min(math::FloorToInt32(box.high[axis] / PageTexels), drawn.high[axis]);
        if (pages.high[axis] - pages.low[axis] >= MaxPages) {
            return VirtualShadowOcclusion::Visible;
        }
    }

    const VirtualShadowOcclusionSlack slack =
        VirtualShadowOcclusionSlackOf(map, inputs.camera, box.depth);
    const double depth = box.depth + slack.depth;
    // HZB의 mip 0 texel로, 맵의 왼쪽 위에서 잰 사각형이다.
    Rect wide;
    for (uint32 axis = 0; axis < 2; ++axis) {
        wide.low[axis] = math::FloorToInt32(box.low[axis] * 0.5 - slack.texels);
        wide.high[axis] = math::FloorToInt32(box.high[axis] * 0.5 + slack.texels);
    }

    uint32 mip = 0;
    while (mip + 1 < layout::VirtualShadowHzbMips &&
           ((wide.high[0] >> mip) - (wide.low[0] >> mip) >= MaxTexels ||
            (wide.high[1] >> mip) - (wide.low[1] >> mip) >= MaxTexels)) {
        ++mip;
    }

    const uint32 draws =
        box.toStatic ? layout::VirtualShadowTableDrawStatic : layout::VirtualShadowTableDrawDynamic;
    const uint32 row = VirtualShadowPoolRowPages(static_cast<uint32>(inputs.pages.Size()));
    bool deferred = false;
    for (int32 y = pages.low[1]; y <= pages.high[1]; ++y) {
        for (int32 x = pages.low[0]; x <= pages.high[0]; ++x) {
            const uint32 entry =
                inputs.table[CellOf(map, box.mip, static_cast<uint32>(x), static_cast<uint32>(y))];
            if ((entry & draws) == 0) {
                continue;
            }

            const uint32 number = ((entry >> layout::VirtualShadowTablePageYShift) &
                                   layout::VirtualShadowTablePageMask) *
                                      row +
                                  ((entry >> layout::VirtualShadowTablePageXShift) &
                                   layout::VirtualShadowTablePageMask);
            const Page& page = inputs.pages[number];
            if (!page.hzbReady && (box.afterHzb || !page.hzbPrevious)) {
                return VirtualShadowOcclusion::Visible;
            }

            const int32 origin[2] = {x * HzbTexels, y * HzbTexels};
            Rect inside;
            for (uint32 axis = 0; axis < 2; ++axis) {
                inside.low[axis] = math::Clamp(wide.low[axis] - origin[axis], 0, HzbTexels - 1);
                inside.high[axis] = math::Clamp(wide.high[axis] - origin[axis], 0, HzbTexels - 1);
            }

            if (!HidesIn(*inputs.hzb, number, mip, inside, depth)) {
                return VirtualShadowOcclusion::Visible;
            }

            deferred = deferred || !page.hzbReady;
        }
    }

    return deferred ? VirtualShadowOcclusion::Deferred : VirtualShadowOcclusion::Hidden;
}

} // namespace rocks::render
