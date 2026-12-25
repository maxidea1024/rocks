// Toon profile atlas를 읽는 셰이딩 식이다(Docs/Design/ToonShading 6절 — UE 5.8 ToonProfileCommon.ush,
// SubstrateToonBSDF.ush). atlas 배치는 Shared/ToonProfileLayout.h다.
//
// atlas는 정수 Load로만 읽고 선형 보간을 직접 한다. GLES는 한 texture에 Load·크기 조회와 샘플러 표본을 함께 쓰지
// 못하고, atlas 크기를 담을 상수 칸이 따로 없다. 가중치가 하드웨어 필터(소수 8 bit)보다 정밀하다.
//
// include하기 전에 atlas(Texture2DArray float4) 이름을 정의한다:
//   #define TOON_PROFILE_ATLAS forwardLight_toonProfileAtlas
//   #include "/Engine/Private/Shading/ToonShading.rsh"
//
// 사용 예:
//   ShadingParameters shading = MakeShadingParameters(surface);
//   ApplyToonSurface(shading, surface);
//   const float3 ramp = ToonDiffuseRamp(shading.toon, dot(N, L) * 0.5 + 0.5);
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Shading/SurfaceShading.rsh"
#include "/Engine/Private/Shading/ToonSurface.rsh"
#include "/Engine/Shared/ToonProfileLayout.h"

#if !defined(TOON_PROFILE_ATLAS)
#error "TOON_PROFILE_ATLAS must name the toon profile atlas texture"
#endif

// 이방 GGX 거칠기의 하한이다(UE GetAnisotropicRoughness).
static const float ToonMinAnisotropicAlpha = 0.001;
// 빗금 단계 수다(A → B → G → R → 1).
static const float ToonHatchingSteps = 4.0;
// 광원 무게 합의 하한이다(UE DeferredLightApplyToonDiffusePS).
static const float ToonMinRampWeight = 0.0001;
// 반사 계단이 log를 취하기 전의 밝기 하한이다(UE SubstrateToonQuantize).
static const float ToonMinQuantizedReflection = 0.001;

float4 ToonAtlasTexel(uint slice, int column, int row) {
    return TOON_PROFILE_ATLAS.Load(int4(column, row, int(slice), 0));
}

// ramp 행의 값이다(position은 [0, 1]로 자른다).
float4 ToonRamp(ToonSurface toon, uint row, float position) {
    const float x = clamp(saturate(position) * toon.resolution - 0.5, 0.0, toon.resolution - 1.0);
    const float left = min(floor(x), toon.resolution - 2.0);
    return lerp(ToonAtlasTexel(toon.slice, int(left), int(row)), ToonAtlasTexel(toon.slice, int(left) + 1, int(row)),
                x - left);
}

float3 ToonDiffuseRamp(ToonSurface toon, float position) {
    return ToonRamp(toon, ToonAtlasDiffuseRampRow, position + toon.diffuseOffset).rgb;
}

float3 ToonSpecularRamp(ToonSurface toon, float position) {
    return ToonRamp(toon, ToonAtlasSpecularRampRow, position + toon.specularOffset).rgb;
}

// 간접 반사를 계단으로 나눈다(6.3절 — UE SubstrateToonQuantize). 색의 log에서 HSV의 V를 반복 횟수만큼 접어 소수 부분을
// ramp로 바꾼다. 반복이 0이면 그대로다.
float3 ToonQuantizeReflection(ToonSurface toon, float3 color) {
    float3 result = color;
    if (toon.reflectionRepetition > 0.0) {
        float3 hsv = RgbToHsvBranchless(log(max(color, ToonMinQuantizedReflection)));
        const float level = hsv.z * toon.reflectionRepetition;
        const float fraction = frac(level);
        const float ramped = ToonRamp(toon, ToonAtlasSpecularIndirectRampRow, fraction).r;
        hsv.z = (level - fraction + ramped) / toon.reflectionRepetition;
        result = exp(HsvToRgb(hsv));
    }

    return result;
}

// 패턴 타일(0 = ramp offset, 1 = 빗금)의 값이다. 바깥 texel이 반대쪽을 복사한 테두리라 소수 부분만으로 이어진다.
float4 ToonPattern(ToonSurface toon, uint tile, float2 patternUv, float size) {
    const float border = float(ToonPatternBorder);
    const float2 position = border + frac(patternUv * size) * (toon.resolution - 2.0 * border) - 0.5;
    const float2 corner = floor(position);
    const float2 weight = position - corner;
    const int column = int(corner.x);
    const int row = int(corner.y) + int(ToonAtlasPatternRow) + int(tile) * int(toon.resolution);
    const float4 top =
        lerp(ToonAtlasTexel(toon.slice, column, row), ToonAtlasTexel(toon.slice, column + 1, row), weight.x);
    const float4 bottom =
        lerp(ToonAtlasTexel(toon.slice, column, row + 1), ToonAtlasTexel(toon.slice, column + 1, row + 1), weight.x);
    return lerp(top, bottom, weight.y);
}

// profile 값(번호 / 255)과 패턴 UV의 표면 값이다. 번호가 atlas 밖이면 slice 0이다(범위 밖 Load를 막는다).
ToonSurface LoadToonSurface(float profile, float2 patternUv) {
    uint width = 0u;
    uint height = 0u;
    uint slices = 0u;
    TOON_PROFILE_ATLAS.GetDimensions(width, height, slices);
    const uint requested = uint(saturate(profile) * 255.0 + 0.5);
    ToonSurface toon = DefaultToonSurface();
    toon.slice = requested < slices ? requested : 0u;
    toon.resolution = float(width);
    const int row = int(ToonAtlasParameterRow);
    const float4 offsets = ToonAtlasTexel(toon.slice, int(ToonParameterOffsetColumn), row);
    const float4 shadow = ToonAtlasTexel(toon.slice, int(ToonParameterShadowColumn), row);
    const float4 hatching = ToonAtlasTexel(toon.slice, int(ToonParameterHatchingColumn), row);
    const float4 indirect = ToonAtlasTexel(toon.slice, int(ToonParameterIndirectColumn), row);
    toon.includeShadow = shadow.x > 0.5;
    toon.shadowExtinction = hatching.x;
    toon.hatchingStrength = hatching.z;
    toon.diffuseIndirectScale = indirect.x;
    toon.specularIndirectScale = indirect.y;
    toon.reflectionRepetition = indirect.z;
    [branch] if (offsets.x > 0.0) {
        toon.diffuseOffset = offsets.x * (ToonPattern(toon, 0u, patternUv, offsets.y).r * 2.0 - 1.0);
    }

    [branch] if (offsets.z > 0.0) {
        toon.specularOffset = offsets.z * (ToonPattern(toon, 0u, patternUv, offsets.w).g * 2.0 - 1.0);
    }

    [branch] if (hatching.z > 0.0) {
        toon.hatching = ToonPattern(toon, 1u, patternUv, hatching.y);
    }

    return toon;
}

// Toon 픽셀이면 표면 값을 채운다. 칸의 뜻은 ToonShading 4.2절이다.
void ApplyToonSurface(inout ShadingParameters shading, SurfaceAttributes surface) {
#if TOON_SHADING
    if (shading.shadingModel == ShadingModelToon) {
        shading.toon = LoadToonSurface(surface.subsurfaceProfile, float2(surface.customData0, surface.customData1));
        shading.toon.anisotropy = clamp(surface.anisotropy, -1.0, 1.0);
        shading.toon.tangent = surface.tangent;
    }
#endif
}

// 그림자 투과율을 빗금으로 바꾼다. 분포 ramp가 고른 자리에서 A → B → G → R → 1 순서로 섞는다. 빗금이 없으면 그대로다.
float ToonShadowTransmittance(ToonSurface toon, float transmittance) {
    float result = transmittance;
    [branch] if (toon.hatchingStrength > 0.0) {
        const float level = saturate(ToonRamp(toon, ToonAtlasHatchingRampRow, transmittance).r) * ToonHatchingSteps;
        float shade = lerp(toon.hatching.a, toon.hatching.b, saturate(level));
        shade = lerp(shade, toon.hatching.g, saturate(level - 1.0));
        shade = lerp(shade, toon.hatching.r, saturate(level - 2.0));
        shade = lerp(shade, 1.0, saturate(level - 3.0));
        result = lerp(1.0, shade, toon.hatchingStrength);
    }

    return result;
}

// GGX 분포를 가장 큰 값(H = N)으로 나눈 0–1 값이다(결정 TOD1). a2는 α²이다.
float ToonHighlight(float a2, float NoH) {
    const float ratio = a2 / ((NoH * a2 - NoH) * NoH + 1.0);
    return ratio * ratio;
}

// 이방 GGX의 같은 값이다(UE D_GGXaniso, GetAnisotropicRoughness). X·Y는 접선·종법선이다.
float ToonAnisotropicHighlight(float alpha, float anisotropy, float NoH, float XoH, float YoH) {
    const float ax = max(alpha * (1.0 + anisotropy), ToonMinAnisotropicAlpha);
    const float ay = max(alpha * (1.0 - anisotropy), ToonMinAnisotropicAlpha);
    const float a2 = ax * ay;
    const float3 v = float3(ay * XoH, ax * YoH, a2 * NoH);
    const float ratio = a2 * a2 / dot(v, v);
    return ratio * ratio;
}
