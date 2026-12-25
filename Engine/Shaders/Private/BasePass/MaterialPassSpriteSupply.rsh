// sprite 입자의 공급 값이다(Docs/Design/Renderer 53.13절 FU13a). MaterialPassParticleSupply.rsh가 include한다.
#pragma once

#include "/Engine/Private/Particles/ParticleSprite.rsh"

// 지금 그리는 입자다(LoadMaterialPassParticle이 채운다).
static ParticleSpriteRecord MaterialPassParticleRecord;
static ParticleSpriteParticle MaterialPassParticle;
static uint MaterialPassParticleIndex;
// 구 법선 머티리얼인가다(생성 원문의 정의라 이 파일은 전처리로 볼 수 없다 — 정점 입력이 상수로 준다).
static bool MaterialPassParticleSphericalNormals;

// 공급 상태를 채운다. MaterialPassInstance를 먼저 둬야 한다.
void LoadMaterialPassParticle(uint particleIndex, bool sphericalNormals) {
    MaterialPassParticleSphericalNormals = sphericalNormals;
    MaterialPassParticleRecord = LoadParticleSpriteRecord();
    MaterialPassParticleIndex = particleIndex;
    MaterialPassParticle = LoadParticleSprite(MaterialPassParticleRecord, MaterialPassInstance, particleIndex);
}

// 입자 반지름 cm다(UE TranslatedWorldPositionAndSize.w — 짧은 변의 절반).
float MaterialPassParticleRadiusValue() {
    const float2 size = abs(MaterialPassParticle.size);
    return 0.5 * min(size.x, size.y);
}

// 머티리얼이 보는 입자 중심이다(camera offset 포함). 구 법선 머티리얼은 pivot이 아니라 sprite 가운데를 중심으로
// 쓴다(UE GENERATE_SPHERICAL_PARTICLE_NORMALS).
float3 MaterialPassParticleCenter() {
    const float3 center = MaterialPassParticle.translatedPosition + MaterialPassParticle.cameraOffset;
    const float3 toMiddle = ParticleSpriteCornerOffset(MaterialPassParticle.basis, MaterialPassParticle.size,
                                                       float2(0.5, 0.5), MaterialPassParticle.pivot);
    return MaterialPassParticleSphericalNormals ? center + toMiddle : center;
}

float3 MaterialPassPreviousParticleCenter() {
    return MaterialPassParticle.previousTranslatedPosition + MaterialPassParticle.previousCameraOffset;
}

// (방향, 속력 cm/s)다. CustomAlignment면 정렬 벡터를 쓴다(UE ParticleVelocity). 멈춘 입자의 방향은 0이다(UE는
// NaN).
float4 MaterialPassParticleVelocity() {
    const bool custom = ParticleSpriteAlignment(MaterialPassParticleRecord) == ParticleSpriteAlignmentCustom;
    const float3 value = custom ? MaterialPassParticle.customAlignment : MaterialPassParticle.velocity;
    return float4(ParticleSafeNormalizeOr(value, float3(0.0, 0.0, 0.0)), length(value));
}

float2 MaterialPassParticleSizeValue() {
    return abs(MaterialPassParticle.size);
}

float MaterialPassParticleRelativeTimeValue() {
    return ParticleSpriteValue(MaterialPassParticleRecord.values, ParticleSpriteAttributeNormalizedAge, 1u,
                               MaterialPassParticleIndex).x;
}

float MaterialPassParticleRandomValue() {
    return ParticleSpriteValue(MaterialPassParticleRecord.values, ParticleSpriteAttributeMaterialRandom, 1u,
                               MaterialPassParticleIndex).x;
}

float MaterialPassParticleSubUvLerpValue() {
    return ParticleSpriteSubUvLerp(MaterialPassParticleRecord, MaterialPassParticle.subImage);
}

// 라디안이다.
float MaterialPassParticleRotationValue() {
    return MaterialPassParticle.rotation;
}

float MaterialPassParticleMacroUvRadius() {
    return MaterialPassParticleRecord.macroUvRadius;
}

float4 MaterialPassParticleDynamicValue(uint index) {
    return ParticleSpriteValue(MaterialPassParticleRecord.values, ParticleSpriteAttributeDynamicParameter + index, 4u,
                               MaterialPassParticleIndex);
}
