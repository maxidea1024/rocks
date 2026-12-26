// 라이트맵·정적 그림자·하늘 가림의 디코딩 식이다(Docs/Design/Renderer 30.6.5절 RS7e1, UE
// LightmapCommon.ush:78–291). CPU 디코딩(StaticLighting/Lightmap/LightmapDecode.h)과 같은 식이고
// 상수도 같다(LightmapConstants.h). 한쪽을 바꾸면 다른 쪽도 바꾼다. 자원을 읽지 않는 순수
// 함수뿐이라 시험 셰이더가 그대로 쓴다. 결과는 조도 ÷ π다(확산 반사율을 곱하면 휘도다).
//
// 사용 예(PS):
//   LightmapCoefficients coefficients;
//   coefficients.color = colorTexel;           // atlas 위 절반
//   coefficients.direction = directionTexel;   // 같은 자리의 아래 절반
//   coefficients.scale[0] = lightmap.scale[0]; // 양자화 되돌리기(나머지도 같다)
//   const LightmapLighting lighting = DecodeLightmapHighQuality(coefficients, worldNormal);
#pragma once

static const float LightmapUnormMaximum = 255.0;
static const float LightmapHqLogBlackPoint = 0.01858136;
static const float LightmapLqLogScale = 16.0;
static const float LightmapLqLogBlackPoint = 0.00390625;
static const float LightmapLqMinimumLogL = 0.00001;
// 굽기 인코딩이 쓰는 휘도 계수다(결정 IGD26 — 작업 색공간의 휘도 계수가 아니다).
static const float3 LightmapLuminanceFactors = float3(0.3, 0.59, 0.11);

struct LightmapCoefficients {
    float4 color;
    float4 direction;
    // 양자화 되돌리기다(0 = 색, 1 = 방향).
    float4 scale[2];
    float4 add[2];
};

struct LightmapLighting {
    float3 diffuse;
    // −법선 쪽 조도다(뒷면 조명이 있는 shading model이 쓴다).
    float3 subsurface;
};

// max(0, dot(SH, (N.yzx, 1)))이다(UE Directionality).
float LightmapDirectionality(LightmapCoefficients coefficients, float3 worldNormal) {
    const float4 sh = coefficients.direction * coefficients.scale[1] + coefficients.add[1];
    return max(0.0, dot(sh, float4(worldNormal.yzx, 1.0)));
}

// UE GetLightMapColorHQ다. 아래 절반의 w에 든 LogL 잔차(8 bit)를 먼저 더한다.
LightmapLighting DecodeLightmapHighQuality(LightmapCoefficients coefficients, float3 worldNormal) {
    float logL = coefficients.color.w;
    logL += coefficients.direction.w * (1.0 / LightmapUnormMaximum) - (0.5 / LightmapUnormMaximum);
    logL = logL * coefficients.scale[0].w + coefficients.add[0].w;
    const float3 uvw = coefficients.color.rgb * coefficients.color.rgb * coefficients.scale[0].rgb +
                       coefficients.add[0].rgb;
    const float luminance = exp2(logL) - LightmapHqLogBlackPoint;
    LightmapLighting lighting;
    lighting.diffuse = uvw * (luminance * LightmapDirectionality(coefficients, worldNormal));
    lighting.subsurface = uvw * (luminance * LightmapDirectionality(coefficients, -worldNormal));
    return lighting;
}

// UE GetLightMapColorLQ다. 뒷면 쪽만 LogL 하한 없이 나누는 것도 UE와 같다(:110·120).
LightmapLighting DecodeLightmapLowQuality(LightmapCoefficients coefficients, float3 worldNormal) {
    const float3 logRgb =
        coefficients.color.rgb * coefficients.scale[0].rgb + coefficients.add[0].rgb;
    const float logL = dot(logRgb, LightmapLuminanceFactors);
    const float luminance =
        exp2(logL * LightmapLqLogScale - LightmapLqLogScale * 0.5) - LightmapLqLogBlackPoint;
    LightmapLighting lighting;
    lighting.diffuse = logRgb * (luminance * LightmapDirectionality(coefficients, worldNormal) /
                                 max(LightmapLqMinimumLogL, logL));
    lighting.subsurface =
        logRgb * (luminance * LightmapDirectionality(coefficients, -worldNormal) / logL);
    return lighting;
}

// 정적 그림자 채널 넷의 값이다(1 = 빛, 0 = 그림자, UE GetPrecomputedShadowMasks). channelBits의 bit
// 0–3이 유효한 채널이고, 유효하지 않은 채널은 0이다(굽기가 그 광원에 가려졌다고 본 표면).
float4 DecodeStaticShadowChannels(float4 sampledDistance, float4 invUniformPenumbraSize,
                                  uint channelBits) {
    const float4 bias = -0.5 * invUniformPenumbraSize + 0.5;
    const float4 factor = saturate(sampledDistance * invUniformPenumbraSize + bias);
    const float4 valid =
        float4((channelBits & 1u) != 0u ? 1.0 : 0.0, (channelBits & 2u) != 0u ? 1.0 : 0.0,
               (channelBits & 4u) != 0u ? 1.0 : 0.0, (channelBits & 8u) != 0u ? 1.0 : 0.0);
    return valid * factor * factor;
}

// 하늘 가림이다(xyz = bent normal, w = 가림, UE GetSkyBentNormalAndOcclusion).
float4 DecodeSkyOcclusionTexel(float4 texel) {
    return float4(texel.xyz * 2.0 - 1.0, texel.w * texel.w);
}
