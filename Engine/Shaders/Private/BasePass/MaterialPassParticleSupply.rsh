// 메시 pass의 입자 공급 함수다(Docs/Design/Renderer 53.13절 FU13a, MaterialSystem 6.9절 Particle 값). 정점 입력이
// MATERIAL_SUPPLY_PARTICLE을 정의했을 때 MeshPassCommon.rsh가 MaterialPassSupply.rsh(와 장면 공급) 뒤에
// include한다. 정점 입력이 LoadMaterialPassParticle로 공급 상태를 두고, 정점·픽셀 단계가 같은 함수로 값을 얻는다
// (입자마다 하나인 값은 보간자로 넘기지 않는다 — 차이 FUD30).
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

static const float4x4 MaterialPassParticleIdentity = {1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0,
                                                      0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0};

// 정점·픽셀 문맥 구조체의 입자 칸이다. color는 픽셀 coverage를 적용한 색, subUvs는 프레임 둘의 UV다.
#define MATERIAL_PASS_FILL_PARTICLE_FIELDS(inputs, color, subUvs)                                            \
    (inputs).particleColor = (color);                                                                        \
    (inputs).particleDirection = MaterialPassParticleVelocity().xyz;                                         \
    (inputs).particleSpeed = MaterialPassParticleVelocity().w;                                               \
    (inputs).particleMotionBlurFade = 1.0;                                                                   \
    (inputs).particlePositionTranslated = MaterialPassParticleCenter();                                      \
    (inputs).particleRelativeTime = ParticleAttribute(MaterialPassParticleRecord.values,                     \
                                                      ParticleSpriteAttributeNormalizedAge, 1u,              \
                                                      MaterialPassParticleIndex).x;                          \
    (inputs).particleRandom = ParticleAttribute(MaterialPassParticleRecord.values,                           \
                                                ParticleSpriteAttributeMaterialRandom, 1u,                   \
                                                MaterialPassParticleIndex).x;                                \
    (inputs).particleSize = abs(MaterialPassParticle.size);                                                  \
    (inputs).particleSubUvCoords0 = (subUvs).xy;                                                             \
    (inputs).particleSubUvCoords1 = (subUvs).zw;                                                             \
    (inputs).particleSubUvLerp = ParticleSpriteSubUvLerp(MaterialPassParticleRecord, MaterialPassParticle.subImage); \
    (inputs).particleToWorld = MaterialPassParticleIdentity;                                                 \
    (inputs).worldToParticle = MaterialPassParticleIdentity

// sprite의 입자 변환은 항등이다(UE sprite 정점 팩토리는 ParticleToWorld를 채우지 않는다). 입자 공간은 월드 공간이다.
#define MaterialPassGetParticleToWorld(c) MaterialPassParticleIdentity
#define MaterialPassGetWorldToParticle(c) MaterialPassParticleIdentity

float3 MaterialPassTranslatedToWorldFloat(float3 position) {
    return position + cameraPositionLow + cameraPositionHigh;
}

float3 MaterialPassPreviousTranslatedToWorldFloat(float3 position) {
    return position + prevCameraPositionLow + prevCameraPositionHigh;
}

#define MaterialPassTransformTranslatedWorldPositionToParticle(c, a0) MaterialPassTranslatedToWorldFloat((a0))
#define MaterialPassPreviousTransformTranslatedWorldPositionToParticle(c, a0)                                \
    MaterialPassPreviousTranslatedToWorldFloat((a0))
#define MaterialPassTransformTranslatedWorldVectorToParticle(c, a0) (a0)
#define MaterialPassTransformWorldPositionToParticle(c, a0) MaterialPassRelativeFromDouble((a0), float3(0.0, 0.0, 0.0))
#define MaterialPassTransformWorldVectorToParticle(c, a0) (a0)
#define MaterialPassTransformParticlePositionToWorld(c, a0) MaterialPassDoubleFromParts(float3(0.0, 0.0, 0.0), (a0))
#define MaterialPassTransformParticleVectorToWorld(c, a0) (a0)
#define MaterialPassTransformParticlePositionToTranslatedWorld(c, a0)                                        \
    (((a0) - cameraPositionHigh) - cameraPositionLow)
#define MaterialPassPreviousTransformParticlePositionToTranslatedWorld(c, a0)                                \
    (((a0) - prevCameraPositionHigh) - prevCameraPositionLow)
#define MaterialPassTransformParticleVectorToTranslatedWorld(c, a0) (a0)

#define MaterialPassParticlePositionAbsolute(c)                                                              \
    MaterialPassDoubleFromParts(cameraPositionHigh, cameraPositionLow + MaterialPassParticleCenter())
#define MaterialPassPreviousParticlePositionAbsolute(c)                                                      \
    MaterialPassDoubleFromParts(prevCameraPositionHigh, prevCameraPositionLow + MaterialPassPreviousParticleCenter())
#define MaterialPassParticleRadius(c) MaterialPassParticleRadiusValue()
// (라디안, 도)다(UE BaseMaterialExpressions.ini ParticleSpriteRotation).
#define MaterialPassParticleSpriteRotation(c)                                                                \
    float2(MaterialPassParticle.rotation, degrees(MaterialPassParticle.rotation))

// 화면 위치를 물체 원점이 (0.5, 0.5)이고 원점에서 macro UV 반지름만큼 떨어진 점이 1인 UV로 바꾼다(UE
// GetParticleMacroUV·CalcMacroUVParameters). 반지름이 0이면 화면 위치 그대로(중심 0, 배율 1)다.
float2 MaterialPassParticleMacroUvOf(float4 screenPosition) {
    const float radius = MaterialPassParticleRecord.macroUvRadius;
    float4 parameters = float4(0.0, 0.0, 1.0, 1.0);
    if (radius > 0.0) {
        const float3 origin = (MaterialPassInstance.positionHigh - cameraPositionHigh) +
                              (MaterialPassInstance.actorOffset - cameraPositionLow);
        const float4 center = GpuSceneClipPosition(origin);
        const float4 right =
            GpuSceneClipPosition(origin + radius * ParticleMatrixColumn(translatedWorldToCameraView, 0u));
        const float4 up =
            GpuSceneClipPosition(origin + radius * ParticleMatrixColumn(translatedWorldToCameraView, 1u));
        const float2 ndc = center.xy / max(center.w, 0.00001);
        const float2 extent = float2(right.x / max(right.w, 0.0001), up.y / max(up.w, 0.0001)) - ndc;
        const bool valid = extent.x != 0.0 && extent.y != 0.0;
        parameters.xy = ndc;
        parameters.zw = valid ? float2(1.0, -1.0) / (valid ? extent : float2(1.0, 1.0)) : float2(1.0, 1.0);
    }

    return (screenPosition.xy / screenPosition.w - parameters.xy) * parameters.zw + float2(0.5, 0.5);
}

#define MaterialPassParticleMacroUv(c) MaterialPassParticleMacroUvOf((c).screenPosition)

// dynamic parameter index(0–3)다. 유효 mask의 bit이 꺼진 성분은 머티리얼 기본값이다(UE GetDynamicParameter).
float4 MaterialPassDynamicParameterOf(float4 fallback, uint index) {
    const float4 value = ParticleAttribute(MaterialPassParticleRecord.values,
                                           ParticleSpriteAttributeDynamicParameter + min(index, 3u), 4u,
                                           MaterialPassParticleIndex);
    const uint mask = index < 4u ? MaterialPassParticleRecord.materialParameterMask >> (index * 4u) : 0u;
    return float4((mask & 1u) != 0u ? value.x : fallback.x, (mask & 2u) != 0u ? value.y : fallback.y,
                  (mask & 4u) != 0u ? value.z : fallback.z, (mask & 8u) != 0u ? value.w : fallback.w);
}

#define MaterialPassDynamicParameter(c, a0, a1) MaterialPassDynamicParameterOf((a0), (uint)(a1))

// sprite를 입자 구로 본 불투명도다(UE GetSphericalParticleOpacity). 장면 깊이를 읽는 pass는 구 안에 들어온 불투명
// 표면에서 자르고, 그림자 깊이 pass는 구 전체의 거리를 쓰며 near 평면 fade를 하지 않는다.
float MaterialPassSphericalParticleOpacityOf(float3 translatedPosition, float2 svPosition, float viewDepth,
                                             float density) {
    const float radius = max(MaterialPassParticleRadiusValue(), 0.000001);
    const float centerDistance = length(translatedPosition - MaterialPassParticleCenter());
    const float hemisphere = sqrt(max(radius * radius - centerDistance * centerDistance, 0.0));
    float through = hemisphere * 2.0;
#if MATERIAL_SUPPLY_SCENE
    const float sceneDepth = MaterialPassSceneDepthAtUv(svPosition * invBufferSize);
    through = min(sceneDepth, viewDepth + hemisphere) - (viewDepth - hemisphere);
#endif
    const float relative = centerDistance / radius;
    float opacity = saturate(1.0 - exp2(-(density / radius) * (1.0 - relative) * through));
#if !MATERIAL_PASS_SHADOW_DEPTH
    opacity *= saturate((viewDepth - radius - nearPlane) / radius);
#endif
    return relative < 1.0 ? opacity : 0.0;
}

float MaterialPassSphericalParticleOpacityAt(MaterialInputs inputs, float density) {
    return MaterialPassSphericalParticleOpacityOf(inputs.translatedWorldPositionNoShaderOffsets, inputs.svPosition.xy,
                                                  inputs.screenPosition.w, density);
}

#define MaterialPassSphericalParticleOpacity(c, a0) MaterialPassSphericalParticleOpacityAt((c), (a0))

// 구 법선 기저 행 [T, B, N]이다(UE GetSphericalParticleNormal). x는 화면 오른쪽, y는 위에 맞춘 연속 tangent다.
float3x3 MaterialPassSphericalParticleBasis(float3 translatedPosition, float3 center) {
    const float radius = MaterialPassParticleRadiusValue();
    const float3 fromCenter = translatedPosition - center;
    const float determinant = radius * radius - dot(fromCenter, fromCenter);
    const float3 onSphere = fromCenter - ParticleMatrixColumn(translatedWorldToView, 2u) * sqrt(max(determinant, 0.0));
    const float3 normal =
        determinant > 0.0 ? ParticleSafeNormalizeOr(onSphere, float3(0.0, 0.0, 1.0)) : float3(0.0, 0.0, 1.0);
    const float3 tangent = ParticleSafeNormalize(cross(ParticleMatrixColumn(translatedWorldToView, 1u), normal));
    return float3x3(tangent, cross(normal, tangent), normal);
}
