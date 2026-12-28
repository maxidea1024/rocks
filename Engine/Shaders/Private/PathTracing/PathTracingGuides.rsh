// 표본 하나가 잡음 제거의 안내 그림에 담을 색과 법선이다(Docs/Design/RayScene 11.5절). 담는 규칙은 PathTracingShade.rsf에 있다.
//
// include하기 전에 PathTracingParameters와 PathTracingConstants를 선언해야 한다. 광선마다의 자리는 pathTracingLights 버퍼에서
// 모든 빛 뒤다.
#pragma once

#include "/Engine/Private/PathTracing/PathTracingCommon.rsh"

struct PathGuides {
    float3 albedo;
    float3 normal;
};

uint PathGuideAddress(uint slot) {
    return PathTracingRoot.pathTracingState.y * PathTracingLightBytes + slot * PathTracingGuideBytes;
}

PathGuides LoadPathGuides(ByteAddressBuffer lights, uint slot) {
    PathGuides guides;
    guides.albedo = asfloat(lights.Load3(PathGuideAddress(slot)));
    guides.normal = asfloat(lights.Load3(PathGuideAddress(slot) + 16u));
    return guides;
}

PathGuides LoadPathGuides(RWByteAddressBuffer lights, uint slot) {
    PathGuides guides;
    guides.albedo = asfloat(lights.Load3(PathGuideAddress(slot)));
    guides.normal = asfloat(lights.Load3(PathGuideAddress(slot) + 16u));
    return guides;
}

void StorePathGuides(RWByteAddressBuffer lights, uint slot, PathGuides guides) {
    lights.Store4(PathGuideAddress(slot), uint4(asuint(guides.albedo), 0u));
    lights.Store4(PathGuideAddress(slot) + 16u, uint4(asuint(guides.normal), 0u));
}
