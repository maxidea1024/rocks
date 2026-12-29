// 구운 하늘 가림을 곱한 Stationary sky light의 확산이다(Docs/Design/Renderer 30.6.9절 RS7e2d, UE BasePassPixelShader.usf
// GetSkyLighting). 라이트맵과 볼륨 라이트맵이 같이 쓴다. include하는 쪽이 SKY_LIGHTING_IRRADIANCE
// (Lighting/SkyLightingSh.rsh)를 먼저 정의한다.
#pragma once

#include "/Engine/Private/Lighting/SkyLightingCube.rsh"
#include "/Engine/Private/Lighting/SkyLightingSh.rsh"
#include "/Engine/Private/StaticLighting/LightmapDecode.rsh"

// 1이면 표면 법선 대신 bent normal로만 조회한다(UE — Volumetric NonDirectional 두 방식의 Translucent와 Additive,
// Renderer 30.7.4절). 가림이 없을 때 부르는 쪽이 bentNormal에 표면 법선을 넘기므로 그때는 표면 법선이다.
#ifndef OCCLUDED_SKY_LIGHT_IGNORES_NORMAL
#define OCCLUDED_SKY_LIGHT_IGNORES_NORMAL 0
#endif

// 앞뒤 면이 받는 조도 ÷ π다. 가림이 적으면 표면 법선으로, 많으면 bent normal로 조회하고 그만큼 lambert 항을 곱한다.
// 뒷면은 가림만 곱한다. bentNormal의 길이는 쓰지 않는다. 가림이 없으면 visibility에 1을 넘긴다.
LightmapLighting OccludedSkyLight(float3 worldNormal, float3 bentNormal, float visibility) {
    // 양자화와 거르기로 길이가 1이 아니다. 길이 0은 표면 법선 쪽 값이 되도록 나눗셈만 막는다.
    const float3 direction = bentNormal / max(length(bentNormal), 0.0001);
#if OCCLUDED_SKY_LIGHT_IGNORES_NORMAL
    const float3 lookup = direction;
    const float geometryTerm = 1.0;
#else
    const float normalWeight = 1.0 - (1.0 - visibility) * (1.0 - visibility);
    const float3 lookup = lerp(direction, worldNormal, normalWeight);
    const float geometryTerm = lerp(saturate(dot(direction, worldNormal)), 1.0, normalWeight);
#endif
    LightmapLighting lighting;
    lighting.diffuse = SkyLightingShDiffuse(lookup) * skyLightColor.rgb * (visibility * geometryTerm);
    lighting.subsurface = SkyLightingShDiffuse(-worldNormal) * skyLightColor.rgb * visibility;
    return lighting;
}
