// 비출 타일의 광원 고르기·가려짐·조명 CS가 함께 쓰는 자원과 함수다(Docs/Design/Renderer 37.5h절 4.4–4.6). 파라미터 묶음은
// RadiaLighting, 공유 상수는 View·CloudShadowSampling이다. 위치는 첫 Radia view(view 표의 0번, View 상수의 view)의
// 카메라에 상대적인 world다. 광원 자료도 같은 카메라에 상대적이다.
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Private/Common/ComputeDispatch.rsh"
#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Generated/RendererShaders/RadiaLightingParameters.rsh"
#include "/Engine/Generated/RendererShaders/RadiaLightingConstants.rsh"
#include "/Engine/Generated/RendererShaders/CloudShadowSamplingConstants.rsh"
#include "/Engine/Private/Fog/VolumetricCloudShadowSample.rsh"

#define DIRECT_LIGHTING_LIGHT_DATA forwardLight_lightData
#define DIRECT_LIGHTING_LIGHT_GRID forwardLight_lightGrid
#define DIRECT_LIGHTING_SHADOW_ATLAS forwardLight_shadowAtlas
#define DIRECT_LIGHTING_SHADOW_SAMPLER forwardLight_shadowAtlasSampler
#define SUBSURFACE_PROFILE_ATLAS forwardLight_subsurfaceProfileAtlas
#define DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS forwardLight_lightProfileAtlas
#define DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS_SAMPLER forwardLight_lightProfileAtlasSampler
#define DIRECT_LIGHTING_RECT_ATLAS forwardLight_rectLightAtlas
#define DIRECT_LIGHTING_RECT_ATLAS_SAMPLER forwardLight_rectLightAtlasSampler
#define DIRECT_LIGHTING_CLOUD_SHADOW 1
#define DIRECT_LIGHTING_ATMOSPHERE_TRANSMITTANCE 1
#include "/Engine/Private/Lighting/DirectLighting.rsh"
#include "/Engine/Private/Radia/RadiaLightingCommon.rsh"
#include "/Engine/Private/Radia/RadiaLightingPriority.rsh"
#include "/Engine/Private/Radia/RadiaSurfaceCommon.rsh"

struct RadiaLitTile {
    // 고른 타일 번호가 타일 수 이상이면 거짓이다. 그때 나머지는 뜻이 없다.
    bool valid;
    RadiaCardData card;
    RadiaCardPageData page;
    // 페이지 번호, 타일의 왼쪽 위(페이지 안 texel, atlas texel)다.
    uint pageIndex;
    uint2 pageTexel;
    uint2 atlasTexel;
    // 카드 가운데의 위치다.
    float3 cardPosition;
};

RadiaLitTile LoadRadiaLitTile(uint index) {
    const uint tile = radiaTileList.Load(index * 4u);
    RadiaLitTile lit;
    lit.valid = index < radiaLightingState.Load(RadiaLightingStateTiles * 4u);
    lit.pageIndex = RadiaTilePage(tile);
    lit.page = LoadRadiaCardPage(lit.pageIndex);
    lit.card = LoadRadiaCard(lit.page.card);
    lit.pageTexel = RadiaTileCoordinate(tile) * RadiaLightingTileSize;
    lit.atlasTexel = RadiaCardPageCorner(lit.page, RadiaLightingRoot.lightingScale.w) + lit.pageTexel;
    lit.cardPosition = RadiaCardFromView(lit.card, 0u);
    return lit;
}

// 타일의 texel에 있는 표면의 카드 평면 공간 위치다. depth는 surface cache 깊이다.
float3 RadiaTileCardPosition(RadiaLitTile lit, uint2 texel, float depth) {
    const float2 uv = RadiaCardPageUv(lit.page, lit.pageTexel + texel);
    return lit.card.halfExtent * float3(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 1.0 - 2.0 * depth);
}

struct RadiaLitSurface {
    // 표면이 있는가다.
    bool valid;
    float3 position;
    float3 normal;
};

RadiaLitSurface LoadRadiaLitSurface(RadiaLitTile lit, uint2 texel) {
    const int3 source = int3(int2(lit.atlasTexel + texel), 0);
    const float depth = radiaSurfaceDepth.Load(source).x;
    const float3 normal = DecodeRadiaSurfaceNormal(radiaSurfaceNormal.Load(source).xy);
    RadiaLitSurface surface;
    surface.valid = RadiaSurfaceValid(depth);
    surface.position = lit.cardPosition + RadiaCardToWorld(lit.card, RadiaTileCardPosition(lit, texel, depth));
    surface.normal = normalize(RadiaCardToWorld(lit.card, normal));
    return surface;
}

// 거리·원뿔·사각형 앞면의 감쇠다(directional은 1). toLight는 정규화하지 않은 광원 쪽 벡터다.
float RadiaLightMask(ForwardLight light, float3 toLight) {
    float mask = 1.0;
    if (light.kind != ForwardLightKindDirectional) {
        const float distSqr = dot(toLight, toLight);
        const float3 L = toLight * rsqrt(max(distSqr, 1.0e-8));
        mask = light.falloffExponent == 0.0 ? Pow2(saturate(1.0 - Pow2(distSqr * Pow2(light.invRadius))))
                                            : pow(1.0 - saturate(distSqr * Pow2(light.invRadius)),
                                                  light.falloffExponent);
        if (light.kind == ForwardLightKindSpot) {
            mask *= Pow2(saturate((dot(L, light.direction) - light.cosOuterCone) * light.invCosConeDifference));
        }

        if (light.kind == ForwardLightKindRect && dot(light.direction, L) < 0.0) {
            mask = 0.0;
        }
    }

    return mask;
}

float3 RadiaToLight(ForwardLight light, float3 position) {
    return light.kind == ForwardLightKindDirectional ? light.direction : light.position - position;
}

// 광원 하나가 표면에 주는 조도다(가려짐 앞, 노출 배율 없음 — UE GetIrradianceForLight). 광원 함수와 구름은 가려짐
// 쪽에서 곱한다.
float3 RadiaIrradiance(uint lightIndex, ForwardLight light, RadiaLitSurface surface) {
    const float3 toLight = RadiaToLight(light, surface.position);
    float mask = RadiaLightMask(light, toLight);
    float3 irradiance = float3(0.0, 0.0, 0.0);
    if (mask > 0.0) {
        float3 color = light.color;
        if (light.kind == ForwardLightKindDirectional) {
            color = AtmosphereTransmittanceLightColor(lightIndex * ForwardLightFloat4Count, color, surface.position,
                                                      light.direction);
        } else {
            mask *= ComputeLightProfileMultiplier(surface.position, light.position, -light.direction, light.tangent,
                                                  light.iesSlice);
        }

        ForwardAreaLight area;
        if (light.kind == ForwardLightKindRect) {
            area = MakeForwardRectAreaLight(toLight, light, surface.normal);
        } else {
            const bool inverseSquared =
                light.kind != ForwardLightKindDirectional && light.falloffExponent == 0.0;
            // 확산 몫만 쓰므로 보는 방향과 거칠기는 결과에 들지 않는다.
            area = MakeForwardAreaLight(toLight, light, surface.normal, surface.normal, 1.0, inverseSquared);
        }

        irradiance = color * area.falloffColor * (area.falloff * area.NoL * mask * light.diffuseScale);
    }

    return irradiance;
}
