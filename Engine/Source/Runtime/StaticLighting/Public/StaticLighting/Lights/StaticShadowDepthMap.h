#pragma once

#include <AssetRuntime/BulkData.h>
#include <Core/Math/Matrix4.h>
#include <Meta/Annotations.h>

namespace rocks {

// Stationary 광원 하나의 정적 그림자 깊이 맵이다(Docs/Design/Ignis 14.6.3절 — UE
// FStaticShadowDepthMapData, MapBuildDataRegistry.h). UE 런타임은 Forward directional 광원·반투명·
// 볼륨 조명·volumetric fog에서 이동 객체의 정적 그림자로 쓴다. 형식만 IG1이 두고 채우는 것은
// IG6, 렌더 쪽 사용은 RS7e다.
//
// - worldToLight: World(cm) → 광원 깊이 공간 행렬(UE WorldToLight).
// - sizeX·sizeY: 깊이 표본 격자 크기, 0이면 깊이 맵이 없다(둘 다 0).
// - depthSamples: half float sizeX × sizeY개(행 우선, little-endian — UE DepthSamples).
ROCKS_STRUCT()
struct StaticShadowDepthMap {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Static Shadow") Mat4d worldToLight;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Static Shadow") uint32 sizeX = 0;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Static Shadow") uint32 sizeY = 0;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Static Shadow") BulkDataRef depthSamples;

    bool IsEmpty() const noexcept {
        return sizeX == 0 && sizeY == 0;
    }
};

} // namespace rocks
