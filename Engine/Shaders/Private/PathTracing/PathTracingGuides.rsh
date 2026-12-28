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

// 경로의 거칠기가 아래 값까지면 모두 담고 위 값부터는 담지 않는다.
static const float PathGuideSharpRoughness = 0.1;
static const float PathGuideRoughRoughness = 0.15;

float PathGuideWeight(float pathRoughness) {
    return 1.0 - saturate((pathRoughness - PathGuideSharpRoughness) /
                          (PathGuideRoughRoughness - PathGuideSharpRoughness));
}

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

// 볼륨은 확산하는 면처럼 색만 담는다(13.13절). gathered는 광선 위에서 산란한 몫의 합에 경로의 무게를 곱한 것이다.
void AddPathVolumeGuide(RWByteAddressBuffer lights, uint slot, float3 gathered, float pathRoughness) {
    if (PathTracingHas(PathTracingGuides)) {
        const uint address = PathGuideAddress(slot);
        const float3 before = asfloat(lights.Load3(address));
        lights.Store3(address, asuint(before + gathered * PathGuideWeight(pathRoughness)));
    }
}
