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
// 칸 5 z의 표지 bit다(32.6.19절).
static const uint ForwardLightFlagShadows = 1u;
static const uint ForwardLightFlagTransmission = 2u;
static const uint ForwardLightFlagVolumetricShadow = 4u;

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
