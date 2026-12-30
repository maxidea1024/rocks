// ribbon 입자의 공급 값이다(Docs/Design/Renderer 53.13b절 FU13b). MaterialPassParticleSupply.rsh가 include한다. 값은
// 리본 위의 점(구간 시작 순 번호와 비율)에서 두 입자를 선형 보간한 것이다.
#pragma once

#include "/Engine/Private/Particles/ParticleRibbon.rsh"

// 지금 그리는 리본 위의 점이다(LoadMaterialPassParticle이 채운다).
static ParticleRibbonRecord MaterialPassParticleRecord;
static ParticleRibbonPoint MaterialPassRibbonPoint;
// 중심선의 카메라 상대 위치와, 이전 카메라 기준의 이전 위치다.
static float3 MaterialPassRibbonCenter;
static float3 MaterialPassRibbonPreviousCenter;

// 공급 상태를 채운다. MaterialPassInstance를 먼저 둬야 한다. 중심 위치는 호출자가 이어서 둔다(정점은 계산한 값,
// 픽셀은 보간한 값).
void LoadMaterialPassParticle(uint order, float alpha) {
    MaterialPassParticleRecord = LoadParticleRibbonRecord();
    MaterialPassRibbonPoint = LoadParticleRibbonPoint(MaterialPassParticleRecord, order, alpha);
}

float MaterialPassRibbonWidth() {
    return ParticleRibbonValue(MaterialPassParticleRecord, ParticleRibbonAttributeWidth, 1u,
                               MaterialPassRibbonPoint).x;
}

float2 MaterialPassParticleSizeValue() {
    const float width = MaterialPassRibbonWidth();
    return float2(width, width);
}

// 폭의 절반이다(UE TranslatedWorldPositionAndSize.w).
float MaterialPassParticleRadiusValue() {
    return MaterialPassRibbonWidth() * 0.5;
}

float3 MaterialPassParticleCenter() {
    return MaterialPassRibbonCenter;
}

float3 MaterialPassPreviousParticleCenter() {
    return MaterialPassRibbonPreviousCenter;
}

// (방향, 속력 cm/s)다.
float4 MaterialPassParticleVelocity() {
    const float3 value =
        ParticleRibbonVelocity(MaterialPassParticleRecord, MaterialPassInstance, MaterialPassRibbonPoint);
    return float4(ParticleSafeNormalizeOr(value, float3(0.0, 0.0, 0.0)), length(value));
}

float MaterialPassParticleRelativeTimeValue() {
    return ParticleRibbonValue(MaterialPassParticleRecord, ParticleRibbonAttributeNormalizedAge, 1u,
                               MaterialPassRibbonPoint).x;
}

float MaterialPassParticleRandomValue() {
    return ParticleRibbonValue(MaterialPassParticleRecord, ParticleRibbonAttributeMaterialRandom, 1u,
                               MaterialPassRibbonPoint).x;
}

// UE ribbon 정점 팩토리는 SubUV·sprite 회전·macro UV를 채우지 않는다.
float MaterialPassParticleSubUvLerpValue() {
    return 0.0;
}

float MaterialPassParticleRotationValue() {
    return 0.0;
}

float MaterialPassParticleMacroUvRadius() {
    return 0.0;
}

float4 MaterialPassParticleDynamicValue(uint index) {
    return ParticleRibbonValue(MaterialPassParticleRecord, ParticleRibbonAttributeDynamicParameter + index, 4u,
                               MaterialPassRibbonPoint);
}
