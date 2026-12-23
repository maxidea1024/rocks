#pragma once

#include <Core/Math/Vector4.h>
#include <IgnisCore/Atlas/LightmapAtlasSize.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>

namespace rocks::ignis {

// 할당 하나가 놓인 자리다. x·y는 할당의 왼쪽 위 texel이다(테두리 포함).
struct LightmapAtlasPlacement {
    // LightmapAtlasLayout::atlases의 번호다. BakeNoIndex면 atlas에 없다.
    uint32 atlas = BakeNoIndex;
    uint32 x = 0;
    uint32 y = 0;
};

// 할당의 라이트맵 UV(0..1)를 atlas UV로 옮기는 배율(xy)과 더하는 값(zw)이다(Docs/Design/Ignis
// 14.15.9절 — UE FLightMapPendingTexture::PostEncode). 두 변이 모두 2보다 크면 테두리 1 texel을 뺀
// 안쪽을, 아니면 할당 전체를 가리킨다.
//
// 예: entry.lightmapCoordinateScaleBias = LightmapCoordinateScaleBias(64, 32, placement, atlas);
ROCKS_IGNISCORE_API Vec4 LightmapCoordinateScaleBias(uint32 width, uint32 height,
                                                     const LightmapAtlasPlacement& placement,
                                                     const LightmapAtlasSize& atlas) noexcept;

} // namespace rocks::ignis
