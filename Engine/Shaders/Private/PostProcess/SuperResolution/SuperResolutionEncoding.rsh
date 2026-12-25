// temporal super resolution의 순수 함수다(Docs/Design/Renderer 54.2절 2항 — UE 5.8 TSRColorSpace.ush·
// TSRClosestOccluder.ush): 재투영 벡터·가림 표면·이동량 부호화, 색 공간, HDR 가중, 표본 가중. 상수를 읽지 않아서
// 셰이더 probe가 그대로 쓴다. Sandbox probe(SuperResolutionProbes.rsf)가 CPU 기준과 대조한다.
//
// 사용 예:
//   const uint bits = SuperResolutionEncodeVector(previousUv - uv);
//   const float2 motion = SuperResolutionDecodeVector(bits);
#pragma once

#include "/Engine/Private/PostProcess/TemporalAACommon.rsh"
#include "/Engine/Shared/SuperResolutionLayout.h"

// guide 색 공간의 더하는 값(UE kGCSPreceptionAdd)과 섞기 공간의 더하는 값이다.
static const float SuperResolutionGuideAdd = 0.17;
static const float SuperResolutionBlendAdd = 1.0;
// 출력·이력 색의 최댓값(10 bit float)과 섞는 중간 색의 최댓값(휘도4가 half를 넘지 않게)이다.
static const float SuperResolutionMaxColor = 64512.0;
static const float SuperResolutionMaxInput = 65504.0 * 0.25;
static const float SuperResolutionMinHdrWeight = 0.0001;
// back buffer(10 bit) 한 눈금의 절반이다.
static const float SuperResolutionDisplayError = 0.5 / 1024.0;
// 계단이 보이는 가장 작은 휘도 차다.
static const float SuperResolutionMinEdgeLuma = 0.05;
static const float SuperResolutionPi = 3.14159265358979;

// 재투영 벡터의 축마다 16 bit다(가운데 32768이 0).
static const float SuperResolutionVectorScale = 32767.0;
static const int SuperResolutionVectorBias = 32768;

// 구멍 채움 벡터다: 길이 13 bit(1/32 화소), 각 5 bit.
static const uint SuperResolutionHoleLengthCount = 8192u;
static const uint SuperResolutionHoleAngleCount = 32u;
static const uint SuperResolutionHoleBits = 18u;
static const float SuperResolutionHoleLengthScale = 32.0;
static const float SuperResolutionHoleMaxLength = (8192.0 - 1.5) / 32.0;
// 직교 투영 가림 표면의 깊이 23 bit다.
static const float SuperResolutionOrthoDepthScale = 8388607.0;

float SuperResolutionSafeRcp(float value) {
    return value > 0.0 ? 1.0 / max(value, 1.0e-30) : 0.0;
}

// ---- 재투영 벡터 ----

// view UV 차이(이전 − 현재)를 32 bit로 줄인다. 축마다 ±2까지, 0은 정확하다.
uint SuperResolutionEncodeVector(float2 motion) {
    const float2 magnitude = sqrt(min(abs(motion) * 0.5, 1.0));
    const float2 signs = float2(motion.x < 0.0 ? -1.0 : 1.0, motion.y < 0.0 ? -1.0 : 1.0);
    const int2 packed = int2(round(magnitude * signs * SuperResolutionVectorScale)) + SuperResolutionVectorBias;
    return uint(packed.x) | (uint(packed.y) << 16u);
}

float2 SuperResolutionDecodeVector(uint bits) {
    const int2 packed = int2(int(bits & 0xFFFFu), int(bits >> 16u)) - SuperResolutionVectorBias;
    const float2 root = float2(packed) / SuperResolutionVectorScale;
    return root * abs(root) * 2.0;
}

// ---- 구멍 채움 벡터·가림 표면 ----

// 화소 벡터의 각(라디안, −π–π)이다. 길이 0이면 0이다.
float SuperResolutionAngle(float2 pixels) {
    const bool still = pixels.x == 0.0 && pixels.y == 0.0;
    return atan2(pixels.y, still ? 1.0 : pixels.x);
}

uint SuperResolutionEncodeHole(float2 pixels) {
    const float halfCount = 0.5 * float(SuperResolutionHoleAngleCount);
    const float angle = SuperResolutionAngle(pixels) * (halfCount / SuperResolutionPi) + halfCount;
    const uint angleBits = uint(round(angle)) & (SuperResolutionHoleAngleCount - 1u);
    const float limit = float(SuperResolutionHoleLengthCount - 1u);
    const uint lengthBits = uint(min(ceil(length(pixels) * SuperResolutionHoleLengthScale), limit));
    return angleBits * SuperResolutionHoleLengthCount + lengthBits;
}

// (각, 길이)를 돌려준다.
float2 SuperResolutionDecodeHole(uint bits) {
    const uint lengthBits = bits % SuperResolutionHoleLengthCount;
    const uint angleBits = (bits / SuperResolutionHoleLengthCount) % SuperResolutionHoleAngleCount;
    const float angle =
        float(angleBits) * (2.0 * SuperResolutionPi / float(SuperResolutionHoleAngleCount)) - SuperResolutionPi;
    return float2(angle, float(lengthBits) / SuperResolutionHoleLengthScale);
}

// 원근 투영의 가림 표면이다: 큰 값이 가까운 표면이다. device Z를 1에서 자르므로 half의 위 두 bit는
// 0이다. 이전 프레임에 near plane 앞이던 표면은 1을 넘을 수 있고, 자르지 않으면 가장 먼 값이 된다.
uint SuperResolutionPackOccluder(float deviceZ, uint hole) {
    return (f32tof16(min(deviceZ, 1.0)) << SuperResolutionHoleBits) | hole;
}

float SuperResolutionOccluderDepth(uint packed) {
    return f16tof32(packed >> SuperResolutionHoleBits);
}

// 직교 투영의 두 낱말이다: 깊이 23 bit가 같고 아래 9 bit가 벡터의 위·아래 절반이다.
uint2 SuperResolutionPackOrthoOccluder(float deviceZ, uint hole) {
    const uint depth = uint(round(saturate(deviceZ) * SuperResolutionOrthoDepthScale)) << 9u;
    return uint2(depth | ((hole >> 9u) & 0x1FFu), depth | (hole & 0x1FFu));
}

float SuperResolutionOrthoOccluderDepth(uint high) {
    return float(high >> 9u) / SuperResolutionOrthoDepthScale;
}

uint SuperResolutionOrthoOccluderHole(uint high, uint low) {
    return ((high & 0x1FFu) << 9u) | (low & 0x1FFu);
}

// ---- 공간 AA 이동량 ----

// 화소 이동(축마다 ±0.5)을 unorm 8 bit 두 칸으로 줄인다. 0이 정확하다(128 ÷ 255).
float2 SuperResolutionEncodeOffset(float2 offset) {
    return (round(clamp(offset, -0.5, 0.5) * 254.0) + 128.0) / 255.0;
}

// 빼기를 먼저 한다(precise). 컴파일러가 나누기를 나눠 넣으면 0이 6e-8이 되어 멈춘 화면이 흐른다(FXC).
float2 SuperResolutionDecodeOffset(float2 encoded) {
    precise const float2 steps = round(encoded * 255.0) - 128.0;
    return steps / 254.0;
}

// ---- 색 공간 ----

// 선형 ↔ GCS(guide 저장 공간)다. 알파는 그대로다.
float3 SuperResolutionToGuide(float3 color) {
    return color / (color + SuperResolutionGuideAdd);
}

float3 SuperResolutionFromGuide(float3 guide) {
    return guide * min(SuperResolutionGuideAdd / max(1.0 - guide, 1.0e-6), TemporalMaxHalf);
}

// 선형 → SMCS(음영을 비교하는 공간)다. GCS의 제곱이다.
float3 SuperResolutionToMeasure(float3 color) {
    const float3 guide = SuperResolutionToGuide(color);
    return guide * guide;
}

float4 SuperResolutionToBlend(float4 color) {
    return color / (color + SuperResolutionBlendAdd);
}

float4 SuperResolutionFromBlend(float4 color) {
    return color * min(SuperResolutionBlendAdd / max(1.0 - color, 1.0e-6), TemporalMaxHalf);
}

// guide의 preExposure를 이번 프레임으로 맞춘다. 음수·NaN은 0이다.
float3 SuperResolutionCorrectGuide(float3 guide, float scale) {
    return SuperResolutionToGuide(SuperResolutionFromGuide(TemporalPositive(guide)) * scale);
}

float SuperResolutionLuma4(float3 color) {
    return 2.0 * color.g + (color.r + color.b);
}

float SuperResolutionHdrWeight(float3 color) {
    return max(SuperResolutionMinHdrWeight, 1.0 / (SuperResolutionLuma4(color) + 4.0));
}

// 공간 AA가 보는 LDR 휘도다.
float SuperResolutionEdgeLuma(float3 color) {
    const float luma = dot(color, float3(0.299, 0.587, 0.114));
    return luma / (0.5 + luma);
}

// ---- 표본 가중 ----

// UE ComputeSampleWeigth다: scale은 render 화소 하나가 이력 화소 몇 개인가, minimum은 kernel 밖 표본의 하한이다.
float SuperResolutionSampleWeight(float scale, float2 delta, float minimum) {
    const float x2 = saturate(scale * scale * dot(delta, delta));
    return saturate((0.9 * x2 - 1.9) * x2 + 1.0 + minimum);
}

// 이번 표본의 몫 blend에 맞는 이전 표본의 배율이다.
float SuperResolutionPreviousScale(float blend) {
    const float share = max(blend, 1.0e-4);
    return (1.0 - share) / share;
}

float3 SuperResolutionMiddle(float3 a, float3 b, float3 c) {
    return max(min(a, b), min(max(a, b), c));
}

// Mitchell-Netravali(B = C = 1/3)다.
float SuperResolutionMitchell(float x) {
    const float d = abs(x);
    const float inner = 16.0 / 18.0 + d * d * (-2.0 + d * (7.0 / 6.0));
    const float outer = 32.0 / 18.0 + d * (-10.0 / 3.0 + d * (2.0 - d * (7.0 / 18.0)));
    return d < 1.0 ? inner : (d < 2.0 ? outer : 0.0);
}

// 알파가 거의 0·1이면 붙인다(여러 프레임 섞어도 불투명이 불투명으로 남는다).
float SuperResolutionSnapAlpha(float alpha) {
    return alpha > 0.995 ? 1.0 : (alpha < 0.005 ? 0.0 : alpha);
}
