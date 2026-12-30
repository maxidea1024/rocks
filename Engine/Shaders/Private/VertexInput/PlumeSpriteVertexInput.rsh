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
#define MATERIAL_SUPPLY_PARTICLE_SPRITE 1
#else
#pragma once

#include "/Engine/Private/VertexInput/PlumeParticleVertex.rsh"

#define PLUME_PARTICLE_SPHERICAL_BASIS 1

struct VertexInputAttributes {
    // instance 안 정점 번호다. base vertex는 늘 0이다(D3D는 SV_VertexID에 base vertex를 더하지 않고 Vulkan은
    // 더한다).
    uint vertexId : SV_VertexID;
};

// 래스터할 카메라 상대 위치다(UE VertexFactoryGetRasterizedWorldPosition). 구 불투명도 머티리얼은 sprite를 구의
// 앞면으로 당긴다 — 입자와 겹친 불투명 표면이 깊이 검사로 sprite를 자르지 않게 한다. 그림자 깊이 pass와 볼륨 안개
// voxel화(53.13d절)는 그대로다.
float3 PlumeParticleRasterPosition(float3 translatedPosition) {
#if MATERIAL_USES_SPHERICAL_PARTICLE_OPACITY && !MATERIAL_PASS_SHADOW_DEPTH && !MATERIAL_PASS_FOG_VOXELIZE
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
    const uint particleIndex = ParticleInstanceIndex(instanceId);
    intermediates.particleIndex = particleIndex;
    intermediates.instance = LoadGpuSceneInstance(ParticleGpuSceneRow());
    MaterialPassInstance = intermediates.instance;
    LoadMaterialPassParticle(particleIndex, MATERIAL_SPHERICAL_PARTICLE_NORMALS != 0);

    const ParticleSpriteRecord record = MaterialPassParticleRecord;
    const ParticleSpriteParticle particle = MaterialPassParticle;
    // 위치가 유한하지 않은 입자는 면적 0으로 접는다.
    const float2 size = particle.finite ? particle.size : float2(0.0, 0.0);
    const float2 coverage = ParticleSpriteCoverage(record, particle.translatedPosition, abs(size));
    const ParticleSpriteUvs uvs =
        ParticleSpriteCorner(record, input.vertexId, particle.size, particle.subImage, particle.uvScale);
    const float3 cornerOffset =
        ParticleSpriteCornerOffset(particle.basis, size * coverage.y, uvs.position, particle.pivot);
    intermediates.translatedWorldPosition = particle.translatedPosition + (particle.cameraOffset + cornerOffset);
    float3 previousOffset = cornerOffset;
    if ((record.flags & ParticleSpriteFlagAccurateMotion) != 0u) {
        previousOffset = ParticleSpritePreviousCornerOffset(record, intermediates.instance, particle, particleIndex,
                                                            input.vertexId);
    }

    intermediates.previousTranslatedWorldPosition =
        particle.previousTranslatedPosition + (particle.previousCameraOffset + previousOffset);
    intermediates.tangentToWorld = ParticleSpriteTangentToWorld(record, particle);
    intermediates.color = ParticleSpriteColor(record, particleIndex, coverage.x);
    intermediates.subUvs = ParticleSpriteSubUvs(record, particle.subImage, uvs.texturing);
    intermediates.texCoords01 = intermediates.subUvs;
    intermediates.texCoords23 = ParticleSpriteSubUvs(record, particle.subImage, uvs.unflipped);
    intermediates.particleValues = float4(uvs.texturing, coverage.x, 0.0);
    return intermediates;
}

// SubUV cutout은 프레임마다 정점이 옮겨 가므로 입자 중심을 쓴다.
float3 PlumeParticleVertexLightingPosition(VertexInputVaryings varyings) {
    const float4 subImageSize = MaterialPassParticleRecord.subImageSize;
    const bool animatedCutout = ParticleSpriteCutoutVertices(MaterialPassParticleRecord) != 0u &&
                                (subImageSize.x != 1.0 || subImageSize.y != 1.0);
    return animatedCutout ? MaterialPassParticle.translatedPosition : varyings.translatedWorldPosition;
}

void PlumeParticleLoadPixel(VertexInputVaryings varyings) {
    LoadMaterialPassParticle(varyings.particleIndex, MATERIAL_SPHERICAL_PARTICLE_NORMALS != 0);
}

float4 PlumeParticlePixelColor(VertexInputVaryings varyings) {
    return ParticleSpriteColor(MaterialPassParticleRecord, varyings.particleIndex, varyings.particleValues.z);
}

float4 PlumeParticlePixelSubUvs(VertexInputVaryings varyings) {
    return ParticleSpriteSubUvs(MaterialPassParticleRecord, MaterialPassParticle.subImage, varyings.particleValues.xy);
}

#include "/Engine/Private/VertexInput/PlumeParticleVertexInput.rsh"

#endif
