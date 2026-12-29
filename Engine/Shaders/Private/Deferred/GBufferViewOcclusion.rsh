// 이 view의 GBuffer C 알파 규칙이다(Docs/Design/Renderer 30.6.8절 RS7e3). 구운 조명이 있는 view(VIEW_FLAG_BAKED_LIGHTING)는
// AO 대신 간접 조도를 담는다. View 상수를 묶는 pass만 include한다. 묶지 않는 pass는 PlainGBufferOcclusion을 쓴다.
//
// 사용 예:
//   쓰기: const GBufferTargets targets = EncodeGBuffer(data, ViewGBufferOcclusionDithered(svPosition.xy));
//   읽기: const GBufferData gbuffer = DecodeGBuffer(a, b, c, d, ViewGBufferOcclusion());
#pragma once

#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Private/Deferred/GBufferOcclusion.rsh"
#include "/Engine/Private/Math/ScreenNoise.rsh"
#include "/Engine/Shared/ViewFlagDefinitions.h"

// 8 bit 채널의 가장 큰 정수 값이다.
static const float GBufferOcclusionByteMax = 255.0;

bool ViewHasBakedLighting() {
    return (viewFlags & VIEW_FLAG_BAKED_LIGHTING) != 0u;
}

GBufferOcclusionStorage ViewGBufferOcclusion() {
    GBufferOcclusionStorage storage;
    storage.bakedLighting = ViewHasBakedLighting();
    storage.preExposure = preExposure;
    storage.dither = 0.0;
    return storage;
}

// 저장하기 전에 반 칸 이하의 dither를 더한다(UE QuantizationBias). 부드러운 라이트맵이 거친 반사에서 띠로 보이지 않게
// 한다. position은 SV_Position.xy다.
GBufferOcclusionStorage ViewGBufferOcclusionDithered(float2 position) {
    GBufferOcclusionStorage storage = ViewGBufferOcclusion();
    storage.dither = (PseudoRandomPixel(position) - 0.5) / GBufferOcclusionByteMax;
    return storage;
}
