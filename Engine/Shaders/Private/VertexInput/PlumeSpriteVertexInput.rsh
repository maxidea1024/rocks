// sprite 입자 정점 입력 타입 PlumeSprite의 소스다(Docs/Design/Renderer 53.13절 FU13a — UE
// NiagaraSpriteVertexFactory). 정적 메시 소스(StaticMeshVertexInput.rsh)와 같은 계약 함수를 준다. 정점 스트림은
// 없다: instance 하나가 입자 하나이고 SV_VertexID가 모서리다. 정점 입력 축 셰이더는 이 파일을 직접 include하지
// 않고 /Engine/Generated/VertexInput.rsh를 include한다.
//
// MeshPassCommon.rsh가 두 번 include한다: VERTEX_INPUT_DECLARE_SUPPLY를 정의한 첫 번째는 공급 기능만 정하고,
// 두 번째가 본문이다(머티리얼 문맥보다 먼저 공급 기능이 정해져야 한다).
//
// UV 채널(UE GetUV): 0 SubUV 프레임 A, 1 프레임 B, 2·3 크기 부호와 UV scale을 뺀 A·B, 나머지 0.
#if defined(VERTEX_INPUT_DECLARE_SUPPLY)
#define MATERIAL_SUPPLY_PARTICLE 1
#else
#pragma once

#if !defined(VERTEX_INPUT_POSITION_ONLY) || !defined(VERTEX_INPUT_MATERIAL_PASS)
#error "VERTEX_INPUT_POSITION_ONLY and VERTEX_INPUT_MATERIAL_PASS must be defined before the vertex input"
#endif

// sprite 모서리는 카메라와 입자 값에서 나오므로 위치 전용 pass를 쓰지 않는다(53.13절 5.1).
#if !VERTEX_INPUT_MATERIAL_PASS
#error "the PlumeSprite vertex input only supports material passes"
#endif

#include "/Engine/Private/BasePass/MaterialPassParticleSupply.rsh"
#include "/Engine/Private/Common/ViewModeIds.rsh"

// CustomizedUv 보간 float4 수와 사용자 보간 상한이다(정적 메시와 같은 출력 칸 — 21.5절).
#define SPRITE_CUSTOMIZED_UV_PAIRS ((MATERIAL_NUM_CUSTOMIZED_UVS + 1) / 2)
#define SPRITE_MAX_INTERPOLANT_VECTORS 6

#if SPRITE_CUSTOMIZED_UV_PAIRS > 4
#error "more than 8 customized UVs"
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > SPRITE_MAX_INTERPOLANT_VECTORS
#error "the material uses more vertex interpolators than the PlumeSprite vertex input can pass (see Renderer 21.5, MSR22)"
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > SPRITE_MAX_INTERPOLANT_VECTORS - VERTEX_INPUT_TRANSLUCENCY_SLOTS
#error "PerVertex translucency lighting needs the top vertex interpolator slots (see Renderer 52.12 TLV6b)"
#endif

// 이전 프레임 위치의 TEXCOORD 번호다(정적 메시와 같은 규칙 — 0은 보내지 않음).
#ifndef VERTEX_INPUT_PREVIOUS_POSITION
#define VERTEX_INPUT_PREVIOUS_POSITION 0
#endif
#if !VERTEX_INPUT_PREVIOUS_POSITION
#define SPRITE_PREVIOUS_POSITION_SLOT 0
#elif !MATERIAL_USES_WPO
#define SPRITE_PREVIOUS_POSITION_SLOT 5
#else
#define SPRITE_PREVIOUS_POSITION_SLOT 15
#endif
#if SPRITE_PREVIOUS_POSITION_SLOT == 15 && MATERIAL_MAX_INTERPOLANT_VECTORS >= SPRITE_MAX_INTERPOLANT_VECTORS
#error "the previous position uses the top vertex interpolator slot (see Renderer 53.5)"
#endif

// 쓰는 머티리얼만 생성 원문이 정의한다(구 법선·구 불투명도 — 53.13절 4.2).
#ifndef MATERIAL_SPHERICAL_PARTICLE_NORMALS
#define MATERIAL_SPHERICAL_PARTICLE_NORMALS 0
#endif
#ifndef MATERIAL_USES_SPHERICAL_PARTICLE_OPACITY
#define MATERIAL_USES_SPHERICAL_PARTICLE_OPACITY 0
#endif

static const uint SpriteVertexTexCoordCount = 4u;

// tangentToWorld0.w(pass 전용 값)의 기본값이다.
static const float VertexInputPassScalarDefault = 1.0;

struct VertexInputAttributes {
    // instance 안 정점 번호다. base vertex는 늘 0이다(D3D는 SV_VertexID에 base vertex를 더하지 않고 Vulkan은
    // 더한다).
    uint vertexId : SV_VertexID;
};

// 단계 사이 struct다(SV_Position 맨 앞, TEXCOORDn 오름차순 — 셰이더 시스템 7.2절 7항).
struct VertexInputVaryings {
    precise float4 position : SV_Position;
    float3 translatedWorldPosition : TEXCOORD0;
    // T′(w = pass 전용 값)와 N′(w = 기저 부호)다.
    float4 tangentToWorld0 : TEXCOORD1;
    float4 tangentToWorld2 : TEXCOORD2;
    // (sprite 평면 UV, 픽셀 coverage 색 배율)이다. SubUV와 입자 색은 픽셀 단계가 이 값과 입자 번호로 만든다.
    float3 spriteUv : TEXCOORD3;
    nointerpolation uint particleIndex : TEXCOORD4;
#if MATERIAL_USES_WPO
    float3 translatedWorldPositionNoOffsets : TEXCOORD5;
#endif
#if SPRITE_PREVIOUS_POSITION_SLOT == 5
    float3 previousTranslatedWorldPosition : TEXCOORD5;
#endif
#if SPRITE_CUSTOMIZED_UV_PAIRS > 0
    float4 texCoords0 : TEXCOORD6;
#endif
#if SPRITE_CUSTOMIZED_UV_PAIRS > 1
    float4 texCoords1 : TEXCOORD7;
#endif
#if SPRITE_CUSTOMIZED_UV_PAIRS > 2
    float4 texCoords2 : TEXCOORD8;
#endif
#if SPRITE_CUSTOMIZED_UV_PAIRS > 3
    float4 texCoords3 : TEXCOORD9;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 0
    float4 interpolant0 : TEXCOORD10;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 1
    float4 interpolant1 : TEXCOORD11;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 2
    float4 interpolant2 : TEXCOORD12;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 3
    float4 interpolant3 : TEXCOORD13;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 4
    float4 interpolant4 : TEXCOORD14;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 5
    float4 interpolant5 : TEXCOORD15;
#endif
#if SPRITE_PREVIOUS_POSITION_SLOT == 15
    float3 previousTranslatedWorldPosition : TEXCOORD15;
#endif
#if VERTEX_INPUT_TRANSLUCENCY_VARYINGS == 2
    // 정점 반투명 조명 볼륨 벡터다(정적 메시와 같은 자리 — Renderer 52.12절 TLV6b1).
    float3 translucencyVolumeAmbient : TEXCOORD14;
    float3 translucencyVolumeDirectional : TEXCOORD15;
#elif VERTEX_INPUT_TRANSLUCENCY_VARYINGS == 1
    float3 translucencyVolumeAmbient : TEXCOORD15;
#elif VERTEX_INPUT_TRANSLUCENCY_VARYINGS == 3
    // 정점 forward 확산 직접광(흰 확산 — Renderer 52.12절 TLV6b2)이다.
    float3 translucencyVertexDiffuse : TEXCOORD15;
#endif
};

// 정점 단계 중간값이다. 입자 값은 공급 상태(MaterialPassParticle)에 둔다.
struct VertexInputIntermediates {
    uint particleIndex;
    GpuSceneInstance instance;
    // 카메라 상대 위치(WPO 전)·이전 프레임 위치다.
    float3 translatedWorldPosition;
    float3 previousTranslatedWorldPosition;
    float3x3 tangentToWorld;
    ParticleSpriteUvs uvs;
    float coverage;
};

// 래스터할 카메라 상대 위치다(UE VertexFactoryGetRasterizedWorldPosition). 구 불투명도 머티리얼은 sprite를 구의
// 앞면으로 당긴다 — 입자와 겹친 불투명 표면이 깊이 검사로 sprite를 자르지 않게 한다. 그림자 깊이 pass는 그대로다.
float3 MaterialPassParticleRasterPosition(float3 translatedPosition) {
#if MATERIAL_USES_SPHERICAL_PARTICLE_OPACITY && !MATERIAL_PASS_SHADOW_DEPTH
    const float3 viewForward = ParticleMatrixColumn(translatedWorldToView, 2u);
    const float radius = MaterialPassParticleRadiusValue();
    const float depth = dot(translatedPosition, viewForward);
    const float safeDepth = abs(depth) < 0.0001 ? 0.0001 : depth;
    return MaterialPassIsOrthographicView() ? translatedPosition - viewForward * radius
                                            : translatedPosition * ((depth - radius) / safeDepth);
#else
    return translatedPosition;
#endif
}

VertexInputIntermediates VertexInputGetIntermediates(VertexInputAttributes input, uint instanceId) {
    VertexInputIntermediates intermediates;
    intermediates.particleIndex = ParticleSpriteIndex(instanceId);
    intermediates.instance = LoadGpuSceneInstance(ParticleSpriteGpuSceneRow());
    MaterialPassInstance = intermediates.instance;
    LoadMaterialPassParticle(intermediates.particleIndex, MATERIAL_SPHERICAL_PARTICLE_NORMALS != 0);

    const ParticleSpriteRecord record = MaterialPassParticleRecord;
    const ParticleSpriteParticle particle = MaterialPassParticle;
    // 위치가 유한하지 않은 입자는 면적 0으로 접는다.
    const float2 size = particle.finite ? particle.size : float2(0.0, 0.0);
    const float2 coverage = ParticleSpriteCoverage(record, particle.translatedPosition, abs(size));
    intermediates.coverage = coverage.x;
    intermediates.uvs = ParticleSpriteCorner(record, input.vertexId, particle.size, particle.subImage,
                                             particle.uvScale);
    const float3 cornerOffset = ParticleSpriteCornerOffset(particle.basis, size * coverage.y,
                                                           intermediates.uvs.position, particle.pivot);
    intermediates.translatedWorldPosition = particle.translatedPosition + (particle.cameraOffset + cornerOffset);
    float3 previousOffset = cornerOffset;
    if ((record.flags & ParticleSpriteFlagAccurateMotion) != 0u) {
        previousOffset = ParticleSpritePreviousCornerOffset(record, intermediates.instance, particle,
                                                            intermediates.particleIndex, input.vertexId);
    }

    intermediates.previousTranslatedWorldPosition =
        particle.previousTranslatedPosition + (particle.previousCameraOffset + previousOffset);
    intermediates.tangentToWorld = ParticleSpriteTangentToWorld(record, particle);
    return intermediates;
}

float3 VertexInputGetWorldNormal(VertexInputIntermediates intermediates) {
    return normalize(intermediates.tangentToWorld[2]);
}

// 정점 문맥 구조체를 채우고 공급 상태(정점 UV)를 둔다(21.6.1절).
MaterialVertexInputs VertexInputGetMaterialVertexInputs(VertexInputAttributes input,
                                                        VertexInputIntermediates intermediates) {
    const ParticleSpriteRecord record = MaterialPassParticleRecord;
    const float4 subUvs =
        ParticleSpriteSubUvs(record, MaterialPassParticle.subImage, intermediates.uvs.texturing);
    const float4 unflipped =
        ParticleSpriteSubUvs(record, MaterialPassParticle.subImage, intermediates.uvs.unflipped);
    const float2 texCoords[4] = {subUvs.xy, subUvs.zw, unflipped.xy, unflipped.zw};
    [unroll] for (uint channel = 0; channel < MATERIAL_MAX_TEXCOORDS; ++channel) {
        MaterialPassTexCoords[channel] =
            channel < SpriteVertexTexCoordCount ? texCoords[min(channel, 3u)] : float2(0.0, 0.0);
    }

    const GpuSceneInstance instance = intermediates.instance;
    const float3 translated = intermediates.translatedWorldPosition;
    const float3 previousTranslated = intermediates.previousTranslatedWorldPosition;
    const float3 previousActor = GpuScenePreviousActorRelative(instance);

    MaterialVertexInputs inputs = (MaterialVertexInputs)0;
    MATERIAL_PASS_FILL_VIEW_FIELDS(inputs);
    MATERIAL_PASS_FILL_PREVIOUS_VIEW_FIELDS(inputs);
    MATERIAL_PASS_FILL_PRIMITIVE_FIELDS(inputs);
    inputs.previousActorPosition = MaterialPassDoubleFromParts(instance.previousPositionHigh, previousActor);
    inputs.previousActorTranslatedPosition =
        (instance.previousPositionHigh - prevCameraPositionHigh) + (previousActor - prevCameraPositionLow);
    const float4 color = ParticleSpriteColor(record, intermediates.particleIndex, intermediates.coverage);
    MATERIAL_PASS_FILL_PARTICLE_FIELDS(inputs, color, subUvs);
    inputs.previousParticlePositionTranslated = MaterialPassPreviousParticleCenter();
    inputs.vertexColor = color;
    inputs.vertexNormal = intermediates.tangentToWorld[2];
    inputs.vertexTangent = intermediates.tangentToWorld[0];
    inputs.tangentToWorld = intermediates.tangentToWorld;
    inputs.translatedWorldPosition = translated;
    inputs.previousTranslatedWorldPosition = previousTranslated;
    inputs.worldPosition = MaterialPassDoubleFromParts(cameraPositionHigh, cameraPositionLow + translated);
    inputs.previousWorldPosition =
        MaterialPassDoubleFromParts(prevCameraPositionHigh, prevCameraPositionLow + previousTranslated);
    inputs.worldPositionNoShaderOffsets = inputs.worldPosition;
    inputs.localPosition = MaterialPassTranslatedWorldPositionToLocal(translated);
    inputs.previousLocalPosition = MaterialPassPreviousTranslatedWorldPositionToLocal(previousTranslated);
    inputs.primitivePosition = inputs.localPosition;
    inputs.previousPrimitivePosition = inputs.previousLocalPosition;
    inputs.screenPosition = GpuSceneClipPosition(MaterialPassParticleRasterPosition(translated));
    return inputs;
}

// 정점 → 픽셀 출력이다. translatedWorldPosition은 WPO를 더한 최종 위치다.
VertexInputVaryings VertexInputGetVaryings(VertexInputAttributes input, VertexInputIntermediates intermediates,
                                           MaterialVertexResult result, float3 translatedWorldPosition,
                                           float4 clipPosition) {
    const float3x3 tangentToWorld = intermediates.tangentToWorld;
    const float basisSign =
        dot(cross(tangentToWorld[0], tangentToWorld[1]), tangentToWorld[2]) < 0.0 ? -1.0 : 1.0;
    VertexInputVaryings varyings = (VertexInputVaryings)0;
    varyings.position = clipPosition;
    varyings.translatedWorldPosition = translatedWorldPosition;
    varyings.tangentToWorld0 = float4(tangentToWorld[0], VertexInputPassScalarDefault);
    varyings.tangentToWorld2 = float4(tangentToWorld[2], basisSign);
    varyings.spriteUv = float3(intermediates.uvs.texturing, intermediates.coverage);
    varyings.particleIndex = intermediates.particleIndex;
#if MATERIAL_USES_WPO
    varyings.translatedWorldPositionNoOffsets = intermediates.translatedWorldPosition;
#endif
#if SPRITE_CUSTOMIZED_UV_PAIRS > 0
    varyings.texCoords0 = float4(result.customizedUvs[0], result.customizedUvs[1]);
#endif
#if SPRITE_CUSTOMIZED_UV_PAIRS > 1
    varyings.texCoords1 = float4(result.customizedUvs[2], result.customizedUvs[3]);
#endif
#if SPRITE_CUSTOMIZED_UV_PAIRS > 2
    varyings.texCoords2 = float4(result.customizedUvs[4], result.customizedUvs[5]);
#endif
#if SPRITE_CUSTOMIZED_UV_PAIRS > 3
    varyings.texCoords3 = float4(result.customizedUvs[6], result.customizedUvs[7]);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 0
    varyings.interpolant0 = result.interpolants[0];
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 1
    varyings.interpolant1 = result.interpolants[1];
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 2
    varyings.interpolant2 = result.interpolants[2];
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 3
    varyings.interpolant3 = result.interpolants[3];
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 4
    varyings.interpolant4 = result.interpolants[4];
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 5
    varyings.interpolant5 = result.interpolants[5];
#endif
    return varyings;
}

#if SPRITE_PREVIOUS_POSITION_SLOT
void VertexInputSetPreviousPosition(inout VertexInputVaryings varyings, float3 previousTranslatedWorldPosition) {
    varyings.previousTranslatedWorldPosition = previousTranslatedWorldPosition;
}

float3 VertexInputGetPreviousPosition(VertexInputVaryings varyings) {
    return varyings.previousTranslatedWorldPosition;
}
#endif

// 그리는 물체의 GPU Scene 행이다.
uint VertexInputGetInstanceIndex(VertexInputVaryings varyings) {
    return ParticleSpriteGpuSceneRow();
}

// 래스터할 위치다(구 불투명도 머티리얼은 카메라 쪽으로 당긴다).
float3 VertexInputGetRasterPosition(VertexInputIntermediates intermediates, float3 translatedWorldPosition) {
    return MaterialPassParticleRasterPosition(translatedWorldPosition);
}

// 정점 조명을 구할 위치다. SubUV cutout은 프레임마다 정점이 옮겨 가므로 입자 중심을 쓴다(UE
// VertexFactoryGetPositionForVertexLighting).
float3 VertexInputGetVertexLightingPosition(VertexInputVaryings varyings) {
    const float4 subImageSize = MaterialPassParticleRecord.subImageSize;
    const bool animatedCutout = ParticleSpriteCutoutVertices(MaterialPassParticleRecord) != 0u &&
                                (subImageSize.x != 1.0 || subImageSize.y != 1.0);
    return animatedCutout ? MaterialPassParticle.translatedPosition : varyings.translatedWorldPosition;
}

// 픽셀 문맥 구조체를 채우고 공급 상태(인스턴스·입자·CustomizedUv)를 둔다(21.6.1절).
MaterialInputs VertexInputGetMaterialInputs(VertexInputVaryings varyings, bool isFrontFace) {
    MaterialPassInstance = LoadGpuSceneInstance(ParticleSpriteGpuSceneRow());
    LoadMaterialPassParticle(varyings.particleIndex, MATERIAL_SPHERICAL_PARTICLE_NORMALS != 0);
    [unroll] for (uint channel = 0; channel < MATERIAL_MAX_TEXCOORDS; ++channel) {
        MaterialPassTexCoords[channel] = float2(0.0, 0.0);
    }

#if SPRITE_CUSTOMIZED_UV_PAIRS > 0
    MaterialPassTexCoords[0] = varyings.texCoords0.xy;
    MaterialPassTexCoords[1] = varyings.texCoords0.zw;
#endif
#if SPRITE_CUSTOMIZED_UV_PAIRS > 1
    MaterialPassTexCoords[2] = varyings.texCoords1.xy;
    MaterialPassTexCoords[3] = varyings.texCoords1.zw;
#endif
#if SPRITE_CUSTOMIZED_UV_PAIRS > 2
    MaterialPassTexCoords[4] = varyings.texCoords2.xy;
    MaterialPassTexCoords[5] = varyings.texCoords2.zw;
#endif
#if SPRITE_CUSTOMIZED_UV_PAIRS > 3
    MaterialPassTexCoords[6] = varyings.texCoords3.xy;
    MaterialPassTexCoords[7] = varyings.texCoords3.zw;
#endif

    const float3 translated = varyings.translatedWorldPosition;
#if MATERIAL_USES_WPO
    const float3 translatedNoOffsets = varyings.translatedWorldPositionNoOffsets;
#else
    const float3 translatedNoOffsets = translated;
#endif
    const float3 raster = MaterialPassParticleRasterPosition(translated);
    const float3 tangent = varyings.tangentToWorld0.xyz;
    const float3 normal = varyings.tangentToWorld2.xyz;

    MaterialInputs inputs = (MaterialInputs)0;
    MATERIAL_PASS_FILL_VIEW_FIELDS(inputs);
    MATERIAL_PASS_FILL_PRIMITIVE_FIELDS(inputs);
    const float4 subUvs =
        ParticleSpriteSubUvs(MaterialPassParticleRecord, MaterialPassParticle.subImage, varyings.spriteUv.xy);
    const float4 color =
        ParticleSpriteColor(MaterialPassParticleRecord, varyings.particleIndex, varyings.spriteUv.z);
    MATERIAL_PASS_FILL_PARTICLE_FIELDS(inputs, color, subUvs);
    inputs.svPosition = varyings.position;
    // UE는 래스터 위치에서 되구한 값을 쓴다(구 불투명도가 이 깊이를 읽는다).
    inputs.screenPosition = GpuSceneClipPosition(raster);
    const float3 viewForward =
        float3(translatedWorldToView[0].z, translatedWorldToView[1].z, translatedWorldToView[2].z);
    inputs.cameraVector = MaterialPassIsOrthographicView() ? -viewForward : normalize(-translated);
    // 양면 부호와 UnMirrored는 1이고 정점 색은 흰색이다(UE sprite의 색은 ParticleColor로만 읽는다).
    inputs.twoSidedSign = 1.0;
    inputs.unMirrored = 1.0;
    inputs.vertexColor = float4(1.0, 1.0, 1.0, 1.0);
#if MATERIAL_SPHERICAL_PARTICLE_NORMALS
    // 중심도 WPO만큼 옮긴다(UE DisplacedParticleCenterForNormal).
    inputs.tangentToWorld = MaterialPassSphericalParticleBasis(
        raster, MaterialPassParticleCenter() + (translated - translatedNoOffsets));
#else
    inputs.tangentToWorld = float3x3(tangent, cross(normal, tangent) * varyings.tangentToWorld2.w, normal);
#endif
    inputs.vertexNormal = inputs.tangentToWorld[2];
    inputs.vertexTangent = inputs.tangentToWorld[0];
    inputs.translatedWorldPosition = translated;
    inputs.worldPosition = MaterialPassDoubleFromParts(cameraPositionHigh, cameraPositionLow + translated);
    inputs.translatedWorldPositionNoShaderOffsets = translatedNoOffsets;
    inputs.worldPositionNoShaderOffsets =
        MaterialPassDoubleFromParts(cameraPositionHigh, cameraPositionLow + translatedNoOffsets);
    inputs.localPosition = MaterialPassTranslatedWorldPositionToLocal(translated);
    inputs.localPositionNoShaderOffsets = MaterialPassTranslatedWorldPositionToLocal(translatedNoOffsets);
    inputs.primitivePosition = inputs.localPosition;
    inputs.primitivePositionNoShaderOffsets = inputs.localPositionNoShaderOffsets;
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 0
    inputs.interpolants[0] = varyings.interpolant0;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 1
    inputs.interpolants[1] = varyings.interpolant1;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 2
    inputs.interpolants[2] = varyings.interpolant2;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 3
    inputs.interpolants[3] = varyings.interpolant3;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 4
    inputs.interpolants[4] = varyings.interpolant4;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 5
    inputs.interpolants[5] = varyings.interpolant5;
#endif
    return inputs;
}

// 픽셀 노멀과 반사 벡터를 채운다(정적 메시와 같다 — 21.9절 호출 계약, 42.5b절 보기 모드).
void VertexInputFinishMaterialInputs(inout MaterialInputs inputs) {
    inputs.pixelNormal = EvaluateMaterialNormal(inputs);
    if (viewMode == ViewModeLightingOnly || viewMode == ViewModeReflections) {
        inputs.pixelNormal = normalize(inputs.tangentToWorld[2]) * inputs.twoSidedSign;
    }

    inputs.reflectionVector =
        -inputs.cameraVector + inputs.pixelNormal * dot(inputs.pixelNormal, inputs.cameraVector) * 2.0;
}

#endif
