// 시간 필터(TAA) CS가 같이 쓰는 상수와 순수 함수다(Docs/Design/Renderer 29.9절 RS6d, 51.5.6절 PP2a2 — UE 5.8
// TemporalAA.usf): 섞기 상수, YCoCg, HDR 가중, 표본 커널, Catmull-Rom 이력 표본, 확률 양자화. 쓰는 곳은
// PostProcess/PostTemporalAA.rsf와 DepthOfField/DepthOfFieldTemporal.rsf다. CPU 짝은 Sandbox TemporalAASelfTest와
// DepthOfFieldTemporalSelfTest다 — 식을 바꾸면 모두 바꾼다.
//
// 사용 예:
//   const float4 raw = TemporalSampleHistory(History, size, uv, 0.5 / size, (size - 0.5) / size);
//   const float3 ycocg = TemporalRgbToYCoCg(raw.rgb);
#pragma once

#include "/Engine/Private/PostProcess/PostCommon.rsh"

// UE r.TemporalAACurrentFrameWeight다.
static const float TemporalCurrentFrameWeight = 0.04;
// 속도 blend(UE lerp(·, 0.2, saturate(Velocity ÷ 40)))와 최소 기여(0.01 × LumaHistory ÷ |ΔL|)다.
static const float TemporalVelocityBlend = 0.2;
static const float TemporalVelocityBlendRange = 40.0;
static const float TemporalMinContribution = 0.01;
// 적응 필터의 속도 배율(UE 0.1)이다.
static const float TemporalVelocityFilterScale = 0.1;
// Main + 필터의 Gaussian 계수(UE SetupSampleWeightParameters exp(−2.29 d²) — σ 0.47, r.TemporalAAFilterSize 1)다.
static const float TemporalMainGaussianScale = 2.29;
// HdrWeightY의 더하는 값(UE rcp(Y × 노출 + 4))이다.
static const float TemporalHdrWeightBias = 4.0;
// half 최댓값(UE MaxHalfFloat)과 RGBA16Float 양자화 오차(가수 10 bit — 2⁻¹⁰)다.
static const float TemporalMaxHalf = 65504.0;
static const float TemporalQuantizationError = 1.0 / 1024.0;
// Rand16ToFloat 배율과 float 가수 bit다.
static const float TemporalRand16Scale = 1.0 / 65536.0;
static const uint TemporalMantissaMask = 0x007FFFFFu;

// D3D saturate(NaN → 0)다.
float TemporalSaturate(float value) {
    return value > 0.0 ? min(value, 1.0) : 0.0;
}

// UE AA_NAN의 −min(−x, 0)(NaN·음수 → 0)이다.
float3 TemporalPositive(float3 value) {
    return float3(value.x > 0.0 ? value.x : 0.0, value.y > 0.0 ? value.y : 0.0, value.z > 0.0 ? value.z : 0.0);
}

float3 TemporalRgbToYCoCg(float3 rgb) {
    return float3(dot(rgb, float3(1.0, 2.0, 1.0)), dot(rgb, float3(2.0, 0.0, -2.0)), dot(rgb, float3(-1.0, 2.0, -1.0)));
}

float3 TemporalYCoCgToRgb(float3 ycocg) {
    const float y = ycocg.x * 0.25;
    const float co = ycocg.y * 0.25;
    const float cg = ycocg.z * 0.25;
    return float3(y + co - cg, y + cg, y - co - cg);
}

float TemporalHdrWeight(float luma, float exposure) {
    return 1.0 / (luma * exposure + TemporalHdrWeightBias);
}

// UE ComputeSampleWeigth·ComputePixelWeigth의 1 − 1.9 x² + 0.905 x⁴다.
float TemporalKernel(float u2, float2 delta) {
    const float x2 = TemporalSaturate(u2 * dot(delta, delta));
    return (0.905 * x2 - 1.9) * x2 + 1.0;
}

// UE RandomPCG.ush Rand3DPCG16이다.
uint3 TemporalRand3DPCG16(int3 position) {
    uint3 v = uint3(position);
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    return v >> 16u;
}

// history Catmull-Rom 5표본이다(UE GetBicubic2DCatmullRomSamples + AA_MANUALLY_CLAMP_HISTORY_UV — 가운데는 자르지 않고
// 옆 표본은 자기 축의 바깥 방향만 자른다). 표본은 Load 넷 bilinear다.
float4 TemporalSampleHistory(Texture2D<float4> source, float2 size, float2 uv, float2 uvMin, float2 uvMax) {
    uv = clamp(uv, uvMin, uvMax);
    const float2 rcpSize = 1.0 / size;
    const float2 pixel = uv * size;
    const float2 base = floor(pixel - 0.5) + 1.0;
    const float2 f = pixel - base;
    const float2 f2 = f * f;
    const float2 twoF = f + f;
    const float2 shift = ((1.25 - f2) * f + 0.5) * rcpSize;
    const float2 t0 = (0.25 * f2 - 0.0625) * (1.125 - 0.5 * f2.yx);
    const float2 w0 = t0 - twoF * t0;
    const float2 w3 = t0 + twoF * t0;
    const float2 center = (base - 0.5) * rcpSize;
    float2 left = center + float2(-rcpSize.x, shift.y);
    float2 right = center + float2(2.0 * rcpSize.x, shift.y);
    float2 top = center + float2(shift.x, -rcpSize.y);
    float2 bottom = center + float2(shift.x, 2.0 * rcpSize.y);
    left.x = max(left.x, uvMin.x);
    right.x = min(right.x, uvMax.x);
    top.y = max(top.y, uvMin.y);
    bottom.y = min(bottom.y, uvMax.y);
    float4 history = PostLoadBilinear(source, size, left) * w0.x;
    history += PostLoadBilinear(source, size, right) * w3.x;
    history += PostLoadBilinear(source, size, center + shift) * (1.0 - w0.x - w3.x - w0.y - w3.y);
    history += PostLoadBilinear(source, size, top) * w0.y;
    history += PostLoadBilinear(source, size, bottom) * w3.y;
    return history;
}

// 확률 양자화(UE QuantizeFloatColor Hammersley)다. frame은 프레임 번호 mod 8이다. half 대상에 쓸 rgb를 가수 마지막 bit
// 폭 안에서 흩뜨린다.
float3 TemporalQuantize(float3 color, int2 pixel, int frame) {
    const uint random = TemporalRand3DPCG16(int3(pixel, frame)).x;
    const float grain = float(random) * TemporalRand16Scale;
    float3 error = color * TemporalQuantizationError;
    error = asfloat(asuint(error) & ~TemporalMantissaMask);
    return color + error * grain;
}
