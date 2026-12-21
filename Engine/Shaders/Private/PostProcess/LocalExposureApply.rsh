// 지역 노출 적용 식이다(Docs/Design/Renderer 51.4.3절 PP1c2, UE PostProcessHistogramCommon.ush
// CalculateBaseLogLuminance UV판·PostProcessTonemap.usf LOCAL_EXPOSURE_MODE_BILATERAL·PostProcessBloom.usf
// BloomSetupCommon). tone map PS와 bloom setup(축소 CS 갈래 2)이 bilateral grid(LumBilateralGrid — RGBA32Float 3D, 타일
// x × 타일 y × 32, xy = (Σ log 휘도, Σ 가중))와 blurred log 휘도(BlurredLogLum — x)를 Load로 표본한다(엔진 pass에는
// 샘플러를 묶지 않는다 — UE bilinear·clamp 표본과 같은 식). 상수 블록 LocalExposure의 localExposureHistogram은
// (histogram scale, bias, LuminanceMin, 노출 휘도 가중)이다. CPU 참조는 Renderer/PostLocalExposure.h
// SampleBaseLogLuminance·LocalExposureAt이다.
//
// 사용 예(tone map — color는 장면 색 ÷ preExposure, uv는 view UV):
//   if (LocalExposureEnabled()) {
//       localExposure = LocalExposureAt(color, exposure.x, exposure.w, uv, LumBilateralGrid, BlurredLogLum);
//   }
#pragma once

#include "/Engine/Private/PostProcess/LocalExposureCommon.rsh"
#include "/Engine/Private/PostProcess/PostCommon.rsh"

// grid 깊이(UE BILATERAL_GRID_DEPTH)와 blurred로 대신하는 가중 하한(UE CalculateBaseLogLuminance 0.001)이다.
static const float LocalExposureGridDepthValue = 32.0;
static const float LocalExposureGridMinWeight = 0.001;

// 3D trilinear 표본이다(Load 여덟 — 가장자리 clamp, UE bilinear·clamp 표본기).
float4 LocalExposureLoadTrilinear(Texture3D<float4> source, int3 size, float3 uvw) {
    const float3 position = uvw * float3(size) - 0.5;
    const float3 base = floor(position);
    const float3 fraction = position - base;
    const int3 maximum = size - 1;
    const int3 p0 = clamp(int3(base), int3(0, 0, 0), maximum);
    const int3 p1 = clamp(int3(base) + 1, int3(0, 0, 0), maximum);
    const float4 front = lerp(lerp(source.Load(int4(p0.x, p0.y, p0.z, 0)), source.Load(int4(p1.x, p0.y, p0.z, 0)),
                                   fraction.x),
                              lerp(source.Load(int4(p0.x, p1.y, p0.z, 0)), source.Load(int4(p1.x, p1.y, p0.z, 0)),
                                   fraction.x),
                              fraction.y);
    const float4 back = lerp(lerp(source.Load(int4(p0.x, p0.y, p1.z, 0)), source.Load(int4(p1.x, p0.y, p1.z, 0)),
                                  fraction.x),
                             lerp(source.Load(int4(p0.x, p1.y, p1.z, 0)), source.Load(int4(p1.x, p1.y, p1.z, 0)),
                                  fraction.x),
                             fraction.y);
    return lerp(front, back, fraction.z);
}

// 밑 log 휘도다(UE CalculateBaseLogLuminance UV판): grid는 UVW = (uv × grid UV scale, (p × 31 + 0.5) ÷ 32), p = log
// 휘도 × scale + bias. Σ 가중 < 0.001이면 blurred로 대신하고, blurred 크기가 0이면 blurred는 0이다(UE BlackDummy).
float LocalExposureBaseLogLuminance(float logLuminance, float exposureScale, float2 uv, Texture3D<float4> grid,
                                    Texture2D<float4> blurredLog) {
    const float position = logLuminance * localExposureHistogram.x + localExposureHistogram.y;
    const float3 uvw = float3(uv * localExposureMiddle.yz,
                              (position * (LocalExposureGridDepthValue - 1.0) + 0.5) / LocalExposureGridDepthValue);
    const int3 gridSize = int3(int(localExposureGrid.x), int(localExposureGrid.y), int(LocalExposureGridDepthValue));
    const float2 gridValue = LocalExposureLoadTrilinear(grid, gridSize, uvw).xy;
    float blurred = 0.0;
    if (localExposureGrid.z > 0u) {
        blurred = PostLoadBilinear(blurredLog, float2(localExposureGrid.zw), uv).x;
    }

    float bilateral = gridValue.x / max(gridValue.y, LocalExposureGridMinWeight);
    if (gridValue.y < LocalExposureGridMinWeight) {
        bilateral = blurred;
    }

    return lerp(bilateral, blurred, localExposureContrast.w) + log2(exposureScale);
}

// 지역 노출 배율이다(UE tone map·bloom setup): 휘도 = max(dot(color, 가중), LuminanceMin), exp2(CalculateLogLocalExposure(
// log2 휘도 + log2 노출, 밑, log2(0.18 × 보정 × middle grey 보정), 대비 둘, detail)). color는 장면 색 ÷ preExposure다.
float LocalExposureAt(float3 color, float exposureScale, float compensation, float2 uv, Texture3D<float4> grid,
                      Texture2D<float4> blurredLog) {
    const float luminance = max(dot(color, localExposureHistogram.www), localExposureHistogram.z);
    const float logLuminance = log2(luminance);
    const float base = LocalExposureBaseLogLuminance(logLuminance, exposureScale, uv, grid, blurredLog);
    return exp2(CalculateLogLocalExposure(logLuminance + log2(exposureScale), base,
                                          LocalExposureLogMiddleGrey(compensation), localExposureContrast.x,
                                          localExposureContrast.y, localExposureContrast.z));
}
