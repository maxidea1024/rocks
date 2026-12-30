// GPU 광원 데이터의 배치다(Docs/Design/Renderer 24.4절 표 — 채우는 쪽은 Renderer/LightGrid의 PackForwardLightData).
// 값은 Renderer/LightGrid.h와 같다. 광원 전체를 푸는 함수는 Lighting/DirectLighting.rsh의 LoadForwardLight다.
#pragma once

// 광원당 float4 수다.
static const uint ForwardLightFloat4Count = 11u;
// 광원 종류다.
static const uint ForwardLightKindDirectional = 0u;
static const uint ForwardLightKindPoint = 1u;
static const uint ForwardLightKindSpot = 2u;
static const uint ForwardLightKindRect = 3u;
// 칸 2의 w = 종류 + 이 배수 × lighting channel 비트다.
static const uint ForwardLightChannelScale = 4u;
// 프리미티브 lighting channel이다(프리미티브 채널이 생기기 전에는 채널 0 — 24.5절).
static const uint ForwardPrimitiveLightingChannels = 1u;
// 칸 5 z의 표지 bit다(32.6.19절).
static const uint ForwardLightFlagShadows = 1u;
static const uint ForwardLightFlagTransmission = 2u;
static const uint ForwardLightFlagVolumetricShadow = 4u;
// 구운 그림자 mask를 쓰는 광원의 채널 bit 넷(bit 3–6)이다(30.6.6절 RS7e2b — 없으면 0).
static const uint ForwardLightStaticShadowShift = 3u;
static const uint ForwardLightStaticShadowMask = 0xFu;
// 구운 물체만 그린 그림자 view가 동적 그림자 view 뒤에 같은 수만큼 있는 local 광원이다(30.6.6절 RS7e2c).
static const uint ForwardLightFlagStaticCasters = 128u;
// 그림자가 구운 mask뿐인 광원이다(UE ShadowedBits 1).
static const uint ForwardLightFlagMaskOnly = 256u;

// 정수 값 float 칸을 푼다.
uint ForwardLightInteger(float packed) {
    return (uint)(packed + 0.5);
}

// 칸 9의 w를 푼다: bit 0은 contact shadow 대상, 그 위는 광선 추적 그림자 마스크의 층 + 1이다(0이면 그림자 맵을 읽는다 —
// Docs/Design/RayScene 7.1절).
bool ForwardLightContactShadowEligible(float packed) {
    return (ForwardLightInteger(packed) & 1u) != 0u;
}

uint ForwardLightRayShadowLayer(float packed) {
    return ForwardLightInteger(packed) >> 1u;
}

// 칸 6의 y를 푼다: 0 이상이면 그림자 atlas의 view 수이고, 음수면 −(가상 그림자의 첫 맵 번호 + 1)이다(Docs/Design/
// VirtualShadows 2.4절). 한 광원이 둘을 함께 쓰지 않는다.
uint ForwardLightShadowViewCount(float packed) {
    return ForwardLightInteger(max(packed, 0.0));
}

// 첫 맵 번호 + 1이다. 가상 그림자를 쓰지 않는 광원은 0이다.
uint ForwardLightVirtualShadow(float packed) {
    return ForwardLightInteger(max(-packed, 0.0));
}
