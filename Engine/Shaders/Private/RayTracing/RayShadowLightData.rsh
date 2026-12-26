// 광원 데이터에서 그림자 광선이 쓸 광원의 모양을 푼다(Docs/Design/RayScene 7장). include하기 전에 파라미터 묶음이
// rayShadowLightData를 선언하거나, 광원 데이터의 이름을 RAY_SHADOW_LIGHT_DATA로 정해야 한다.
#pragma once

#include "/Engine/Private/RayTracing/RayShadowSampling.rsh"

#ifndef RAY_SHADOW_LIGHT_DATA
#define RAY_SHADOW_LIGHT_DATA rayShadowLightData
#endif

// sourceScale은 sourceRadius의 배율이다(방향광의 shadowSourceAngleFactor).
RayShadowLight LoadRayShadowLight(uint lightIndex, float sourceScale) {
    const uint base = lightIndex * ForwardLightFloat4Count;
    const float4 d0 = RAY_SHADOW_LIGHT_DATA[base];
    const float4 d2 = RAY_SHADOW_LIGHT_DATA[base + 2u];
    const float4 d3 = RAY_SHADOW_LIGHT_DATA[base + 3u];
    const float4 d4 = RAY_SHADOW_LIGHT_DATA[base + 4u];
    const float4 d7 = RAY_SHADOW_LIGHT_DATA[base + 7u];
    RayShadowLight light;
    light.position = d0.xyz;
    light.invRadius = d0.w;
    light.direction = d2.xyz;
    light.kind = ForwardLightInteger(d2.w) % ForwardLightChannelScale;
    light.cosOuterCone = d3.x;
    light.sourceRadius = d3.z * sourceScale;
    light.tangent = d4.xyz;
    light.sourceLength = d4.w;
    light.rectBarnCosAngle = d7.x;
    light.rectBarnLength = d7.y;
    return light;
}
