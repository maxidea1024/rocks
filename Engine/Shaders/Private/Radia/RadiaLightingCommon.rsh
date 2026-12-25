// Radia surface cache 조명의 자원 없는 함수다(Docs/Design/Renderer 37.5h절 — UE LumenSceneLighting.ush·
// LumenSurfaceCache.ush CombineFinalLighting).
//
// 조명 atlas는 RG11B10Ufloat이고 값은 밝기(조도) × 고정 노출 배율이다.
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Math/IntegerHash.rsh"
#include "/Engine/Shared/RadiaLightingLayout.h"

static const float RadiaInversePi = 0.31830988618379067;
// RG11B10Ufloat 세 채널이 모두 담는 가장 큰 값이다.
static const float RadiaMaxLighting = 64512.0;

uint PackRadiaTile(uint page, uint2 tile) {
    return (page << RadiaTilePageShift) | (tile.y << RadiaTileYShift) | tile.x;
}

uint RadiaTilePage(uint packed) {
    return packed >> RadiaTilePageShift;
}

uint2 RadiaTileCoordinate(uint packed) {
    return uint2(packed & RadiaTileMask, (packed >> RadiaTileYShift) & RadiaTileMask);
}

// 이번에 비추는 타일만 담는 임시 텍스처에서, 목록의 index번째 타일이 있는 칸이다. tilesPerRow는 한 줄의 타일 수다.
uint2 RadiaTileSlot(uint index, uint tilesPerRow) {
    return uint2(index % tilesPerRow, index / tilesPerRow);
}

uint2 UnpackRadiaCoordinates(uint packed) {
    return uint2(packed & 65535u, packed >> 16u);
}

// 값의 최하위 bit 하나까지 잡음을 더해, 버림으로 저장해도 여러 번의 평균이 밀리지 않게 한다(UE QuantizeFloatColor).
// texel은 atlas 자리, count는 그 페이지를 비춘 횟수다. 유한하지 않은 값과 음수는 0이다.
float3 QuantizeRadiaLighting(float3 lighting, uint2 texel, uint count) {
    const float3 value = min(max(lighting, 0.0), RadiaMaxLighting);
    // 가수가 6, 6, 5 bit다. 지수만 남기면 최하위 bit의 크기다.
    const float3 lowestBit = asfloat(asuint(value * float3(1.0 / 64.0, 1.0 / 64.0, 1.0 / 32.0)) & 0x7F800000u);
    const float noise = float(HashPcg3D16(int3(int2(texel), int(count))).x) / 65536.0;
    return min(value + lowestBit * noise, RadiaMaxLighting);
}

// 확산색의 휘도 L을 L^exponent로 올린다(UE ApplyDiffuseColorBoost). exponent = 1 ÷ PostRadiaSettings::diffuseColorBoost이고
// 1이면 그대로다. 여러 번 튕긴 빛이 커지지 않게 1보다 작게 자른다.
float3 BoostRadiaAlbedo(float3 albedo, float exponent) {
    float3 boosted = albedo;
    if (exponent < 1.0) {
        const float luminance = Luminance(albedo);
        const float scale = pow(max(luminance, 0.00001), exponent) / max(luminance, 0.00001);
        boosted = min(saturate(albedo * scale), 0.99);
    }

    return boosted;
}

// 최종 조명 = (직접 + 간접) × 색 ÷ π + 자체 발광이다. 앞의 둘과 자체 발광은 같은 노출 배율을 곱한 값이다.
float3 CombineRadiaLighting(float3 direct, float3 indirect, float3 albedo, float3 emissive) {
    return min(max((direct + indirect) * albedo * RadiaInversePi + emissive, 0.0), RadiaMaxLighting);
}
