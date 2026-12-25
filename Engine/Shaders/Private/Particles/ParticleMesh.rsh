// mesh 입자의 묶음 레코드와 변환이다(Docs/Design/Renderer 53.13c절 FU13c, 엔진 셰이더 A36 — UE
// NiagaraMeshVertexFactory.ush의 GetNiagaraMeshVFTransforms). 정점 입력 PlumeMesh와 입자 문맥 공급이 함께 쓴다.
//
// 입자 변환은 GPU Scene 인스턴스와 같은 모양(위치 상위 + 상대 world 행렬)으로 만든다. 그래서 정적 메시의 위치
// 함수(GpuSceneTranslatedWorldPosition)와 머티리얼 공급 함수를 그대로 쓴다.
#pragma once

#include "/Engine/Private/Particles/ParticleMeshMath.rsh"
#include "/Engine/Private/Particles/ParticleSpace.rsh"
#include "/Engine/Private/Particles/ParticleValues.rsh"

struct ParticleMeshRecord {
    ParticleValueRange values;
    uint flags;
    // dynamic parameter 성분마다 bit 하나(번호 × 4 + 성분)다.
    uint materialParameterMask;
    uint gpuSceneRow;
    ParticleSpace space;
    float deltaSeconds;
    float4 subImageSize;
    ParticleMeshShape shape;
};

ParticleMeshRecord LoadParticleMeshRecord() {
    ParticleMeshRecord record;
    record.values = LoadParticleValueRange();
    const uint4 header = ParticleRecordLoad(ParticleSpriteRecordHeaderUint4);
    record.flags = header.x;
    record.materialParameterMask = header.y;
    record.gpuSceneRow = header.w;
    const float4 originHigh = asfloat(ParticleRecordLoad(ParticleSpriteRecordOriginHighUint4));
    record.space.local = (record.flags & ParticleSpriteFlagLocalSpace) != 0u;
    record.space.originHigh = originHigh.xyz;
    record.deltaSeconds = originHigh.w;
    record.space.originLow = asfloat(ParticleRecordLoad(ParticleSpriteRecordOriginLowUint4)).xyz;
    record.subImageSize = asfloat(ParticleRecordLoad(ParticleMeshRecordSubImageUint4));
    record.shape.facing = (record.flags >> ParticleMeshFacingShift) & ParticleMeshFacingMask;
    record.shape.axisLocked = (record.flags & ParticleMeshFlagLockedAxis) != 0u;
    record.shape.axisInWorld = (record.flags & ParticleMeshFlagLockedAxisInWorld) != 0u;
    record.shape.offsetInWorld = (record.flags & ParticleMeshFlagOffsetInWorld) != 0u;
    record.shape.lockedAxis = asfloat(ParticleRecordLoad(ParticleMeshRecordLockedAxisUint4)).xyz;
    record.shape.meshScale = asfloat(ParticleRecordLoad(ParticleMeshRecordScaleUint4)).xyz;
    record.shape.meshRotation = asfloat(ParticleRecordLoad(ParticleMeshRecordRotationUint4));
    record.shape.meshOffset = asfloat(ParticleRecordLoad(ParticleMeshRecordOffsetUint4)).xyz;
    return record;
}

float4 ParticleMeshValue(ParticleValueRange range, uint attribute, uint componentCount, uint particleIndex) {
    return ParticleValue(range, ParticleMeshRecordOffsetsUint4, ParticleMeshRecordDefaultsUint4, attribute,
                         componentCount, particleIndex);
}

// 입자 하나의 값이다.
struct ParticleMeshParticle {
    // 메시 → 월드 변환(현재·이전)이다. bounds와 WPO 칸은 물체의 값이다.
    GpuSceneInstance transform;
    // 배율을 뺀 메시 축의 월드 방향(행)이다.
    float3x3 axesToWorld;
    // 월드 속도 cm/s다.
    float3 velocity;
    float subImage;
};

// 시뮬레이션 공간 변환 하나를 (위치 상위, 상대 world 행렬 열 셋)으로 바꾼다.
struct ParticleMeshPlacement {
    float3 positionHigh;
    float4 column0;
    float4 column1;
    float4 column2;
};

ParticleMeshPlacement ParticleMeshPlace(ParticleSpace space, ParticleMeshTransform transform, float3 objectHigh,
                                        float3x3 objectLinear, float3 objectRelativeOrigin) {
    const float3x3 scaled = ParticleMeshScaledRotation(transform);
    float3x3 axes = scaled;
    float3 origin = space.originLow + transform.translation;
    ParticleMeshPlacement placement;
    placement.positionHigh = space.originHigh;
    if (space.local) {
        axes = mul(scaled, objectLinear);
        origin = mul(transform.translation, objectLinear) + objectRelativeOrigin;
        placement.positionHigh = objectHigh;
    }

    placement.column0 = float4(axes[0].x, axes[1].x, axes[2].x, origin.x);
    placement.column1 = float4(axes[0].y, axes[1].y, axes[2].y, origin.y);
    placement.column2 = float4(axes[0].z, axes[1].z, axes[2].z, origin.z);
    return placement;
}

float3x3 ParticleMeshObjectAxes(float3x3 localToWorld) {
    return float3x3(ParticleSafeNormalize(localToWorld[0]), ParticleSafeNormalize(localToWorld[1]),
                    ParticleSafeNormalize(localToWorld[2]));
}

ParticleMeshPose LoadParticleMeshPose(ParticleValueRange values, uint positionAttribute, uint velocityAttribute,
                                      uint rotationAttribute, uint scaleAttribute, uint cameraOffsetAttribute,
                                      uint particleIndex) {
    const float3 position = ParticleMeshValue(values, positionAttribute, 3u, particleIndex).xyz;
    const bool finite = ParticlePositionIsFinite(position);
    ParticleMeshPose pose;
    // 위치가 유한하지 않은 입자는 한 점으로 접는다.
    pose.position = finite ? position : float3(0.0, 0.0, 0.0);
    pose.scale =
        finite ? ParticleMeshValue(values, scaleAttribute, 3u, particleIndex).xyz : float3(0.0, 0.0, 0.0);
    pose.velocity = ParticleMeshValue(values, velocityAttribute, 3u, particleIndex).xyz;
    pose.rotation = ParticleMeshValue(values, rotationAttribute, 4u, particleIndex);
    pose.cameraOffset = ParticleMeshValue(values, cameraOffsetAttribute, 1u, particleIndex).x;
    return pose;
}

ParticleMeshParticle LoadParticleMesh(ParticleMeshRecord record, GpuSceneInstance instance, uint particleIndex) {
    const ParticleValueRange values = record.values;
    const float3x3 objectLinear = GpuSceneLocalToWorldLinear(instance);
    ParticleMeshSimulation simulation;
    simulation.local = record.space.local;
    simulation.objectAxes = ParticleMeshObjectAxes(objectLinear);

    const ParticleMeshPose pose = LoadParticleMeshPose(
        values, ParticleMeshAttributePosition, ParticleMeshAttributeVelocity, ParticleMeshAttributeRotation,
        ParticleMeshAttributeScale, ParticleMeshAttributeCameraOffset, particleIndex);
    ParticleMeshView view;
    view.toCamera = -ParticleTranslatedWorldPosition(record.space, instance, pose.position);
    view.forward = ParticleMatrixColumn(translatedWorldToView, 2u);
    view.up = ParticleMatrixColumn(translatedWorldToView, 1u);
    const ParticleMeshTransform current = ParticleMeshTransformOf(simulation, record.shape, pose, view);

    // 정밀 이동이 아니면 현재 변환을 속도만큼 되돌린다(물체의 이전 행렬은 그대로 쓴다 — UE와 같다).
    ParticleMeshTransform previous = current;
    previous.translation = current.translation - pose.velocity * record.deltaSeconds;
    if ((record.flags & ParticleSpriteFlagAccurateMotion) != 0u) {
        ParticleMeshSimulation previousSimulation;
        previousSimulation.local = record.space.local;
        previousSimulation.objectAxes = ParticleMeshObjectAxes(GpuScenePreviousLocalToWorldLinear(instance));
        const ParticleMeshPose previousPose = LoadParticleMeshPose(
            values, ParticleMeshAttributePreviousPosition, ParticleMeshAttributePreviousVelocity,
            ParticleMeshAttributePreviousRotation, ParticleMeshAttributePreviousScale,
            ParticleMeshAttributePreviousCameraOffset, particleIndex);
        ParticleMeshView previousView;
        previousView.toCamera =
            -ParticlePreviousTranslatedWorldPosition(record.space, instance, previousPose.position);
        previousView.forward = ParticleMatrixColumn(prevTranslatedWorldToView, 2u);
        previousView.up = ParticleMatrixColumn(prevTranslatedWorldToView, 1u);
        previous = ParticleMeshTransformOf(previousSimulation, record.shape, previousPose, previousView);
    }

    const ParticleMeshPlacement placed = ParticleMeshPlace(record.space, current, instance.positionHigh, objectLinear,
                                                           GpuSceneRelativeOrigin(instance));
    const ParticleMeshPlacement previousPlaced =
        ParticleMeshPlace(record.space, previous, instance.previousPositionHigh,
                          GpuScenePreviousLocalToWorldLinear(instance), GpuScenePreviousRelativeOrigin(instance));
    ParticleMeshParticle particle;
    particle.transform = instance;
    particle.transform.positionHigh = placed.positionHigh;
    particle.transform.localToRelative0 = placed.column0;
    particle.transform.localToRelative1 = placed.column1;
    particle.transform.localToRelative2 = placed.column2;
    particle.transform.previousPositionHigh = previousPlaced.positionHigh;
    particle.transform.previousLocalToRelative0 = previousPlaced.column0;
    particle.transform.previousLocalToRelative1 = previousPlaced.column1;
    particle.transform.previousLocalToRelative2 = previousPlaced.column2;

    const float3x3 signedRotation = ParticleMeshSignedRotation(current);
    particle.axesToWorld = float3x3(ParticleMeshVectorToWorld(simulation, signedRotation[0]),
                                    ParticleMeshVectorToWorld(simulation, signedRotation[1]),
                                    ParticleMeshVectorToWorld(simulation, signedRotation[2]));
    const bool mirrored =
        dot(cross(particle.axesToWorld[0], particle.axesToWorld[1]), particle.axesToWorld[2]) < 0.0;
    particle.transform.flags = (instance.flags & ~GpuSceneInstanceFlagNegativeDeterminant) |
                               (mirrored ? GpuSceneInstanceFlagNegativeDeterminant : 0u);
    particle.velocity = ParticleMeshVectorToWorld(simulation, pose.velocity);
    particle.subImage = ParticleMeshValue(values, ParticleMeshAttributeSubImage, 1u, particleIndex).x;
    return particle;
}

float ParticleMeshSubUvLerp(ParticleMeshRecord record, float subImage) {
    return (record.flags & ParticleSpriteFlagSubImageBlend) != 0u ? frac(subImage) : 0.0;
}
