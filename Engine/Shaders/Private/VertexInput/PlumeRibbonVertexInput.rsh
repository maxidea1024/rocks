// ribbon 입자 정점 입력 타입 PlumeRibbon의 소스다(Docs/Design/Renderer 53.13b절 FU13b — UE
// NiagaraRibbonVertexFactory). 정점 스트림은 없다: instance 하나가 구간의 나눔 하나이고, SV_VertexID가 단면
// 사각형과 모서리다. 두 번 include하는 까닭은 PlumeSpriteVertexInput.rsh와 같다.
//
// UV 채널: 0·1 리본 UV0·UV1, 나머지 0.
#if defined(VERTEX_INPUT_DECLARE_SUPPLY)
#define MATERIAL_SUPPLY_PARTICLE 1
#define MATERIAL_SUPPLY_PARTICLE_RIBBON 1
#else
#pragma once

#include "/Engine/Private/VertexInput/PlumeParticleVertex.rsh"

// 구 법선은 sprite만이다(UE GENERATE_SPHERICAL_PARTICLE_NORMALS).
#define PLUME_PARTICLE_SPHERICAL_BASIS 0

struct VertexInputAttributes {
    // 엔진 색인 버퍼(사각형 512개)의 정점 번호다. base vertex는 늘 0이다.
    uint vertexId : SV_VertexID;
};

VertexInputIntermediates VertexInputGetIntermediates(VertexInputAttributes input, uint instanceId) {
    VertexInputIntermediates intermediates;
    intermediates.instance = LoadGpuSceneInstance(ParticleGpuSceneRow());
    MaterialPassInstance = intermediates.instance;
    const ParticleRibbonRecord record = LoadParticleRibbonRecord();
    const ParticleRibbonCorner corner = ParticleRibbonCornerOf(input.vertexId, record.slice.w);
    const uint3 segment = ParticleRibbonInstance(instanceId);
    const uint division = segment.y + corner.segmentEnd;
    const float alpha = float(division) / float(segment.z);
    // 구간 끝은 다음 순 번호의 시작으로 바꿔 계산한다. 이웃 구간과 같은 식이라 틈이 생기지 않는다(UE와 같다).
    const bool atEnd = division == segment.z;
    LoadMaterialPassParticle(atEnd ? segment.x + 1u : segment.x, atEnd ? 0.0 : alpha);

    const ParticleRibbonPoint ribbonPoint = MaterialPassRibbonPoint;
    const ParticleRibbonFrame frame = LoadParticleRibbonFrame(record, intermediates.instance, ribbonPoint);
    const ParticleRibbonSliceVertex slice = LoadParticleRibbonSliceVertex(record, corner);
    const float3 offset = ParticleRibbonSliceOffset(frame.basis, slice.position, frame.width);
    intermediates.translatedWorldPosition = frame.translatedPosition + offset;

    float3 previousCenter = ParticleApproximatePreviousPosition(
        frame.translatedPosition, ParticleRibbonVelocity(record, intermediates.instance, ribbonPoint),
        record.deltaSeconds);
    float3 previousOffset = offset;
    if ((record.flags & ParticleSpriteFlagAccurateMotion) != 0u) {
        const ParticleRibbonFrame previous =
            LoadPreviousParticleRibbonFrame(record, intermediates.instance, ribbonPoint);
        previousCenter = previous.translatedPosition;
        previousOffset = ParticleRibbonSliceOffset(previous.basis, slice.position, previous.width);
    }

    intermediates.previousTranslatedWorldPosition = previousCenter + previousOffset;
    MaterialPassRibbonCenter = frame.translatedPosition;
    MaterialPassRibbonPreviousCenter = previousCenter;
    intermediates.tangentToWorld = ParticleRibbonTangentToWorld(
        frame.basis, slice.normal, (record.flags & ParticleRibbonFlagGeometryNormals) != 0u,
        (record.flags & ParticleRibbonFlagFlipNormalToView) != 0u, frame.toCamera);
    intermediates.color = ParticleRibbonValue(record, ParticleRibbonAttributeColor, 4u, ribbonPoint);
    intermediates.subUvs = float4(0.0, 0.0, 0.0, 0.0);
    intermediates.texCoords01 = ParticleRibbonUvs(record, ribbonPoint, frame.ribbonDistance, slice.textureV);
    intermediates.texCoords23 = float4(0.0, 0.0, 0.0, 0.0);
    intermediates.particleValues = float4(frame.translatedPosition, alpha);
    intermediates.particleIndex = segment.x;
    return intermediates;
}

float3 PlumeParticleRasterPosition(float3 translatedPosition) {
    return translatedPosition;
}

float3 PlumeParticleVertexLightingPosition(VertexInputVaryings varyings) {
    return varyings.translatedWorldPosition;
}

void PlumeParticleLoadPixel(VertexInputVaryings varyings) {
    LoadMaterialPassParticle(varyings.particleIndex, varyings.particleValues.w);
    MaterialPassRibbonCenter = varyings.particleValues.xyz;
    // 픽셀 단계에는 이전 프레임 문맥이 없다. 중심선 근사만 둔다.
    MaterialPassRibbonPreviousCenter = ParticleApproximatePreviousPosition(
        MaterialPassRibbonCenter,
        ParticleRibbonVelocity(MaterialPassParticleRecord, MaterialPassInstance, MaterialPassRibbonPoint),
        MaterialPassParticleRecord.deltaSeconds);
}

float4 PlumeParticlePixelColor(VertexInputVaryings varyings) {
    return ParticleRibbonValue(MaterialPassParticleRecord, ParticleRibbonAttributeColor, 4u, MaterialPassRibbonPoint);
}

float4 PlumeParticlePixelSubUvs(VertexInputVaryings varyings) {
    return float4(0.0, 0.0, 0.0, 0.0);
}

#include "/Engine/Private/VertexInput/PlumeParticleVertexInput.rsh"

#endif
