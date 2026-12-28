// 경로 추적이 고른 광원의 빛을 한 자리에 비추는 함수다(Docs/Design/RayScene 10.5·13.5절): MIS의 무게, 산란한 몫, 그림자.
// 비추는 CS(PathTracingShade.rsf)와 광선 위에서 국소 광원을 고르는 CS(PathTracingSegmentLights.rsf)가 같이 쓴다.
//
// include하기 전에 PathTracing/PathTracingLighting.rsh를 include하고 PathTracingRoot, pathTracingVolumes, 광선 추적의 자원을
// 선언해야 한다.
//
// 사용 예:
//   const float3 seen = PathLightSeen(slot, surface, place, light, picked, PathVolumeToLight);
//   const float3 lit = PathLightResponse(surface, scattering, light) * picked.radianceOverPdf * weight * seen;
#pragma once

#include "/Engine/Private/PathTracing/PathTracingCommon.rsh"
#include "/Engine/Private/PathTracing/PathTracingLights.rsh"
#include "/Engine/Private/PathTracing/PathTracingSurface.rsh"
#include "/Engine/Private/PathTracing/PathTracingVolumes.rsh"
#include "/Engine/Private/RayTracing/RayHitPlace.rsh"
#include "/Engine/Private/RayTracing/RaySceneCommon.rsh"
#include "/Engine/Private/RayTracing/RayTransmission.rsh"

// 광선의 시작을 표면에서 띄우는 거리(cm)의 하한과, 카메라까지의 거리에 곱하는 값이다(8.4.3절과 같다).
static const float PathRayBias = 0.05;
static const float PathRayRelativeBias = 1.0e-4;

// 매질이나 볼륨에서 산란한 자리인가다. 광원과 하늘의 볼륨 산란 설정을 따른다.
bool ScattersInMedium(PathSurface surface) {
    return surface.model == PathModelMedium;
}

// direction으로 떠나는 광선의 시작이다.
float3 PathRayStart(RayHitPlace place, float3 direction) {
    const float bias = max(length(place.position) * PathRayRelativeBias, PathRayBias);
    return place.position + place.normal * (dot(place.normal, direction) < 0.0 ? -bias : bias);
}

// 자기 확률 own으로 고른 표본의 무게다. other는 다른 방법이 같은 방향을 고를 확률이다.
float PathPowerHeuristic(float own, float other) {
    const float ratio = other / own;
    return 1.0 / (1.0 + ratio * ratio);
}

// lobe마다 광원의 배율을 곱한 BRDF × cos다.
float3 PathLightResponse(PathSurface surface, PathScattering scattering, ForwardLight light) {
    const float3 response = scattering.diffuse * light.diffuseScale + scattering.specular * light.specularScale;
    return ScattersInMedium(surface) ? response * light.volumetricScatteringIntensity : response;
}

// 그림자 광선이 안개와 대기를 지난 비율이다. use는 PathVolumeSeed의 쓰임새다.
float3 PathVolumesSeen(uint slot, RayDesc ray, bool seesVolumes, uint use) {
    float3 seen = float3(1.0, 1.0, 1.0);
    [branch]
    if (seesVolumes) {
        const PathVolumeRay volumes = MakePathVolumeRay(ray.Origin, ray.Direction);
        seen = PathVolumeTransmittance(volumes, ray.TMax, PathVolumeSeed(slot, use));
    }

    return seen;
}

// 광원의 빛이 이 자리에 닿는 비율이다. 반투명한 면을 지나면 색이 든다.
float3 PathLightSeen(uint slot, PathSurface surface, RayHitPlace place, ForwardLight light, PathLightRay lightRay,
                     uint use) {
    float3 seen = float3(1.0, 1.0, 1.0);
    if (ScattersInMedium(surface) ? light.castsVolumetricShadow : light.castsShadows) {
        const RayDesc ray =
            MakeRay(PathRayStart(place, lightRay.direction), 0.0, lightRay.direction, lightRay.reach);
        const float roughness = PathTracingHas(PathTracingRoughens) ? PathShadowRoughness(surface) : 0.0;
        seen = TraceRayTransmission(ray, roughness);
        if (any(seen > 0.0)) {
            seen *= PathVolumesSeen(slot, ray, surface.seesVolumes, use);
        }
    }

    return seen;
}
