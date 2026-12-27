// 타일과 광원의 짝마다 가려짐을 적는 CS의 몸통이다(Docs/Design/Renderer 37.5h절 4.5, UE
// LumenSceneDirectLightingShadowMask.usf). 거리장을 추적하는 RadiaLightShadow.rsf와 광선 추적 장면에 쏘는
// RadiaLightRayShadow.rsf가 함께 쓴다. texel마다 광원 함수 × 구름 × 그림자를 8 bit로 쓴다.
//
// 사용 예:
//   float RadiaTraceShadow(RadiaShadowQuery query) { ... }
//
//   [numthreads(8, 8, 1)]
//   void MyShadowCompute(...) { StoreRadiaLightShadow(groupId, thread, threadIndex); }
#pragma once

#include "/Engine/Private/Radia/RadiaTileLighting.rsh"

// 이보다 어두우면 추적하지 않는다.
static const float RadiaShadowMinimum = 0.01;

groupshared uint RadiaTexelVisibility[RadiaLightingTileTexels];

// 가려짐을 찾는 표면과 광원이다. 위치는 표의 0번 view의 카메라에 상대적이다.
struct RadiaShadowQuery {
    uint lightIndex;
    ForwardLight light;
    RadiaLitSurface surface;
    // 광원 쪽 벡터(정규화하지 않는다)와, 단위로 한 그것과 법선의 내적이다.
    float3 toLight;
    float NoL;
    uint2 atlasTexel;
};

// 표면에서 광원이 보이는 비율이다. include하는 .rsf가 정의한다.
float RadiaTraceShadow(RadiaShadowQuery query);

void StoreRadiaLightShadow(uint3 groupId, uint3 thread, uint threadIndex) {
    const uint4 control = RadiaLightingRoot.lightingControl;
    const uint index = UnwrapLinearGroupId(groupId);
    const uint first = control.w * RadiaLightingRoot.lightingLimits.x * RadiaTileMaxLights;
    const uint pair = radiaLightTiles.Load((first + index) * 4u);
    const bool inside = index < radiaLightingState.Load((RadiaLightingStateLightTiles + control.w) * 4u);
    float visibility = 0.0;
    if (inside) {
        const uint tileIndex = pair / RadiaTileMaxLights;
        const uint lightSlot = pair % RadiaTileMaxLights;
        const RadiaLitTile lit = LoadRadiaLitTile(tileIndex);
        const uint lightIndex = radiaTileLights.Load((tileIndex * RadiaTileLightsUints + 1u + lightSlot) * 4u);
        const ForwardLight light = LoadForwardLight(lightIndex);
        const RadiaLitSurface surface = LoadRadiaLitSurface(lit, thread.xy);
        const float3 toLight = RadiaToLight(light, surface.position);
        const float3 irradiance = RadiaIrradiance(lightIndex, light, surface);
        if (surface.valid && any(irradiance > 0.0)) {
            visibility = ComputeLightFunctionMultiplier(surface.position, light.kind, light.lightFunctionRow);
            if (light.kind == ForwardLightKindDirectional) {
                visibility *= DirectLightingCloudShadow(lightIndex, surface.position);
            }

            [branch]
            if (visibility > RadiaShadowMinimum && light.castsShadows) {
                RadiaShadowQuery query;
                query.lightIndex = lightIndex;
                query.light = light;
                query.surface = surface;
                query.toLight = toLight;
                query.NoL = dot(surface.normal, normalize(toLight));
                query.atlasTexel = lit.atlasTexel + thread.xy;
                visibility *= RadiaTraceShadow(query);
            }
        }
    }

    RadiaTexelVisibility[threadIndex] = uint(saturate(visibility) * 255.0 + 0.5);
    GroupMemoryBarrierWithGroupSync();
    if (inside && threadIndex < RadiaLightVisibilityUints) {
        const uint base = threadIndex * 4u;
        const uint packed = RadiaTexelVisibility[base] | (RadiaTexelVisibility[base + 1u] << 8u) |
                            (RadiaTexelVisibility[base + 2u] << 16u) | (RadiaTexelVisibility[base + 3u] << 24u);
        radiaLightVisibility.Store((pair * RadiaLightVisibilityUints + threadIndex) * 4u, packed);
    }
}
