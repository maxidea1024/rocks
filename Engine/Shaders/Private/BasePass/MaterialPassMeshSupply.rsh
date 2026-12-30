// mesh 입자의 공급 값이다(Docs/Design/Renderer 53.13c절 5.2). MaterialPassParticleSupply.rsh가 include한다.
#pragma once

#include "/Engine/Private/Particles/ParticleMesh.rsh"

// 지금 그리는 입자다(LoadMaterialPassParticle이 채운다).
static ParticleMeshRecord MaterialPassParticleRecord;
static ParticleMeshParticle MaterialPassParticle;
static uint MaterialPassParticleIndex;

// 공급 상태를 채운다. MaterialPassInstance(물체)를 먼저 둬야 한다. Instance 공간은 입자이고,
// MaterialPassLocalToWorldSpace는 부르는 단계가 둔다(정점은 입자, 픽셀은 물체).
void LoadMaterialPassParticle(uint particleIndex) {
    MaterialPassParticleRecord = LoadParticleMeshRecord();
    MaterialPassParticleIndex = particleIndex;
    MaterialPassParticle = LoadParticleMesh(MaterialPassParticleRecord, MaterialPassInstance, particleIndex);
    MaterialPassInstanceSpace = MaterialPassParticle.transform;
}

// UE mesh 정점 팩토리는 반지름 1을 준다(TranslatedWorldPositionAndSize.w).
float MaterialPassParticleRadiusValue() {
    return 1.0;
}

// 입자 변환의 원점이다(카메라 offset과 메시 offset 포함).
float3 MaterialPassParticleCenter() {
    return GpuSceneTranslatedWorldPosition(MaterialPassParticle.transform, float3(0.0, 0.0, 0.0));
}

float3 MaterialPassPreviousParticleCenter() {
    return GpuScenePreviousTranslatedWorldPosition(MaterialPassParticle.transform, float3(0.0, 0.0, 0.0));
}

// (방향, 속력 cm/s)다. 멈춘 입자의 방향은 0이다.
float4 MaterialPassParticleVelocity() {
    const float3 value = MaterialPassParticle.velocity;
    return float4(ParticleSafeNormalizeOr(value, float3(0.0, 0.0, 0.0)), length(value));
}

float MaterialPassParticleRelativeTimeValue() {
    return ParticleMeshValue(MaterialPassParticleRecord.values, ParticleMeshAttributeNormalizedAge, 1u,
                             MaterialPassParticleIndex).x;
}

float MaterialPassParticleRandomValue() {
    return ParticleMeshValue(MaterialPassParticleRecord.values, ParticleMeshAttributeMaterialRandom, 1u,
                             MaterialPassParticleIndex).x;
}

float MaterialPassParticleSubUvLerpValue() {
    return ParticleMeshSubUvLerp(MaterialPassParticleRecord, MaterialPassParticle.subImage);
}

// UE mesh 정점 팩토리는 입자 크기·sprite 회전·macro UV를 채우지 않는다.
float2 MaterialPassParticleSizeValue() {
    return float2(0.0, 0.0);
}

float MaterialPassParticleRotationValue() {
    return 0.0;
}

float MaterialPassParticleMacroUvRadius() {
    return 0.0;
}

float4 MaterialPassParticleDynamicValue(uint index) {
    return ParticleMeshValue(MaterialPassParticleRecord.values, ParticleMeshAttributeDynamicParameter + index, 4u,
                             MaterialPassParticleIndex);
}

float4 MaterialPassParticleColorValue() {
    return ParticleMeshValue(MaterialPassParticleRecord.values, ParticleMeshAttributeColor, 4u,
                             MaterialPassParticleIndex);
}

// SubUV 프레임 둘의 UV다. uv는 메시 UV 채널 0이다.
float4 MaterialPassParticleMeshSubUvs(float2 uv) {
    return ParticleSubUvs(MaterialPassParticleRecord.subImageSize, MaterialPassParticle.subImage, uv);
}
