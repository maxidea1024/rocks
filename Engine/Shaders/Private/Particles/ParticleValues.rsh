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

// 속성 하나의 앞 componentCount 성분이다(나머지 칸은 기본값). attribute와 componentCount는 상수로 부른다.
float4 ParticleAttribute(ParticleValueRange range, uint attribute, uint componentCount, uint particleIndex) {
    const uint4 offsets = ParticleRecordLoad(ParticleSpriteRecordOffsetsUint4 + (attribute >> 2));
    const uint offset = offsets[attribute & 3u];
    float4 value = asfloat(ParticleRecordLoad(ParticleSpriteRecordDefaultsUint4 + attribute));
    [unroll]
    for (uint component = 0u; component < componentCount; ++component) {
        value[component] = ParticleComponent(range, offset, component, particleIndex, value[component]);
    }

    return value;
}
