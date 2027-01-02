#include <Renderer/VirtualShadowMapData.h>

#include <Core/Math/Matrix4.h>
#include <Platform/Memory.h>
#include <Renderer/VirtualShadowDetail.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Renderer/VirtualShadowScreen.h>
#include <Shared/VirtualShadowPageLayout.h>

namespace rocks::render {

namespace virtual_shadow_map_data {

uint32 FloatWord(double value) noexcept {
    return platform::BitCast<uint32>(static_cast<float>(value));
}

} // namespace virtual_shadow_map_data

void EncodeVirtualShadowMap(const VirtualShadowMap& map, const VirtualShadowScreen& screen,
                            Span<uint32> out) noexcept {
    using namespace virtual_shadow_layout;
    using virtual_shadow_map_data::FloatWord;
    for (uint32& word : out) {
        word = 0;
    }

    const Mat4d clip = VirtualShadowOriginToClip(map.projection);
    for (uint32 row = 0; row < 4; ++row) {
        for (uint32 column = 0; column < 4; ++column) {
            out[VirtualShadowMapClipRows + row * 4 + column] = FloatWord(clip.At(row, column));
        }
    }

    // double로 뺀 뒤 줄인다.
    const Vec3d origin = map.projection.origin - screen.camera;
    out[VirtualShadowMapOrigin] = FloatWord(origin.x);
    out[VirtualShadowMapOrigin + 1] = FloatWord(origin.y);
    out[VirtualShadowMapOrigin + 2] = FloatWord(origin.z);
    out[VirtualShadowMapFlags] = (map.usesStaticLayer ? VirtualShadowMapStaticLayer : 0u) |
                                 (map.clipmap ? VirtualShadowMapClipmap : 0u) |
                                 (map.coarseOnly ? VirtualShadowMapCoarseOnly : 0u) |
                                 (map.frozen ? VirtualShadowMapFrozen : 0u) |
                                 (screen.orthographic ? VirtualShadowMapOrthographicView : 0u);
    out[VirtualShadowMapTable] = map.table;
    out[VirtualShadowMapPageFlags] = map.pageFlags;
    out[VirtualShadowMapMask] = map.mask;
    out[VirtualShadowMapFirstMip] = map.firstMip;
    out[VirtualShadowMapNext] = static_cast<uint32>(map.nextOffset.x);
    out[VirtualShadowMapNext + 1] = static_cast<uint32>(map.nextOffset.y);
    out[VirtualShadowMapStepsLeft] = map.stepsLeft;
    out[VirtualShadowMapBias] = FloatWord(map.detailBias);
    out[VirtualShadowMapLevel] = static_cast<uint32>(map.level);
    out[VirtualShadowMapView] = map.view;
    const double texelSize = VirtualShadowTexelSize(map.projection, 1.0);
    out[VirtualShadowMapTexelSize] = FloatWord(texelSize);
    if (map.mask != VirtualShadowNone) {
        const VirtualShadowMaskReach reach =
            VirtualShadowMaskReachOf(map.sourceSine, texelSize, screen);
        out[VirtualShadowMapMaskRadius] = FloatWord(reach.radius);
        out[VirtualShadowMapThickMaskRadius] = FloatWord(reach.thick);
    }

    out[VirtualShadowMapPixelSize] = FloatWord(screen.pixelSize);
    out[VirtualShadowMapNormalBias] = FloatWord(screen.normalBias);
    out[VirtualShadowMapWorldOffsetRange] = FloatWord(map.worldOffsetRange);
    out[VirtualShadowMapDynamicDepthEnd] = FloatWord(map.dynamicDepthEnd);
}

} // namespace rocks::render
