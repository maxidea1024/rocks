#pragma once

#include <AssetRuntime/BulkData.h>
#include <Base/Types.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Meta/Annotations.h>

namespace rocks {

// 볼륨 라이트맵 3D 층 하나다(Docs/Design/Ignis 9.5·14.6.3절 — UE FVolumetricLightmapDataLayer).
// texel byte는 bulk에 있고 크기는 층을 가진 VolumeLightmapData의 차원 × 형식 texel byte다.
//
// - pixelFormat: GraphicsTypes graphics::PixelFormat 번호(색인 RGBA8Uint, ambient RG11B10Ufloat,
// SH·하늘
//   BGRA8Unorm 또는 RGBA8Unorm, directional 가림 R8Unorm — 9.5절 표).
// - data: texel byte(x 가장 빠름, 그다음 y, z). 비면 빈 층이다(예: Stationary sky light가 없으면
//   skyBentNormal).
ROCKS_STRUCT()
struct VolumeLightmapLayer {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Volumetric Lightmap") uint8 pixelFormat = 0;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Volumetric Lightmap") BulkDataRef data;

    graphics::PixelFormat Format() const noexcept {
        return static_cast<graphics::PixelFormat>(pixelFormat);
    }

    bool IsEmpty() const noexcept {
        return data.IsEmpty();
    }
};

} // namespace rocks
