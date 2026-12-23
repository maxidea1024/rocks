// sprite 입자의 묶음 레코드·기저·모서리 계산이다(Docs/Design/Renderer 53.13절 FU13a, 엔진 셰이더 A36 — UE
// NiagaraSpriteVertexFactory.ush의 GetTangents·CalcTangentBasis·ComputeBillboardUVs·
// GetVertexFactoryIntermediates를 옮겼다). 정점 입력 PlumeSprite와 입자 문맥 공급이 함께 쓴다. 머티리얼
// 소스를 include하지 않는다.
//
// 그림자 view의 축은 UE와 같다: 카메라 위치와 roll을 뺀 카메라 축(translatedWorldToCameraView)은 주 view,
// translatedWorldToView의 앞 방향은 그림자 view다(HackOverrideViewMatrixForShadows).
#pragma once

#include "/Engine/Private/Particles/ParticleSpriteMath.rsh"
#include "/Engine/Private/Particles/ParticleValues.rsh"

struct ParticleSpriteRecord {
    ParticleValueRange values;
    uint flags;
    // dynamic parameter 성분마다 bit 하나(번호 × 4 + 성분)다(UE MaterialParamValidMask).
    uint materialParameterMask;
    uint cutoutStart;
    uint gpuSceneRow;
    float3 originHigh;
    float3 originLow;
    float deltaSeconds;
    float macroUvRadius;
    float4 subImageSize;
    float facingInverseRange;
    float facingScaledMinimum;
    float rotationScale;
    float rotationBias;
    float4 coverageBlend;
    float3 normalCenterHigh;
    float3 normalCenterLow;
    float3 normalAxis;
};

ParticleSpriteRecord LoadParticleSpriteRecord() {
    ParticleSpriteRecord record;
    record.values = LoadParticleValueRange();
    const uint4 header = ParticleRecordLoad(ParticleSpriteRecordHeaderUint4);
    record.flags = header.x;
    record.materialParameterMask = header.y;
    record.cutoutStart = header.z;
    record.gpuSceneRow = header.w;
    const float4 originHigh = asfloat(ParticleRecordLoad(ParticleSpriteRecordOriginHighUint4));
    record.originHigh = originHigh.xyz;
    record.deltaSeconds = originHigh.w;
    const float4 originLow = asfloat(ParticleRecordLoad(ParticleSpriteRecordOriginLowUint4));
    record.originLow = originLow.xyz;
    record.macroUvRadius = originLow.w;
    record.subImageSize = asfloat(ParticleRecordLoad(ParticleSpriteRecordSubImageUint4));
    const float4 facing = asfloat(ParticleRecordLoad(ParticleSpriteRecordFacingUint4));
    record.facingInverseRange = facing.x;
    record.facingScaledMinimum = facing.y;
    record.rotationScale = facing.z;
    record.rotationBias = facing.w;
    record.coverageBlend = asfloat(ParticleRecordLoad(ParticleSpriteRecordCoverageUint4));
    record.normalCenterHigh = asfloat(ParticleRecordLoad(ParticleSpriteRecordNormalCenterHighUint4)).xyz;
    record.normalCenterLow = asfloat(ParticleRecordLoad(ParticleSpriteRecordNormalCenterLowUint4)).xyz;
    record.normalAxis = asfloat(ParticleRecordLoad(ParticleSpriteRecordNormalAxisUint4)).xyz;
    return record;
}

// 그리기의 GPU Scene 행이다(픽셀 단계는 이 값만 필요할 때 레코드 전체를 읽지 않는다).
uint ParticleSpriteGpuSceneRow() {
    return ParticleRecordLoad(ParticleSpriteRecordHeaderUint4).w;
}

// 그리기 안 instance 번호의 입자 번호다(정렬·컬링 색인이 있으면 particleData 안 색인 목록에서 읽는다).
// instanceListOffset은 그 목록의 첫 dword 번호다.
uint ParticleSpriteIndex(uint instanceId) {
    uint particleIndex = instanceId;
    [branch]
    if ((MeshDraw.drawFlags & MESH_DRAW_FLAG_PARTICLE_IDENTITY) == 0u) {
        particleIndex = ParticleDataWord(MeshDraw.instanceListOffset + instanceId);
    }

    return particleIndex;
}

uint ParticleSpriteAlignment(ParticleSpriteRecord record) {
    return (record.flags >> ParticleSpriteAlignmentShift) & ParticleSpriteAlignmentMask;
}

uint ParticleSpriteFacing(ParticleSpriteRecord record) {
    return (record.flags >> ParticleSpriteFacingShift) & ParticleSpriteFacingMask;
}

uint ParticleSpriteNormals(ParticleSpriteRecord record) {
    return (record.flags >> ParticleSpriteNormalsShift) & ParticleSpriteNormalsMask;
}

uint ParticleSpriteCutoutVertices(ParticleSpriteRecord record) {
    return (record.flags >> ParticleSpriteCutoutShift) & ParticleSpriteCutoutMask;
}

// 유한한 위치인가다(exponent bit으로 본다 — 최적화가 isfinite를 지우지 않게).
bool ParticlePositionIsFinite(float3 position) {
    const uint3 exponents = asuint(position) & 0x7F800000u;
    return exponents.x != 0x7F800000u && exponents.y != 0x7F800000u && exponents.z != 0x7F800000u;
}

// ---- 공간 바꾸기 ----

bool ParticleSpriteIsLocal(ParticleSpriteRecord record) {
    return (record.flags & ParticleSpriteFlagLocalSpace) != 0u;
}

// 시뮬레이션 위치의 카메라 상대 위치다(UE SimToWorldPos + PreViewTranslation).
float3 ParticleTranslatedWorldPosition(ParticleSpriteRecord record, GpuSceneInstance instance, float3 position) {
    precise const float3 world =
        (record.originHigh - cameraPositionHigh) + ((record.originLow - cameraPositionLow) + position);
    const float3 local = GpuSceneTranslatedWorldPosition(instance, position);
    return ParticleSpriteIsLocal(record) ? local : world;
}

float3 ParticlePreviousTranslatedWorldPosition(ParticleSpriteRecord record, GpuSceneInstance instance,
                                               float3 position) {
    precise const float3 world =
        (record.originHigh - prevCameraPositionHigh) + ((record.originLow - prevCameraPositionLow) + position);
    const float3 local = GpuScenePreviousTranslatedWorldPosition(instance, position);
    return ParticleSpriteIsLocal(record) ? local : world;
}

// 시뮬레이션 벡터의 월드 벡터다(local 공간이면 scale을 뺀 회전만 — UE SimToWorldVec·LocalToWorldVec).
float3 ParticleVectorToWorld(ParticleSpriteRecord record, float3x3 localToWorld, float3 value) {
    const float3 rotated = value.x * ParticleSafeNormalize(localToWorld[0]) +
                           value.y * ParticleSafeNormalize(localToWorld[1]) +
                           value.z * ParticleSafeNormalize(localToWorld[2]);
    return ParticleSpriteIsLocal(record) ? rotated : value;
}

// ---- 기저 ----

float3 ParticleMatrixColumn(float4x4 value, uint column) {
    return float3(value[0][column], value[1][column], value[2][column]);
}

// sprite의 오른쪽·위(UV +v) 축이다(UE GetTangents). translatedPosition은 입자 중심의 카메라 상대 위치이고
// 카메라는 원점이다. 이전 프레임도 현재 view의 축을 쓴다(UE와 같다).
ParticleSpriteBasis ParticleSpriteTangents(ParticleSpriteRecord record, float3 translatedPosition, float rotation,
                                           float3 customFacing, float3 customAlignment, float3 direction) {
    // XR이 없는 view에서는 두 행렬의 축이 같다. UE는 bRemoveHMDRollInVR가 꺼져 있으면 roll을 뺀 축을
    // 쓴다(NiagaraRendererSprites.cpp:551). 그 동작을 그대로 옮겼다.
    const bool viewAxes = (record.flags & ParticleSpriteFlagRemoveHmdRoll) != 0u;
    ParticleSpriteViewAxes view;
    view.right = viewAxes ? ParticleMatrixColumn(translatedWorldToView, 0u)
                          : ParticleMatrixColumn(translatedWorldToCameraView, 0u);
    view.up = viewAxes ? ParticleMatrixColumn(translatedWorldToView, 1u)
                       : ParticleMatrixColumn(translatedWorldToCameraView, 1u);
    view.planeFacing = -ParticleMatrixColumn(translatedWorldToView, 2u);
    ParticleSpriteOrientation sprite;
    sprite.alignment = ParticleSpriteAlignment(record);
    sprite.facing = ParticleSpriteFacing(record);
    sprite.translatedPosition = translatedPosition;
    sprite.customFacing = customFacing;
    sprite.customAlignment = customAlignment;
    sprite.direction = direction;
    sprite.rotation = rotation;
    sprite.distanceBlend = float2(record.facingInverseRange, record.facingScaledMinimum);
    return ParticleSpriteAxes(view, sprite);
}

// ---- 입자 하나의 값 ----

struct ParticleSpriteParticle {
    // 시뮬레이션 공간 위치와 그것이 유한한가다.
    float3 position;
    bool finite;
    // 입자 중심의 카메라 상대 위치(camera offset 전)와 이전 프레임의 값이다.
    float3 translatedPosition;
    float3 previousTranslatedPosition;
    float3 cameraOffset;
    float3 previousCameraOffset;
    // 월드 속도 cm/s다.
    float3 velocity;
    // 속성 그대로의 크기(음수는 UV를 뒤집는다)다.
    float2 size;
    float2 uvScale;
    float2 pivot;
    float subImage;
    // 라디안이다(배율·bias 뒤).
    float rotation;
    float3 customAlignment;
    ParticleSpriteBasis basis;
};

float ParticleSpriteRotationOf(ParticleSpriteRecord record, uint attribute, uint particleIndex) {
    const float degrees = ParticleAttribute(record.values, attribute, 1u, particleIndex).x;
    return radians(degrees) * record.rotationScale + record.rotationBias;
}

ParticleSpriteParticle LoadParticleSprite(ParticleSpriteRecord record, GpuSceneInstance instance, uint particleIndex) {
    const ParticleValueRange values = record.values;
    const float3x3 localToWorld = GpuSceneLocalToWorldLinear(instance);
    ParticleSpriteParticle particle;
    const float3 position = ParticleAttribute(values, ParticleSpriteAttributePosition, 3u, particleIndex).xyz;
    particle.finite = ParticlePositionIsFinite(position);
    particle.position = particle.finite ? position : float3(0.0, 0.0, 0.0);
    particle.translatedPosition = ParticleTranslatedWorldPosition(record, instance, particle.position);
    particle.velocity = ParticleVectorToWorld(
        record, localToWorld, ParticleAttribute(values, ParticleSpriteAttributeVelocity, 3u, particleIndex).xyz);
    particle.size = ParticleAttribute(values, ParticleSpriteAttributeSize, 2u, particleIndex).xy;
    particle.uvScale = ParticleAttribute(values, ParticleSpriteAttributeUvScale, 2u, particleIndex).xy;
    particle.pivot = ParticleAttribute(values, ParticleSpriteAttributePivot, 2u, particleIndex).xy;
    particle.subImage = ParticleAttribute(values, ParticleSpriteAttributeSubImage, 1u, particleIndex).x;
    particle.rotation = ParticleSpriteRotationOf(record, ParticleSpriteAttributeRotation, particleIndex);
    const float3 customFacing = ParticleSafeNormalize(ParticleVectorToWorld(
        record, localToWorld, ParticleAttribute(values, ParticleSpriteAttributeFacing, 3u, particleIndex).xyz));
    particle.customAlignment = ParticleSafeNormalize(ParticleVectorToWorld(
        record, localToWorld, ParticleAttribute(values, ParticleSpriteAttributeAlignment, 3u, particleIndex).xyz));
    particle.cameraOffset = ParticleSafeNormalize(-particle.translatedPosition) *
                            ParticleAttribute(values, ParticleSpriteAttributeCameraOffset, 1u, particleIndex).x;
    particle.basis = ParticleSpriteTangents(record, particle.translatedPosition, particle.rotation, customFacing,
                                            particle.customAlignment,
                                            ParticleSafeNormalizeOr(particle.velocity, float3(0.0, 0.0, 1.0)));

    // 정밀이 아니면 이전 위치는 현재 위치에서 속도만큼 되돌린 월드 위치다(UE DeltaSeconds 근사).
    const float3 currentWorld = (cameraPositionHigh - prevCameraPositionHigh) +
                                ((cameraPositionLow - prevCameraPositionLow) + particle.translatedPosition);
    particle.previousTranslatedPosition = currentWorld - particle.velocity * record.deltaSeconds;
    particle.previousCameraOffset = particle.cameraOffset;
    if ((record.flags & ParticleSpriteFlagAccurateMotion) != 0u) {
        const float3 previousPosition =
            ParticleAttribute(values, ParticleSpriteAttributePreviousPosition, 3u, particleIndex).xyz;
        const bool previousFinite = ParticlePositionIsFinite(previousPosition);
        particle.previousTranslatedPosition = ParticlePreviousTranslatedWorldPosition(
            record, instance, previousFinite ? previousPosition : particle.position);
        particle.previousCameraOffset =
            ParticleSafeNormalize(-particle.previousTranslatedPosition) *
            ParticleAttribute(values, ParticleSpriteAttributePreviousCameraOffset, 1u, particleIndex).x;
    }

    return particle;
}

// 입자 색과 픽셀 coverage다. sprite가 화면에서 1픽셀(2 × 2 안)보다 작으면 크기 배율(y)을 키우고 색 배율(x)을
// 줄인다(UE PixelCoverageEnabled — 원근 view만).
float2 ParticleSpriteCoverage(ParticleSpriteRecord record, float3 translatedPosition, float2 size) {
    float2 result = float2(1.0, 1.0);
    if ((record.flags & ParticleSpriteFlagPixelCoverage) != 0u && viewToClip._44 < 1.0) {
        const float3 viewForward = ParticleMatrixColumn(translatedWorldToView, 2u);
        const float depth = dot(translatedPosition, viewForward);
        const float halfSize = max(max(size.x, size.y) * 0.5, 0.000001);
        const float pixelSize = max(invRenderSize.x * tanAndInvTanHalfFov.x * depth * 2.0, halfSize);
        const float coverage = saturate(halfSize * 2.0 / pixelSize);
        result = float2(coverage * coverage, pixelSize / halfSize);
    }

    return result;
}

float4 ParticleSpriteColor(ParticleSpriteRecord record, uint particleIndex, float coverage) {
    const float4 color = ParticleAttribute(record.values, ParticleSpriteAttributeColor, 4u, particleIndex);
    return color * coverage * record.coverageBlend + color * (1.0 - record.coverageBlend);
}

// ---- 모서리 ----

struct ParticleSpriteUvs {
    // sprite 평면 위 위치(0–1)다.
    float2 position;
    // 크기 부호와 UV scale을 적용한 UV와 적용하지 않은 UV다.
    float2 texturing;
    float2 unflipped;
};

// 정점 번호의 모서리다(UE ComputeBillboardUVs). 정점 0–3은 (0,0)·(0,1)·(1,1)·(1,0)이고 cutout이면 SubUV
// 프레임의 cutout 정점이다.
ParticleSpriteUvs ParticleSpriteCorner(ParticleSpriteRecord record, uint vertexId, float2 size, float subImage,
                                       float2 uvScale) {
    const uint cutoutVertices = ParticleSpriteCutoutVertices(record);
    const float2 sizeSign = ParticleNonZeroSign(size);
    const float2 quad = ParticleQuadCorner(vertexId);
    ParticleSpriteUvs uvs;
    uvs.position = quad;
    uvs.unflipped = quad;
    if (cutoutVertices != 0u) {
        const uint frame = ParticleSubImageFrame(record.subImageSize, subImage);
        const float2 flip = sizeSign * ParticleNonZeroSign(uvScale);
        const uint cutoutVertex = ParticleCutoutVertex(vertexId, cutoutVertices, flip);
        const uint first = record.cutoutStart + (frame * cutoutVertices + cutoutVertex) * 2u;
        const float2 shape = float2(asfloat(ParticleDataWord(first)), asfloat(ParticleDataWord(first + 1u)));
        uvs.unflipped = shape;
        uvs.position = ParticleFlipShape(shape, flip);
    }

    uvs.texturing = ParticleTexturingUv(uvs.position, uvScale, sizeSign);
    return uvs;
}

float4 ParticleSpriteSubUvs(ParticleSpriteRecord record, float subImage, float2 uv) {
    return ParticleSubUvs(record.subImageSize, subImage, uv);
}

float ParticleSpriteSubUvLerp(ParticleSpriteRecord record, float subImage) {
    return (record.flags & ParticleSpriteFlagSubImageBlend) != 0u ? frac(subImage) : 0.0;
}

// 정밀 이전 위치의 모서리 이동이다. SubUV 프레임은 현재 값을 쓴다(프레임마다 cutout 정점이 대응하지 않는다).
// pivot은 이전 값이다(UE는 읽고도 현재 pivot을 쓴다 — 차이 FUD33).
float3 ParticleSpritePreviousCornerOffset(ParticleSpriteRecord record, GpuSceneInstance instance,
                                          ParticleSpriteParticle particle, uint particleIndex, uint vertexId) {
    const ParticleValueRange values = record.values;
    const float3x3 localToWorld = GpuScenePreviousLocalToWorldLinear(instance);
    const float3 velocity = ParticleVectorToWorld(
        record, localToWorld,
        ParticleAttribute(values, ParticleSpriteAttributePreviousVelocity, 3u, particleIndex).xyz);
    const float2 size = ParticleAttribute(values, ParticleSpriteAttributePreviousSize, 2u, particleIndex).xy;
    const float2 pivot = ParticleAttribute(values, ParticleSpriteAttributePreviousPivot, 2u, particleIndex).xy;
    const float3 facing = ParticleSafeNormalize(ParticleVectorToWorld(
        record, localToWorld,
        ParticleAttribute(values, ParticleSpriteAttributePreviousFacing, 3u, particleIndex).xyz));
    const float3 alignment = ParticleSafeNormalize(ParticleVectorToWorld(
        record, localToWorld,
        ParticleAttribute(values, ParticleSpriteAttributePreviousAlignment, 3u, particleIndex).xyz));
    const float rotation =
        ParticleSpriteRotationOf(record, ParticleSpriteAttributePreviousRotation, particleIndex);
    const ParticleSpriteBasis basis =
        ParticleSpriteTangents(record, particle.previousTranslatedPosition, rotation, facing, alignment,
                               ParticleSafeNormalizeOr(velocity, float3(0.0, 0.0, 1.0)));
    const ParticleSpriteUvs uvs =
        ParticleSpriteCorner(record, vertexId, size, particle.subImage, particle.uvScale);
    return ParticleSpriteCornerOffset(basis, size, uvs.position, pivot);
}

// tangent 기저 행 [T, B, N]이다(UE CalcTangentBasis). 구·원통 법선은 입자 중심에서 정한다.
float3x3 ParticleSpriteTangentToWorld(ParticleSpriteRecord record, ParticleSpriteParticle particle) {
    const float2 uvSign = ParticleNonZeroSign(particle.uvScale);
    const float3 tangent = particle.basis.right * uvSign.x;
    const float3 bitangent = particle.basis.up * uvSign.y;
    const uint mode = ParticleSpriteNormals(record);
    float3 normal = ParticleSafeNormalize(cross(tangent, bitangent)) * (uvSign.x != uvSign.y ? -1.0 : 1.0);
    if (mode != ParticleSpriteNormalsCameraFacing) {
        const float3 center = (record.normalCenterHigh - cameraPositionHigh) +
                              (record.normalCenterLow - cameraPositionLow);
        const float3 fromCenter = particle.translatedPosition - center;
        const float3 fromAxis = fromCenter - record.normalAxis * dot(record.normalAxis, fromCenter);
        normal = ParticleSafeNormalizeOr(mode == ParticleSpriteNormalsSpherical ? fromCenter : fromAxis, normal);
    }

    return float3x3(tangent, bitangent, normal);
}
