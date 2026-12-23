// ribbon 입자의 묶음 레코드와 리본 위 점 읽기다(Docs/Design/Renderer 53.13b절 FU13b, 엔진 셰이더 A36 — UE
// NiagaraRibbonVertexFactory.ush의 GetInterpVtxAndRibbonDataData·GetRibbonPositionIntermediates를 옮겼다). 정점 입력
// PlumeRibbon과 입자 문맥 공급이 함께 쓴다. 머티리얼 소스를 include하지 않는다.
//
// 순 번호는 순서 표(머리 → 꼬리)의 번호이고, 구간 s는 순 번호 s와 s + 1을 잇는다.
#pragma once

#include "/Engine/Private/Particles/ParticleRibbonMath.rsh"
#include "/Engine/Private/Particles/ParticleSpace.rsh"
#include "/Engine/Private/Particles/ParticleValues.rsh"

struct ParticleRibbonRecord {
    ParticleValueRange values;
    uint flags;
    // dynamic parameter 성분마다 bit 하나(번호 × 4 + 성분)다(UE MaterialParamValidMask).
    uint materialParameterMask;
    ParticleSpace space;
    float deltaSeconds;
    // 표의 시작 dword다: 순서, 접선·거리, 리본 번호, 리본.
    uint4 tables;
    // (단면 정점 시작, 단면 사각형 시작, 사각형 수, 대각선을 바꾸는 첫 사각형)이다.
    uint4 slice;
    // (UV0 V 배율, offset, UV1 V 배율, offset)이다.
    float4 vScaleOffset;
};

ParticleRibbonRecord LoadParticleRibbonRecord() {
    ParticleRibbonRecord record;
    record.values = LoadParticleValueRange();
    const uint4 header = ParticleRecordLoad(ParticleSpriteRecordHeaderUint4);
    record.flags = header.x;
    record.materialParameterMask = header.y;
    const float4 originHigh = asfloat(ParticleRecordLoad(ParticleSpriteRecordOriginHighUint4));
    record.space.local = (header.x & ParticleSpriteFlagLocalSpace) != 0u;
    record.space.originHigh = originHigh.xyz;
    record.deltaSeconds = originHigh.w;
    record.space.originLow = asfloat(ParticleRecordLoad(ParticleSpriteRecordOriginLowUint4)).xyz;
    record.tables = ParticleRecordLoad(ParticleRibbonRecordTablesUint4);
    record.slice = ParticleRecordLoad(ParticleRibbonRecordSliceUint4);
    record.vScaleOffset = asfloat(ParticleRecordLoad(ParticleRibbonRecordVUint4));
    return record;
}

bool ParticleRibbonHas(uint attribute) {
    const uint4 offsets = ParticleRecordLoad(ParticleRibbonRecordOffsetsUint4 + (attribute >> 2));
    return offsets[attribute & 3u] != ParticleNoAttributeOffset;
}

// ---- 리본 위 점 ----

// 순 번호 둘과 그 사이 비율이다.
struct ParticleRibbonPoint {
    uint2 order;
    uint2 particles;
    float alpha;
    uint ribbonInfo;
};

ParticleRibbonPoint LoadParticleRibbonPoint(ParticleRibbonRecord record, uint order, float alpha) {
    ParticleRibbonPoint result;
    const bool single = record.tables.z == ParticleRibbonNoTable;
    const uint ribbonWord = ParticleDataWord(single ? 0u : record.tables.z + order);
    result.ribbonInfo = record.tables.w + (single ? 0u : ribbonWord) * ParticleRibbonInfoWords;
    const uint lastOrder = ParticleDataWord(result.ribbonInfo + 7u);
    result.order = uint2(order, min(order + 1u, lastOrder));
    result.particles = uint2(ParticleDataWord(record.tables.x + result.order.x),
                             ParticleDataWord(record.tables.x + result.order.y));
    result.alpha = alpha;
    return result;
}

// 그 점에서 선형 보간한 속성이다. attribute와 componentCount는 상수로 부른다.
float4 ParticleRibbonValue(ParticleRibbonRecord record, uint attribute, uint componentCount,
                           ParticleRibbonPoint ribbonPoint) {
    const float4 value0 = ParticleValue(record.values, ParticleRibbonRecordOffsetsUint4,
                                        ParticleRibbonRecordDefaultsUint4, attribute, componentCount,
                                        ribbonPoint.particles.x);
    const float4 value1 = ParticleValue(record.values, ParticleRibbonRecordOffsetsUint4,
                                        ParticleRibbonRecordDefaultsUint4, attribute, componentCount,
                                        ribbonPoint.particles.y);
    return lerp(value0, value1, ribbonPoint.alpha);
}

float4 ParticleRibbonTangentAndDistance(ParticleRibbonRecord record, uint order) {
    const uint first = record.tables.y + order * ParticleRibbonTangentWords;
    return asfloat(uint4(ParticleDataWord(first), ParticleDataWord(first + 1u), ParticleDataWord(first + 2u),
                         ParticleDataWord(first + 3u)));
}

// 속성 position의 중심선 위치(시뮬레이션 공간)와 그 점의 접선·거리다.
struct ParticleRibbonCenter {
    float3 position;
    float3 tangent;
    float ribbonDistance;
};

ParticleRibbonCenter ParticleRibbonCenterOf(ParticleRibbonRecord record, ParticleRibbonPoint ribbonPoint,
                                            uint attribute) {
    const float3 point0 = ParticleValue(record.values, ParticleRibbonRecordOffsetsUint4,
                                        ParticleRibbonRecordDefaultsUint4, attribute, 3u,
                                        ribbonPoint.particles.x).xyz;
    const float3 point1 = ParticleValue(record.values, ParticleRibbonRecordOffsetsUint4,
                                        ParticleRibbonRecordDefaultsUint4, attribute, 3u,
                                        ribbonPoint.particles.y).xyz;
    const float4 tangent0 = ParticleRibbonTangentAndDistance(record, ribbonPoint.order.x);
    const float4 tangent1 = ParticleRibbonTangentAndDistance(record, ribbonPoint.order.y);
    ParticleRibbonCenter result;
    result.position = ParticleRibbonCubic(point0, tangent0.xyz, point1, tangent1.xyz, ribbonPoint.alpha,
                                          tangent1.w - tangent0.w);
    const float4 blended = lerp(tangent0, tangent1, ribbonPoint.alpha);
    result.tangent = blended.xyz;
    result.ribbonDistance = blended.w;
    return result;
}

// ---- 리본 위 점의 월드 값 ----

struct ParticleRibbonFrame {
    // 중심선의 카메라 상대 위치와 카메라 방향(단위)이다.
    float3 translatedPosition;
    float3 toCamera;
    ParticleRibbonBasis basis;
    float width;
    float ribbonDistance;
};

uint ParticleRibbonFacing(ParticleRibbonRecord record) {
    return (record.flags >> ParticleRibbonFacingShift) & ParticleRibbonFacingMask;
}

// 축을 만든다. facing 속성이 없으면 카메라를 본다(UE와 같다).
ParticleRibbonBasis ParticleRibbonBasisOf(ParticleRibbonRecord record, float3x3 localToWorld, float3 toCamera,
                                          float3 tangent, bool hasFacing, float3 facing, float twist) {
    const uint mode = ParticleRibbonFacing(record);
    const float3 custom = ParticleSafeNormalizeOr(ParticleVectorToWorld(record.space, localToWorld, facing),
                                                  float3(0.0, 0.0, 0.0));
    const float3 direction = ParticleSafeNormalizeOr(ParticleVectorToWorld(record.space, localToWorld, tangent),
                                                     float3(0.0, 0.0, 0.0));
    const bool useCustom = hasFacing && mode != ParticleRibbonFacingScreen;
    return ParticleRibbonAxes(mode, useCustom ? custom : toCamera, direction, twist);
}

ParticleRibbonFrame LoadParticleRibbonFrame(ParticleRibbonRecord record, GpuSceneInstance instance,
                                            ParticleRibbonPoint ribbonPoint) {
    const ParticleRibbonCenter center =
        ParticleRibbonCenterOf(record, ribbonPoint, ParticleRibbonAttributePosition);
    ParticleRibbonFrame frame;
    frame.translatedPosition = ParticleTranslatedWorldPosition(record.space, instance, center.position);
    frame.toCamera = ParticleSafeNormalizeOr(-frame.translatedPosition, float3(0.0, 0.0, 0.0));
    frame.basis = ParticleRibbonBasisOf(
        record, GpuSceneLocalToWorldLinear(instance), frame.toCamera, center.tangent,
        ParticleRibbonHas(ParticleRibbonAttributeFacing),
        ParticleRibbonValue(record, ParticleRibbonAttributeFacing, 3u, ribbonPoint).xyz,
        ParticleRibbonValue(record, ParticleRibbonAttributeTwist, 1u, ribbonPoint).x);
    frame.width = ParticleRibbonValue(record, ParticleRibbonAttributeWidth, 1u, ribbonPoint).x;
    frame.ribbonDistance = center.ribbonDistance;
    return frame;
}

// 이전 프레임의 값이다(translatedPosition은 이전 카메라 기준). 접선·거리·순서는 현재 프레임 것을 쓰고, 카메라를 보는
// 방향도 현재 카메라로 정한다(UE와 같은 한계).
ParticleRibbonFrame LoadPreviousParticleRibbonFrame(ParticleRibbonRecord record, GpuSceneInstance instance,
                                                    ParticleRibbonPoint ribbonPoint) {
    const ParticleRibbonCenter center =
        ParticleRibbonCenterOf(record, ribbonPoint, ParticleRibbonAttributePreviousPosition);
    ParticleRibbonFrame frame;
    frame.translatedPosition = ParticlePreviousTranslatedWorldPosition(record.space, instance, center.position);
    const float3 fromCurrentCamera = (prevCameraPositionHigh - cameraPositionHigh) +
                                     ((prevCameraPositionLow - cameraPositionLow) + frame.translatedPosition);
    frame.toCamera = ParticleSafeNormalizeOr(-fromCurrentCamera, float3(0.0, 0.0, 0.0));
    frame.basis = ParticleRibbonBasisOf(
        record, GpuScenePreviousLocalToWorldLinear(instance), frame.toCamera, center.tangent,
        ParticleRibbonHas(ParticleRibbonAttributePreviousFacing),
        ParticleRibbonValue(record, ParticleRibbonAttributePreviousFacing, 3u, ribbonPoint).xyz,
        ParticleRibbonValue(record, ParticleRibbonAttributePreviousTwist, 1u, ribbonPoint).x);
    frame.width = ParticleRibbonValue(record, ParticleRibbonAttributePreviousWidth, 1u, ribbonPoint).x;
    frame.ribbonDistance = center.ribbonDistance;
    return frame;
}

// 월드 속도 cm/s다.
float3 ParticleRibbonVelocity(ParticleRibbonRecord record, GpuSceneInstance instance,
                              ParticleRibbonPoint ribbonPoint) {
    return ParticleVectorToWorld(record.space, GpuSceneLocalToWorldLinear(instance),
                                 ParticleRibbonValue(record, ParticleRibbonAttributeVelocity, 3u, ribbonPoint).xyz);
}

// ---- 단면과 UV ----

struct ParticleRibbonSliceVertex {
    float2 position;
    float2 normal;
    float textureV;
};

ParticleRibbonSliceVertex LoadParticleRibbonSliceVertex(ParticleRibbonRecord record, ParticleRibbonCorner corner) {
    const uint pair = ParticleDataWord(record.slice.y + corner.slicePair);
    const uint index = corner.sliceSide != 0u ? pair >> 16 : pair & 0xFFFFu;
    const uint first = record.slice.x + index * ParticleRibbonSliceVertexWords;
    ParticleRibbonSliceVertex result;
    result.position = asfloat(uint2(ParticleDataWord(first), ParticleDataWord(first + 1u)));
    result.normal = asfloat(uint2(ParticleDataWord(first + 2u), ParticleDataWord(first + 3u)));
    result.textureV = asfloat(ParticleDataWord(first + 4u));
    return result;
}

// 분포 값의 재료다: (리본 시작부터 센 구간 수, 리본 시작부터의 거리, DistanceFromStart 속성).
float3 ParticleRibbonUSources(ParticleRibbonRecord record, ParticleRibbonPoint ribbonPoint, float ribbonDistance) {
    const uint firstOrder = ParticleDataWord(ribbonPoint.ribbonInfo + 6u);
    return float3(float(ribbonPoint.order.x - firstOrder) + ribbonPoint.alpha, ribbonDistance,
                  ParticleRibbonValue(record, ParticleRibbonAttributeDistanceFromStart, 1u, ribbonPoint).x);
}

// 채널 하나의 UV다. infoWord는 리본 정보에서 그 채널의 첫 dword(배율·offset·분포)다.
float2 ParticleRibbonUv(uint infoWord, uint mode, float3 sources, bool hasU, float overrideU, float2 rangeV,
                        float textureV, float2 vScaleOffset) {
    const float3 u = asfloat(uint3(ParticleDataWord(infoWord), ParticleDataWord(infoWord + 1u),
                                   ParticleDataWord(infoWord + 2u)));
    const float distributed = ParticleRibbonDistributedU(mode, sources.x, sources.y, sources.z, u.z);
    const float2 uv = float2(hasU ? overrideU : distributed, lerp(rangeV.x, rangeV.y, textureV));
    return uv * float2(u.x, vScaleOffset.x) + float2(u.y, vScaleOffset.y);
}

// UV0(xy)과 UV1(zw)이다.
float4 ParticleRibbonUvs(ParticleRibbonRecord record, ParticleRibbonPoint ribbonPoint, float ribbonDistance,
                         float textureV) {
    const float3 sources = ParticleRibbonUSources(record, ribbonPoint, ribbonDistance);
    const uint mode0 = (record.flags >> ParticleRibbonU0DistributionShift) & ParticleRibbonDistributionMask;
    const uint mode1 = (record.flags >> ParticleRibbonU1DistributionShift) & ParticleRibbonDistributionMask;
    const float2 uv0 = ParticleRibbonUv(
        ribbonPoint.ribbonInfo, mode0, sources, ParticleRibbonHas(ParticleRibbonAttributeU0Override),
        ParticleRibbonValue(record, ParticleRibbonAttributeU0Override, 1u, ribbonPoint).x,
        ParticleRibbonValue(record, ParticleRibbonAttributeV0RangeOverride, 2u, ribbonPoint).xy, textureV,
        record.vScaleOffset.xy);
    const float2 uv1 = ParticleRibbonUv(
        ribbonPoint.ribbonInfo + 3u, mode1, sources, ParticleRibbonHas(ParticleRibbonAttributeU1Override),
        ParticleRibbonValue(record, ParticleRibbonAttributeU1Override, 1u, ribbonPoint).x,
        ParticleRibbonValue(record, ParticleRibbonAttributeV1RangeOverride, 2u, ribbonPoint).xy, textureV,
        record.vScaleOffset.zw);
    return float4(uv0, uv1);
}

// ---- 그리기 목록 ----

// instance의 구간이다: (구간 시작 순 번호, 나눔 번호, 나눔 수). instanceListOffset의 첫 dword가 나눔 수이고 그 뒤가
// 구간 목록이다.
uint3 ParticleRibbonInstance(uint instanceId) {
    const uint subSegments = max(ParticleDataWord(MeshDraw.instanceListOffset), 1u);
    const uint listIndex = instanceId / subSegments;
    return uint3(ParticleDataWord(MeshDraw.instanceListOffset + 1u + listIndex),
                 instanceId - listIndex * subSegments, subSegments);
}
