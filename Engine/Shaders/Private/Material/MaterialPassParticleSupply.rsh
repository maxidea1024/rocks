// 머티리얼 pass의 입자 공급 함수다(Docs/Design/MaterialSystem 6.9절 "입자 공급 함수" 개정 160). 공급 기능
// PARTICLE의 함수형 문맥 값(MaterialPass<이름>·MaterialPassPrevious<이름>)을 모두 정의한다(생성 표
// MaterialContext.rsh). 입자 정점 입력(예: Plume Sprite)을 그리는 pass가 다음 순서로 include한다:
//   #define MATERIAL_SUPPLY_PARTICLE 1      (VIEW도 — 화면 위치·카메라 위치를 읽는다)
//   #include "/Engine/Private/Material/MaterialContext.rsh"
//   #include "/Engine/Private/BasePass/MaterialPassSupply.rsh"
//   #include "/Engine/Private/BasePass/MaterialPassSceneSupply.rsh"      (MATERIAL_SUPPLY_SCENE일 때)
//   #include "/Engine/Private/Material/MaterialPassParticleSupply.rsh"
//   #include "/Engine/Private/Material/MaterialCommon.rsh"
//
// 정점 입력이 Evaluate* 전에 하는 일(정점·픽셀 단계마다):
//   1. MATERIAL_PASS_FILL_PARTICLE_DEFAULTS(inputs)로 입자 칸을 UE 기본값으로 채운다. 정점 단계는
//      MATERIAL_PASS_FILL_PREVIOUS_PARTICLE_DEFAULTS(inputs)도 부른다.
//   2. 가진 값으로 particle 칸(inputs.particleColor 등)과 MaterialPassParticle을 덮어쓴다.
//   3. 메시 입자면 MATERIAL_PASS_FILL_PARTICLE_TRANSFORM_FIELDS(inputs)를 부른다.
//
// 그림자 깊이처럼 장면 깊이와 near 평면을 쓰면 안 되는 pass는 include 전에
// MATERIAL_PASS_SPHERICAL_OPACITY_FOR_SHADOW_DEPTHS를 1로 정의한다(UE
// SPHERICAL_OPACITY_FOR_SHADOW_DEPTHS).
#pragma once

#ifndef MATERIAL_PASS_SPHERICAL_OPACITY_FOR_SHADOW_DEPTHS
#define MATERIAL_PASS_SPHERICAL_OPACITY_FOR_SHADOW_DEPTHS 0
#endif

// 장면 텍스처가 없는 pass의 장면 깊이(cm)다(UE SCENE_TEXTURES_DISABLED_SCENE_DEPTH_VALUE — 불투명 물체에
// 잘리지 않는다).
#define MATERIAL_PASS_PARTICLE_UNSUPPLIED_SCENE_DEPTH 1.0e6
// 구형 불투명도의 최소 반지름(cm)이다(UE GetSphericalParticleOpacity).
#define MATERIAL_PASS_PARTICLE_MINIMUM_RADIUS 0.000001
// ParticleRadius 값의 하한(cm)이다(UE BaseMaterialExpressions.ini ParticleRadius — 반지름으로 나누는
// 머티리얼을 지킨다).
#define MATERIAL_PASS_PARTICLE_RADIUS_FLOOR 0.001
#define MATERIAL_PASS_DYNAMIC_PARAMETER_COUNT 4u

// 칸이 없는(함수형) 입자 값이다. 정점 입력이 채우고, 채우지 않은 값은 0이다.
struct MaterialPassParticleState {
    // 입자 반지름(cm — UE TranslatedWorldPositionAndSize.w)이다.
    float radius;
    // Sprite 회전(라디안)이다.
    float spriteRotation;
    // MacroUV의 중심(NDC xy)과 배율(zw)이다.
    float4 macroUv;
    // 쓴 dynamic parameter 성분의 비트다: 비트 (번호 × 4 + 성분). 꺼진 성분은 노드 기본값이다.
    uint dynamicParameterValidMask;
    float4 dynamicParameter0;
    float4 dynamicParameter1;
    float4 dynamicParameter2;
    float4 dynamicParameter3;
    // 메시 입자의 회전·크기(행 벡터)와 그 역이다. Sprite·Ribbon은 채우지 않는다(UE와 같다).
    float3x3 particleToWorld3x3;
    float3x3 worldToParticle3x3;
    // 메시 입자 원점의 translated world 위치(카메라 상대, cm)다.
    float3 originTranslated;
};

static MaterialPassParticleState MaterialPassParticle = (MaterialPassParticleState)0;

// ---- 칸 채우기 ----

// 입자 칸의 UE 기본값(색·motion blur 감쇠 1, 나머지 0)이다.
#define MATERIAL_PASS_FILL_PARTICLE_DEFAULTS(inputs)                                                         \
    (inputs).particleColor = float4(1.0, 1.0, 1.0, 1.0);                                                     \
    (inputs).particleDirection = float3(0.0, 0.0, 0.0);                                                      \
    (inputs).particleMotionBlurFade = 1.0;                                                                   \
    (inputs).particlePositionTranslated = float3(0.0, 0.0, 0.0);                                             \
    (inputs).particleRelativeTime = 0.0;                                                                     \
    (inputs).particleRandom = 0.0;                                                                           \
    (inputs).particleSpeed = 0.0;                                                                            \
    (inputs).particleSize = float2(0.0, 0.0);                                                                \
    (inputs).particleSubUvCoords0 = float2(0.0, 0.0);                                                        \
    (inputs).particleSubUvCoords1 = float2(0.0, 0.0);                                                        \
    (inputs).particleSubUvLerp = 0.0;                                                                        \
    (inputs).particleToWorld = (float4x4)0;                                                                  \
    (inputs).worldToParticle = (float4x4)0

// 이전 프레임 입자 칸(MaterialVertexInputs만)이다.
#define MATERIAL_PASS_FILL_PREVIOUS_PARTICLE_DEFAULTS(inputs)                                                \
    (inputs).previousParticlePositionTranslated = float3(0.0, 0.0, 0.0)

// MaterialPassParticle의 변환으로 행렬 칸을 채운다(메시 입자).
#define MATERIAL_PASS_FILL_PARTICLE_TRANSFORM_FIELDS(inputs)                                                 \
    (inputs).particleToWorld = MaterialPassParticleToWorldMatrix();                                          \
    (inputs).worldToParticle = MaterialPassWorldToParticleMatrix()

// ---- 변환 ----

// 입자 원점의 world 위치(float로 줄인 값)다.
float3 MaterialPassParticleWorldOrigin() {
    return cameraPositionHigh + (cameraPositionLow + MaterialPassParticle.originTranslated);
}

// 이전 카메라 기준의 입자 원점이다(UE — 입자 변환은 현재 것이고 PrevPreViewTranslation만 쓴다).
float3 MaterialPassPreviousParticleOriginTranslated() {
    precise const float3 cameraDelta =
        (cameraPositionHigh - prevCameraPositionHigh) + (cameraPositionLow - prevCameraPositionLow);
    return MaterialPassParticle.originTranslated + cameraDelta;
}

float4x4 MaterialPassParticleToWorldMatrix() {
    return MaterialPassAffine(MaterialPassParticle.particleToWorld3x3, MaterialPassParticleWorldOrigin());
}

float4x4 MaterialPassWorldToParticleMatrix() {
    return MaterialPassAffine(MaterialPassParticle.worldToParticle3x3,
                              -mul(MaterialPassParticleWorldOrigin(), MaterialPassParticle.worldToParticle3x3));
}

float3 MaterialPassParticleWorldPositionToParticle(MaterialDouble3 position) {
    const float3 translated = MaterialPassRelativeFromDouble(position, cameraPositionHigh) - cameraPositionLow;
    return mul(translated - MaterialPassParticle.originTranslated, MaterialPassParticle.worldToParticle3x3);
}

MaterialDouble3 MaterialPassParticlePositionToWorldDouble(float3 position) {
    return MaterialPassDoubleFromParts(cameraPositionHigh,
                                       cameraPositionLow + (mul(position, MaterialPassParticle.particleToWorld3x3) +
                                                            MaterialPassParticle.originTranslated));
}

#define MaterialPassGetParticleToWorld(c) MaterialPassParticleToWorldMatrix()
#define MaterialPassGetWorldToParticle(c) MaterialPassWorldToParticleMatrix()
#define MaterialPassTransformTranslatedWorldPositionToParticle(c, a0)                                        \
    mul((a0) - MaterialPassParticle.originTranslated, MaterialPassParticle.worldToParticle3x3)
#define MaterialPassPreviousTransformTranslatedWorldPositionToParticle(c, a0)                                \
    mul((a0) - MaterialPassPreviousParticleOriginTranslated(), MaterialPassParticle.worldToParticle3x3)
#define MaterialPassTransformTranslatedWorldVectorToParticle(c, a0) mul((a0), MaterialPassParticle.worldToParticle3x3)
#define MaterialPassTransformWorldPositionToParticle(c, a0) MaterialPassParticleWorldPositionToParticle((a0))
#define MaterialPassTransformWorldVectorToParticle(c, a0) mul((a0), MaterialPassParticle.worldToParticle3x3)
#define MaterialPassTransformParticlePositionToWorld(c, a0) MaterialPassParticlePositionToWorldDouble((a0))
#define MaterialPassTransformParticleVectorToWorld(c, a0) mul((a0), MaterialPassParticle.particleToWorld3x3)
#define MaterialPassTransformParticlePositionToTranslatedWorld(c, a0)                                        \
    (mul((a0), MaterialPassParticle.particleToWorld3x3) + MaterialPassParticle.originTranslated)
#define MaterialPassPreviousTransformParticlePositionToTranslatedWorld(c, a0)                                \
    (mul((a0), MaterialPassParticle.particleToWorld3x3) + MaterialPassPreviousParticleOriginTranslated())
#define MaterialPassTransformParticleVectorToTranslatedWorld(c, a0) mul((a0), MaterialPassParticle.particleToWorld3x3)

// ---- 위치·크기 ----

#define MaterialPassParticlePositionAbsolute(c)                                                              \
    MaterialPassDoubleFromParts(cameraPositionHigh, cameraPositionLow + (c).particlePositionTranslated)
#define MaterialPassPreviousParticlePositionAbsolute(c)                                                      \
    MaterialPassDoubleFromParts(prevCameraPositionHigh,                                                      \
                                prevCameraPositionLow + (c).previousParticlePositionTranslated)
#define MaterialPassParticleRadius(c) max(MaterialPassParticle.radius, MATERIAL_PASS_PARTICLE_RADIUS_FLOOR)
// float2(라디안, 도)다.
#define MaterialPassParticleSpriteRotation(c)                                                                \
    float2(MaterialPassParticle.spriteRotation, degrees(MaterialPassParticle.spriteRotation))
// UE GetParticleMacroUV다.
#define MaterialPassParticleMacroUv(c)                                                                       \
    (((c).screenPosition.xy / (c).screenPosition.w - MaterialPassParticle.macroUv.xy) *                      \
         MaterialPassParticle.macroUv.zw +                                                                   \
     float2(0.5, 0.5))

// ---- dynamic parameter ----

// UE GetDynamicParameter(Niagara)다: 쓰지 않은 성분은 노드 기본값이다.
float4 MaterialPassDynamicParameterOf(float4 fallback, uint index) {
    if (index >= MATERIAL_PASS_DYNAMIC_PARAMETER_COUNT) {
        return fallback;
    }

    const float4 values = index == 0u   ? MaterialPassParticle.dynamicParameter0
                          : index == 1u ? MaterialPassParticle.dynamicParameter1
                          : index == 2u ? MaterialPassParticle.dynamicParameter2
                                        : MaterialPassParticle.dynamicParameter3;
    const uint valid = MaterialPassParticle.dynamicParameterValidMask >> (index * 4u);
    return float4((valid & 1u) != 0u ? values.x : fallback.x, (valid & 2u) != 0u ? values.y : fallback.y,
                  (valid & 4u) != 0u ? values.z : fallback.z, (valid & 8u) != 0u ? values.w : fallback.w);
}

#define MaterialPassDynamicParameter(c, a0, a1) MaterialPassDynamicParameterOf((a0), (a1))

// ---- 구형 불투명도 ----

// UE GetSphericalParticleOpacity다: billboard를 구로 보고 시선이 지나는 두께로 불투명도를 낸다.
// viewDepth는 clip w다(UE ScreenPosition.w).
float MaterialPassSphericalParticleOpacityOf(float3 position, float3 center, float viewDepth, float2 bufferUv,
                                             float nearDistance, float density) {
    const float radius = max(MATERIAL_PASS_PARTICLE_MINIMUM_RADIUS, MaterialPassParticle.radius);
    const float distanceToCenter = length(position - center);
    if (distanceToCenter >= radius) {
        return 0.0;
    }

    const float halfThickness = sqrt(max(radius * radius - distanceToCenter * distanceToCenter, 0.0));
#if MATERIAL_PASS_SPHERICAL_OPACITY_FOR_SHADOW_DEPTHS
    const float thickness = halfThickness * 2.0;
#else
#if MATERIAL_SUPPLY_SCENE
    const float sceneDistance = MaterialPassSceneDepthAtUv(bufferUv);
#else
    const float sceneDistance = MATERIAL_PASS_PARTICLE_UNSUPPLIED_SCENE_DEPTH;
#endif
    // 구와 만나는 불투명 물체 뒤는 뺀다.
    const float thickness = min(sceneDistance, viewDepth + halfThickness) - (viewDepth - halfThickness);
#endif
    // 밀도는 반지름으로 나눠 최종 불투명도가 입자 크기에 매이지 않는다.
    float opacity = saturate(1.0 - exp2(-(density / radius) * (1.0 - distanceToCenter / radius) * thickness));
#if !MATERIAL_PASS_SPHERICAL_OPACITY_FOR_SHADOW_DEPTHS
    // near 평면에 다가가면 사라진다.
    opacity *= saturate((viewDepth - radius - nearDistance) / radius);
#endif
    return opacity;
}

#define MaterialPassSphericalParticleOpacity(c, a0)                                                          \
    MaterialPassSphericalParticleOpacityOf((c).translatedWorldPositionNoShaderOffsets,                       \
                                           (c).particlePositionTranslated, (c).screenPosition.w,             \
                                           (c).svPosition.xy * (c).sceneTexelSize, (c).nearPlane, (a0))
