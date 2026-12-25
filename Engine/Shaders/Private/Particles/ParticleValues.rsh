// 입자 값 읽기다(Docs/Design/Renderer 53.13절 FU13a, 엔진 셰이더 A36 — UE NiagaraParticleAccess.ush의
// SafeGetFloat·SafeGetVec*). 값은 장면 자원 particleData(RGBA32Uint typed) 안의 SoA이고, 묶음 레코드의
// 속성 표가 성분 offset과 기본값을 준다. 레코드 배치는 /Engine/Shared/ParticleSpriteRecordLayout.h다.
#pragma once

#include "/Engine/Private/Scene/GpuSceneRead.rsh"
#include "/Engine/Shared/ParticleSpriteRecordLayout.h"

// 값 버퍼의 구간이다(레코드 첫 칸).
struct ParticleValueRange {
    uint floatStart;
    uint floatStride;
    uint halfStart;
    uint halfStride;
};

uint4 ParticleRecordLoad(uint slot) {
    return sceneResources_particleData.Load(int(MeshDraw.vertexInputRecord + slot));
}

uint ParticleDataWord(uint index) {
    const uint4 words = sceneResources_particleData.Load(int(index >> 2));
    return words[index & 3u];
}

ParticleValueRange LoadParticleValueRange() {
    const uint4 values = ParticleRecordLoad(ParticleSpriteRecordValuesUint4);
    ParticleValueRange range;
    range.floatStart = values.x;
    range.floatStride = values.y;
    range.halfStart = values.z;
    range.halfStride = values.w;
    return range;
}

// 성분 하나다. offset이 ParticleNoAttributeOffset이면 fallback이고, 최상위 bit이 있으면 half다.
float ParticleComponent(ParticleValueRange range, uint offset, uint component, uint particleIndex, float fallback) {
    const bool present = offset != ParticleNoAttributeOffset;
    const bool isHalf = (offset & ParticleHalfAttributeBit) != 0u;
    const uint element = (offset & ~ParticleHalfAttributeBit) + component;
    const uint floatIndex = range.floatStart + element * range.floatStride + particleIndex;
    const uint halfIndex = range.halfStart + element * range.halfStride + particleIndex;
    const uint word = ParticleDataWord(present ? (isHalf ? halfIndex >> 1 : floatIndex) : 0u);
    const float halfValue = f16tof32((word >> ((halfIndex & 1u) * 16u)) & 0xFFFFu);
    const float value = isHalf ? halfValue : asfloat(word);
    return present ? value : fallback;
}

// 속성 하나의 앞 componentCount 성분이다(나머지 칸은 기본값). 표의 첫 칸(offsetsSlot·defaultsSlot)은 레코드 모양이
// 정한다. attribute와 componentCount는 상수로 부른다.
float4 ParticleValue(ParticleValueRange range, uint offsetsSlot, uint defaultsSlot, uint attribute,
                     uint componentCount, uint particleIndex) {
    const uint4 offsets = ParticleRecordLoad(offsetsSlot + (attribute >> 2));
    const uint offset = offsets[attribute & 3u];
    float4 value = asfloat(ParticleRecordLoad(defaultsSlot + attribute));
    [unroll]
    for (uint component = 0u; component < componentCount; ++component) {
        value[component] = ParticleComponent(range, offset, component, particleIndex, value[component]);
    }

    return value;
}

// 그리기의 GPU Scene 행이다(모든 레코드의 같은 칸 — 픽셀 단계는 이 값만 필요할 때 레코드 전체를 읽지 않는다).
uint ParticleGpuSceneRow() {
    return ParticleRecordLoad(ParticleSpriteRecordHeaderUint4).w;
}

// 그리기 안 instance 번호의 입자 번호다(정렬·컬링 색인이 있으면 particleData 안 색인 목록에서 읽는다).
// instanceListOffset은 그 목록의 첫 dword 번호다.
uint ParticleInstanceIndex(uint instanceId) {
    uint particleIndex = instanceId;
    [branch]
    if ((MeshDraw.drawFlags & MESH_DRAW_FLAG_PARTICLE_IDENTITY) == 0u) {
        particleIndex = ParticleDataWord(MeshDraw.instanceListOffset + instanceId);
    }

    return particleIndex;
}
