// 입자 시뮬레이션 공간의 변환이다(Docs/Design/Renderer 53.13절 FU13a). 모든 입자 모양이 함께 쓴다.
#pragma once

#include "/Engine/Private/Particles/ParticleSpriteMath.rsh"
#include "/Engine/Private/Scene/GpuSceneRead.rsh"

// local이면 값이 물체 공간이고, 아니면 원점(high + low)에 더한 world 위치다.
struct ParticleSpace {
    bool local;
    float3 originHigh;
    float3 originLow;
};

// 유한한 위치인가다(exponent bit으로 본다 — 최적화가 isfinite를 지우지 않게).
bool ParticlePositionIsFinite(float3 position) {
    const uint3 exponents = asuint(position) & 0x7F800000u;
    return exponents.x != 0x7F800000u && exponents.y != 0x7F800000u && exponents.z != 0x7F800000u;
}

// 시뮬레이션 위치의 카메라 상대 위치다(UE SimToWorldPos + PreViewTranslation).
float3 ParticleTranslatedWorldPosition(ParticleSpace space, GpuSceneInstance instance, float3 position) {
    precise const float3 world =
        (space.originHigh - cameraPositionHigh) + ((space.originLow - cameraPositionLow) + position);
    const float3 local = GpuSceneTranslatedWorldPosition(instance, position);
    return space.local ? local : world;
}

float3 ParticlePreviousTranslatedWorldPosition(ParticleSpace space, GpuSceneInstance instance, float3 position) {
    precise const float3 world =
        (space.originHigh - prevCameraPositionHigh) + ((space.originLow - prevCameraPositionLow) + position);
    const float3 local = GpuScenePreviousTranslatedWorldPosition(instance, position);
    return space.local ? local : world;
}

// 시뮬레이션 벡터의 월드 벡터다(local 공간이면 scale을 뺀 회전만 — UE SimToWorldVec·LocalToWorldVec).
float3 ParticleVectorToWorld(ParticleSpace space, float3x3 localToWorld, float3 value) {
    const float3 rotated = value.x * ParticleSafeNormalize(localToWorld[0]) +
                           value.y * ParticleSafeNormalize(localToWorld[1]) +
                           value.z * ParticleSafeNormalize(localToWorld[2]);
    return space.local ? rotated : value;
}

// 현재 프레임 위치에서 속도만큼 되돌린 점의, 이전 카메라 기준 위치다(정밀 이동이 아닐 때 — UE DeltaSeconds 근사).
float3 ParticleApproximatePreviousPosition(float3 translatedPosition, float3 velocity, float deltaSeconds) {
    precise const float3 current = (cameraPositionHigh - prevCameraPositionHigh) +
                                   ((cameraPositionLow - prevCameraPositionLow) + translatedPosition);
    return current - velocity * deltaSeconds;
}

float3 ParticleMatrixColumn(float4x4 value, uint column) {
    return float3(value[0][column], value[1][column], value[2][column]);
}
