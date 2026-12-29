// 머티리얼의 closure 여럿을 slab과 그 자리로 바꾼다(Docs/Design/LayeredSurface 8.9·10.2절 — UE SubstrateExport.ush,
// SubstrateForwardLighting.ush의 트리 처리). closure마다 slab을 만들고, 연산 트리(CombineMaterialLayeredClosures)로
// 무게·위층 투과·거칠기를 정한다. 다층 base pass의 묶기(LayeredSurfaceFromClosures.rsh)와 forward
// 조명(LayeredForwardLighting.rsh)이 함께 쓴다. 생성 원문 뒤에 include한다.
//
// 사용 예:
//   LayeredMaterialClosures closures = (LayeredMaterialClosures)0;
//   closures.ambientOcclusion = 1.0;
//   EvaluateMaterialLayeredClosures(inputs, closures);
//   const PlacedLayeredClosures placed = PlaceLayeredClosures(closures, frame);
//   if (any(placed.slabs[0].weight > 0.0)) { ... }
#pragma once

#include "/Engine/Private/Layered/LayeredFuzz.rsh"
#include "/Engine/Private/Layered/LayeredMaterialClosures.rsh"
#include "/Engine/Private/Shading/AmbientOcclusion.rsh"
#include "/Engine/Private/Shading/ClearCoatBottomNormal.rsh"
#include "/Engine/Private/Shading/EnvironmentBrdf.rsh"

// closure 말고 pass가 주는 값이다.
struct LayeredClosureFrame {
    // 표면에서 카메라로 가는 방향이다.
    float3 cameraVector;
    // 접선 공간 법선 머티리얼의 양면 부호다(아니면 1).
    float normalSign;
    // 모든 closure를 거울(거칠기 0)로 본다(Reflections 보기 모드).
    bool mirror;
};

struct PlacedLayeredClosures {
    LayeredBases bases;
    // 무게·위층 투과·거칠기를 정한 slab이다. 무게가 0이면 보이지 않는다.
    LayeredSlab slabs[MATERIAL_LAYERED_CLOSURES];
    // 맨 위에서 보이는 몫이다(법선·거칠기 하나로 읽는 기능용).
    float topWeights[MATERIAL_LAYERED_CLOSURES];
    // 표면 전체의 coverage와 투과다.
    LayeredNode root;
};

uint LayeredClosureBasis(uint index) {
    return (MATERIAL_LAYERED_BASIS_INDICES >> (index * 2u)) & 3u;
}

LayeredSlab LayeredSlabFromClosure(LayeredMaterialClosure closure, uint index, float3 normal,
                                   LayeredClosureFrame frame) {
    const uint bit = 1u << index;
    const bool isBottom = (MATERIAL_LAYERED_BOTTOM_MASK & bit) != 0u;
    LayeredSlab slab = DefaultLayeredSlab();
    slab.state = LayeredStateGreyWeight | (LayeredClosureBasis(index) << LayeredStateBasisShift);
    slab.state |= (MATERIAL_LAYERED_TOP_MASK & bit) != 0u ? LayeredStateTopLayer : 0u;
    slab.diffuseAlbedo = saturate(closure.diffuseAlbedo);
    slab.f0 = saturate(closure.f0);
    slab.roughness = frame.mirror ? 0.0 : saturate(closure.roughness);
    slab.phaseAnisotropy = clamp(closure.phaseAnisotropy, -1.0, 1.0);
    slab.thickness = closure.thickness;
    if (closure.hasF90) {
        slab.state |= LayeredStateF90;
        slab.f90 = saturate(closure.f90);
    }

    if (closure.hasAnisotropy) {
        slab.state |= LayeredStateAnisotropy;
        slab.anisotropy = clamp(closure.anisotropy, -1.0, 1.0);
    }

    bool haze = closure.hasHaze && closure.hazeWeight > 0.0;
#if CLEAR_COAT_BOTTOM_NORMAL
    if (closure.hasHaze && closure.simpleClearCoat) {
        const float3 bottomNormal = closure.bottomNormal * frame.normalSign;
        haze = haze || any(bottomNormal != normal);
        slab.clearCoatBottomNormal = EncodeClearCoatBottomNormal(bottomNormal, normal);
    }
#endif
    if (haze) {
        slab.state |= LayeredStateHaze;
        slab.simpleClearCoat = closure.simpleClearCoat;
        slab.hazeWeight = saturate(closure.hazeWeight);
        slab.hazeRoughness = frame.mirror ? 0.0 : saturate(closure.hazeRoughness);
    }

    if (closure.hasFuzz && closure.fuzzAmount > 0.0) {
        slab.state |= LayeredStateFuzz;
        slab.fuzzColor = saturate(closure.fuzzColor);
        slab.fuzzAmount = saturate(closure.fuzzAmount);
        slab.fuzzRoughness = saturate(closure.fuzzRoughness);
    }

#if LAYERED_SURFACE_GLINT
    // 비율이 1이면 매끄러운 GGX라 담지 않는다.
    if ((MATERIAL_LAYERED_GLINT & bit) != 0u && closure.glintDensity < 1.0) {
        slab.state |= LayeredStateGlint;
        slab.glintDensity = saturate(closure.glintDensity);
        // 저장을 거친 값과 같은 자리를 쓴다(Forward+와 Deferred의 조각이 같다).
        slab.glintUv = DecodeLayeredGlintUv(EncodeLayeredGlintUv(closure.glintUv));
        slab.glintUvDx = closure.glintUvDx;
        slab.glintUvDy = closure.glintUvDy;
    }
#endif
#if LAYERED_SURFACE_SPECULAR_PROFILE
    // 행 0은 흰색이라 담지 않는다.
    if ((MATERIAL_LAYERED_SPECULAR_PROFILE & bit) != 0u && closure.specularProfile > 0.0) {
        slab.state |= LayeredStateSpecularProfile;
        slab.specularProfile = saturate(closure.specularProfile);
    }
#endif

    // 바닥이 아닌 closure의 산란은 그 MFP의 얇은 부피다. MFP가 0이면 산란이 없다.
    const uint scatter = isBottom ? closure.scatter : LayeredScatterSimpleVolume;
    const float3 meanFreePath =
        max(scatter == LayeredScatterSimpleVolume ? closure.volumeMeanFreePath : closure.meanFreePath, 0.0);
    const bool profile = scatter == LayeredScatterProfile;
    if (closure.scatter != LayeredScatterNone && (profile || any(meanFreePath > 0.0))) {
        slab.state = WithLayeredScatterKind(slab.state, scatter) | LayeredStateMeanFreePath;
        slab.meanFreePath = meanFreePath;
        slab.scatterProfile = uint(saturate(closure.scatterProfile) * 255.0 + 0.5);
        slab.scatterRadius = saturate(closure.scatterRadius);
    }

    PrepareLayeredSlab(slab, isBottom);
    return slab;
}

// 정반사가 아래로 남기는 빛이다. 방향 알베도 표 대신 근사를 쓴다(머티리얼 PS의 텍스처 자리를 쓰지 않는다).
float LayeredSpecularTransmission(LayeredSlab slab, float NoV) {
    const float f90 = saturate(EnvironmentBrdfF90Scale * slab.f0.g);
    const float3 reflected = EnvironmentBrdfApproxSpecular(slab.f0, f90, NoV, slab.roughness);
    return saturate(1.0 - LayeredGlintMean(slab) * dot(reflected, AmbientOcclusionLuminanceWeights));
}

// 거칠기 하나로 읽는 기능에 주는 거칠기다. clear coat면 위층 거칠기가 보이는 만큼 섞는다
// (LayeredSurfaceFromAttributes.rsh와 같다).
float LayeredTopRoughness(LayeredSlab slab) {
    return slab.simpleClearCoat ? lerp(slab.roughness, slab.hazeRoughness, slab.hazeWeight) : slab.roughness;
}

PlacedLayeredClosures PlaceLayeredClosures(LayeredMaterialClosures closures, LayeredClosureFrame frame) {
    PlacedLayeredClosures placed;
    placed.bases = (LayeredBases)0;
    [unroll]
    for (uint basisIndex = 0u; basisIndex < MATERIAL_LAYERED_BASES; ++basisIndex) {
        placed.bases.normals[basisIndex] = closures.normals[basisIndex] * frame.normalSign;
        placed.bases.tangents[basisIndex] = closures.tangents[basisIndex];
    }

    LayeredPlacement placements[MATERIAL_LAYERED_CLOSURES];
    LayeredNode leaves[MATERIAL_LAYERED_CLOSURES];
    [unroll]
    for (uint slabIndex = 0u; slabIndex < MATERIAL_LAYERED_CLOSURES; ++slabIndex) {
        const float3 slabNormal = placed.bases.normals[LayeredClosureBasis(slabIndex)];
        const LayeredSlab slab = LayeredSlabFromClosure(closures.items[slabIndex], slabIndex, slabNormal, frame);
        const float coverage = saturate(closures.items[slabIndex].coverage);
        const float NoV = saturate(dot(slabNormal, frame.cameraVector));
        const float fuzzTransmission = HasLayeredState(slab.state, LayeredStateFuzz)
                                           ? LayeredFuzzTransmission(slab.fuzzRoughness, slab.fuzzAmount, NoV)
                                           : 1.0;
        placed.slabs[slabIndex] = slab;
        placements[slabIndex] = BeginLayeredPlacement(coverage, slab.roughness);
        leaves[slabIndex] =
            LayeredSlabNode(slab, coverage, NoV, LayeredSpecularTransmission(slab, NoV), fuzzTransmission);
        if ((MATERIAL_LAYERED_BOTTOM_MASK & (1u << slabIndex)) != 0u) {
            leaves[slabIndex] = BottomNode(leaves[slabIndex]);
        }
    }

#if MATERIAL_LAYERED_COMPLEX
    placed.root = CombineMaterialLayeredClosures(closures, leaves, placements);
#else
    placed.root = leaves[0];
#endif
    [unroll]
    for (uint placedIndex = 0u; placedIndex < MATERIAL_LAYERED_CLOSURES; ++placedIndex) {
#if MATERIAL_LAYERED_COMPLEX
        placed.slabs[placedIndex].weight = placements[placedIndex].weight;
        placed.slabs[placedIndex].transmittanceAbove = placements[placedIndex].transmittanceAbove;
        placed.slabs[placedIndex].coverageAbove = placements[placedIndex].coverageAbove;
        placed.slabs[placedIndex].roughness = placements[placedIndex].roughness;
        // 위층의 투과를 광원 쪽에도 곱하게 한다(LayeredTransmittanceTowardLight).
        if (any(placements[placedIndex].transmittanceAbove < 1.0)) {
            placed.slabs[placedIndex].state |= LayeredStateTransmittanceAbove;
        }
#endif
        placed.topWeights[placedIndex] = placements[placedIndex].topWeight;
    }

    return placed;
}
