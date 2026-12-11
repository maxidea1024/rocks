// 화면 AO CS 둘의 공용 식이다(Docs/Design/Renderer 30.4절 RS7c — UE PostProcessAmbientOcclusionCommon.ush). UE는
// point 샘플러(SF_Point·clamp, 무작위는 wrap)로 읽는다. 여기서는 같은 texel을 정수 Load로 고른다(floor(uv × 크기)를
// [0, 크기 − 1]로 자름 — HZB R32F는 GLES에서 필터 불가 형식이라 샘플러를 쓸 수 없다). CPU 참조
// Renderer/AmbientOcclusion.cpp가 같은 순서로 float 계산한다.
#pragma once

#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Generated/RendererShaders/AmbientOcclusionParameters.rsh"

// setup 깊이 배율(UE Constant_Float16F_Scale 4096 × 32)·역수와 0 나눗셈 방지 초기값(UE 0.0001)이다.
static const float AoDepthScale = 131072.0;
static const float AoInverseDepthScale = 1.0 / 131072.0;
static const float AoWeightEpsilon = 0.0001;
// group 한 변(8×8 — quad 2×2를 groupshared로 맞춘다)이다.
#define AO_GROUP_SIDE 8

// device Z → view 깊이다(UE ConvertFromDeviceZ — View.invDeviceZToWorldZTransform).
float AoConvertFromDeviceZ(float deviceZ) {
    return deviceZ * invDeviceZToWorldZTransform.x + invDeviceZToWorldZTransform.y +
           1.0 / (deviceZ * invDeviceZToWorldZTransform.z - invDeviceZToWorldZTransform.w);
}

// point·clamp 표본의 texel이다.
int2 AoPointTexel(float2 uv, int2 size) {
    return clamp(int2(floor(uv * float2(size))), int2(0, 0), size - int2(1, 1));
}

int2 AoDepthSize() {
    uint width = 0u;
    uint height = 0u;
    sceneDepth.GetDimensions(width, height);
    return int2(width, height);
}

int2 AoColorSize(Texture2D<float4> colors) {
    uint width = 0u;
    uint height = 0u;
    colors.GetDimensions(width, height);
    return int2(width, height);
}

// GBuffer A 법선(× 2 − 1, 정규화 안 함)이다.
float3 AoGBufferNormal(float2 uv) {
    const int2 size = AoColorSize(gbufferA);
    return gbufferA.Load(int3(AoPointTexel(uv, size), 0)).xyz * 2.0 - 1.0;
}

// UE TakeSmallerAbsDelta다.
float AoTakeSmallerAbsDelta(float left, float mid, float right) {
    const float a = mid - left;
    const float b = right - mid;
    return abs(a) < abs(b) ? a : b;
}

// UE SvPositionToTranslatedWorld다(View 상수 — ndc = ((sv − viewRectMin) × invRenderSize) × (2, −2) + (−1, 1)).
float3 AoSvPositionToTranslatedWorld(float2 sv, float deviceZ) {
    const float2 ndc = ((sv - viewRectMin) * invRenderSize) * float2(2.0, -2.0) + float2(-1.0, 1.0);
    const float4 h = mul(float4(ndc, deviceZ, 1.0), clipToTranslatedWorld);
    return h.xyz / h.w;
}

// 깊이 재구성 법선(translated world, 정규화 안 함)이다(UE ReconstructNormalFromDepthBuffer — 30.4절 RS7c2). 이웃 깊이는
// 장면 extent로 자른 정수 Load다(UE LookupDeviceZ point).
float3 AoReconstructNormalFromDepth(int2 pixel) {
    const int2 maximum = AoDepthSize() - int2(1, 1);
    const float deviceZ = sceneDepth.Load(int3(clamp(pixel, int2(0, 0), maximum), 0));
    const float left = sceneDepth.Load(int3(clamp(pixel + int2(-1, 0), int2(0, 0), maximum), 0));
    const float top = sceneDepth.Load(int3(clamp(pixel + int2(0, -1), int2(0, 0), maximum), 0));
    const float right = sceneDepth.Load(int3(clamp(pixel + int2(1, 0), int2(0, 0), maximum), 0));
    const float bottom = sceneDepth.Load(int3(clamp(pixel + int2(0, 1), int2(0, 0), maximum), 0));
    const float ddx = AoTakeSmallerAbsDelta(left, deviceZ, right);
    const float ddy = AoTakeSmallerAbsDelta(top, deviceZ, bottom);
    const float2 sv = float2(pixel) + 0.5;
    const float3 mid = AoSvPositionToTranslatedWorld(sv, deviceZ);
    const float3 rightVector = AoSvPositionToTranslatedWorld(sv + float2(1.0, 0.0), deviceZ + ddx) - mid;
    const float3 downVector = AoSvPositionToTranslatedWorld(sv + float2(0.0, 1.0), deviceZ + ddy) - mid;
    return cross(rightVector, downVector);
}

// 장면 깊이(view, cm)다.
float AoSceneDepth(float2 uv) {
    return AoConvertFromDeviceZ(sceneDepth.Load(int3(AoPointTexel(uv, AoDepthSize()), 0)));
}

// HZB point 표본 device Z다(uv는 HZB UV, mip은 가까운 정수 — UE SF_Point, 마지막 mip으로 자름).
float AoHzbDeviceZ(float2 uv, float mipLevel) {
    uint width = 0u;
    uint height = 0u;
    hzb.GetDimensions(width, height);
    // HZB mip 수다(HzbMipCountFor — max(floor(log2(max(x, y))), 1)).
    const int mipCount = max((int)firstbithigh(max(width, height)), 1);
    const int level = clamp((int)floor(mipLevel + 0.5), 0, mipCount - 1);
    const int2 size = max(int2(width, height) >> level, int2(1, 1));
    return hzb.Load(int3(AoPointTexel(uv, size), level));
}
