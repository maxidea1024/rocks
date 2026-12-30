// 반투명 조명 볼륨 outer cascade 가장자리 fade다(Docs/Design/Renderer 52.6절 TLV2·52.10절 TLV5a — UE
// TranslucencyVolumeInjectionCommon.ush GetBorderLerpFactorFromVolumeUVs). 광원 주입 CS와 temporal CS가 쓴다. CPU 참조는
// Renderer/TranslucencyLightingVolume.h TranslucencyVolumeBorderLerpFactor다.
#pragma once

// 경계 voxel fade 기울기(UE GetBorderLerpFactorFromVolumeUVs TransitionScale — C++
// TranslucencyVolumeBorderTransitionScale)다.
static const float TranslucencyVolumeBorderTransitionScale = 10.0;

// UE GetBorderLerpFactor(VolumeCoord)다: outer 볼륨 가장자리로 가며 0이 되는 3D lerp다.
float TranslucencyVolumeBorderLerpFactor(uint3 coord, float invDim) {
    const float3 volumeUvs = (float3(coord) + 0.5) * invDim;
    const float3 fadeUvs = volumeUvs * (1.0 + 4.0 * invDim) - 2.0 * invDim;
    const float3 factors = saturate((0.5 - abs(fadeUvs - 0.5)) * TranslucencyVolumeBorderTransitionScale);
    return factors.x * factors.y * factors.z;
}
