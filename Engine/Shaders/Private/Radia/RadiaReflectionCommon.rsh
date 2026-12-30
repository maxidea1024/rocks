// Radia 반사의 CS들이 함께 쓰는 함수다(Docs/Design/Renderer 37.5o절 5·6, UE LumenReflectionCommon.ush). 파라미터 묶음과 root
// 상수는 화면 probe의 것을 함께 쓴다.
//
// "픽셀"은 view 사각형 안의 좌표, "texel"은 추적하는 해상도(픽셀 ÷ 배수)의 좌표다. 타일은 8 × 8픽셀이다.
//
// root 상수 RadiaProbeRoot: probeGrid = (추적하는 해상도의 폭, 높이, 배수(1이나 2), 0), probeTrace = (0, 먼 화면 추적의
// 거리(cm), 0, 프레임 번호 % 1024)이다.
// - 추적하는 CS(RadiaReflectionScreenTrace·RadiaReflectionFieldTrace)의 나머지는 화면 probe와 같다. probeField.w는 광선
//   하나의 밝기의 상한이다.
// - 나머지 CS의 probeScale은 (추적하는 거칠기의 상한, 잎의 상한, 1 ÷ 옅어지는 폭, 표본의 꼬리를 자르는 비율),
//   probePreviousColor는 (이웃 모으기의 반지름(픽셀, 0은 끔)과 표본 수, 공간 필터의 반지름(픽셀, 0은 끔)과 표본 수),
//   probeScreen은 (센 프레임의 상한, 이력을 자르는 폭의 배율, 깊이의 허용 오차, 지난 빛을 이번 노출로 바꾸는 배율)이다.
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Math/ScalarMath.rsh"
#include "/Engine/Private/Radia/RadiaProbeSurface.rsh"
#include "/Engine/Private/Radia/RadiaReflectionMath.rsh"
#include "/Engine/Private/Radia/RadiaReflectionSurface.rsh"

#define RADIA_REFLECTION_TILE 8u

// 목록의 number번째 타일의 첫 픽셀이다. 없으면 화면 밖이다.
uint2 RadiaReflectionTilePixel(uint3 groupId) {
    const uint number = UnwrapLinearGroupId(groupId);
    uint2 pixel = uint2(0xFFFFu, 0xFFFFu);
    if (number < radiaReflectionTileCounts.Load(0u)) {
        pixel = UnpackRadiaProbePair(radiaReflectionTiles.Load(number * 4u)) * RADIA_REFLECTION_TILE;
    }

    return pixel;
}

bool RadiaReflectionInside(uint2 pixel) {
    return all(pixel < uint2(renderSize));
}

// 광선 하나가 픽셀 하나씩인가다. 아니면 2 × 2픽셀에 하나다.
bool RadiaReflectionIsFull() {
    return RadiaProbeRoot.probeGrid.z <= 1u;
}

// 이 타일에서 thread가 맡는 texel이다. 맡지 않으면 추적하는 해상도의 밖이다.
uint2 RadiaReflectionTexelOf(uint2 tilePixel, uint2 thread) {
    const uint2 side = uint2(RADIA_REFLECTION_TILE, RADIA_REFLECTION_TILE) / max(RadiaProbeRoot.probeGrid.z, 1u);
    uint2 texel = uint2(0xFFFFu, 0xFFFFu);
    if (all(thread < side) && RadiaReflectionInside(tilePixel)) {
        texel = tilePixel / max(RadiaProbeRoot.probeGrid.z, 1u) + thread;
    }

    return texel;
}

bool RadiaReflectionTraces(uint2 texel) {
    return all(texel < RadiaProbeRoot.probeGrid.xy);
}

// texel이 이번에 쏘는 픽셀이다. 네 프레임에 2 × 2픽셀을 모두 지난다.
uint2 RadiaReflectionPixelOf(uint2 texel) {
    uint2 pixel = texel;
    if (!RadiaReflectionIsFull()) {
        pixel = min(texel * 2u + RadiaReflectionJitter(texel, RadiaProbeRoot.probeTrace.w), uint2(renderSize) - 1u);
    }

    return pixel;
}

// 추적한 반사를 쓰는 비율이다. 0이면 추적하지 않는다. 추적하지 않는 CS에서만 부른다(probeScale).
float RadiaReflectionFade(RadiaReflectionSurface surface) {
    float fade = 0.0;
    if (surface.shadingModel == ShadingModelClearCoat) {
        fade = 1.0;
    } else if (surface.shadingModel != ShadingModelUnlit && surface.shadingModel != ShadingModelHair) {
        const float4 limits = RadiaProbeRoot.probeScale;
        const bool foliage =
            surface.shadingModel == ShadingModelTwoSidedFoliage || surface.shadingModel == ShadingModelSubsurface;
        fade = saturate(((foliage ? min(limits.x, limits.y) : limits.x) - surface.topRoughness) * limits.z);
    }

    return fade;
}

// 거칠기에 맞춘 커널의 반지름(픽셀)이다. 매끈할수록 좁다.
float RadiaReflectionKernel(float radius, float roughness) {
    return radius * saturate(roughness * 8.0);
}

// 이웃 광선까지 모으는 픽셀인가다. 거울에 가까운 면은 자기 광선만 쓴다.
bool RadiaReflectionGathers(float roughness) {
    return roughness > 0.05 && RadiaReflectionKernel(RadiaProbeRoot.probePreviousColor.x, roughness) > 1.0;
}

// 픽셀의 표면에서 이 비율을 구한다. 하늘은 0이다.
float LoadRadiaReflectionFade(uint2 pixel) {
    const RadiaProbeSurface surface = LoadRadiaProbeSurface(pixel);
    float fade = 0.0;
    if (surface.valid) {
        fade = RadiaReflectionFade(LoadRadiaReflectionSurface(pixel, surface.normal));
    }

    return fade;
}
