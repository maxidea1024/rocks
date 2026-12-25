// 머티리얼의 closure 여럿을 다층 표면 화소 데이터로 묶는다(Docs/Design/LayeredSurface 8.9절 — UE
// SubstrateExport.ush). closure마다 slab을 만들고, 연산 트리(CombineMaterialLayeredClosures)로 무게를 정하고,
// 보이는 것만 저장한다. 생성 원문 뒤에 include한다.
//
// 사용 예(base pass PS):
//   LayeredMaterialClosures closures = (LayeredMaterialClosures)0;
//   closures.ambientOcclusion = 1.0;
//   EvaluateMaterialLayeredClosures(inputs, closures);
//   const LayeredPlacedClosures placed = PlaceLayeredClosures(closures, frame);
//   const LayeredPixelData data = PackLayeredClosures(placed, frame, placed.ambientOcclusion);
#pragma once

#include "/Engine/Private/Layered/LayeredFuzz.rsh"
#include "/Engine/Private/Layered/LayeredMaterialClosures.rsh"
#include "/Engine/Private/Layered/LayeredSurfaceFromAttributes.rsh"
#include "/Engine/Private/Shading/AmbientOcclusion.rsh"
#include "/Engine/Private/Shading/EnvironmentBrdf.rsh"

// closure 말고 pass가 주는 값이다.
struct LayeredClosureFrame {
    // 표면에서 카메라로 가는 방향이다.
    float3 cameraVector;
    // 접선 공간 법선 머티리얼의 양면 부호다(아니면 1).
    float normalSign;
    // 모든 closure를 거울(거칠기 0)로 본다(Reflections 보기 모드).
    bool mirror;
    // LayeredFlag* 표지다(산란 표지는 이 파일이 더한다).
    uint flags;
    float noise;
};

// 연산 트리를 거친 closure들과 그 합이다.
struct LayeredPlacedClosures {
    // 무게까지 정한 slab이다. 무게가 0이면 보이지 않는다.
    LayeredSlab slabs[MATERIAL_LAYERED_CLOSURES];
    LayeredBases bases;
    // 보이는 closure가 하나일 때 그 slab이다.
    LayeredSlab only;
    uint visibleCount;
    // 화소 종류(LayeredKind*)다.
    uint kind;
    // 화면 공간 산란이나 wrap이 있는가다.
    bool scatters;
    // 최상층 데이터로 저장하는 값이다.
    float3 topNormal;
    float topRoughness;
    // F0의 평균으로 다중 반사를 넣은 머티리얼 AO다.
    float ambientOcclusion;
    // closure마다의 값 × 무게의 합이다. 확산색과 F0는 Unlit 보기 모드가 쓴다.
    float3 emissive;
    float3 diffuse;
    float3 f0;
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
    return saturate(1.0 - dot(reflected, AmbientOcclusionLuminanceWeights));
}

LayeredPlacedClosures PlaceLayeredClosures(LayeredMaterialClosures closures, LayeredClosureFrame frame) {
    LayeredPlacedClosures result;
    result.emissive = float3(0.0, 0.0, 0.0);
    result.diffuse = float3(0.0, 0.0, 0.0);
    result.f0 = float3(0.0, 0.0, 0.0);
    LayeredBases bases = (LayeredBases)0;
    [unroll]
    for (uint basisIndex = 0u; basisIndex < MATERIAL_LAYERED_BASES; ++basisIndex) {
        bases.normals[basisIndex] = closures.normals[basisIndex] * frame.normalSign;
        bases.tangents[basisIndex] = closures.tangents[basisIndex];
    }

    LayeredSlab slabs[MATERIAL_LAYERED_CLOSURES];
    LayeredPlacement placements[MATERIAL_LAYERED_CLOSURES];
    LayeredNode leaves[MATERIAL_LAYERED_CLOSURES];
    [unroll]
    for (uint slabIndex = 0u; slabIndex < MATERIAL_LAYERED_CLOSURES; ++slabIndex) {
        const float3 slabNormal = bases.normals[LayeredClosureBasis(slabIndex)];
        const LayeredSlab slab = LayeredSlabFromClosure(closures.items[slabIndex], slabIndex, slabNormal, frame);
        const float coverage = saturate(closures.items[slabIndex].coverage);
        const float NoV = saturate(dot(slabNormal, frame.cameraVector));
        const float fuzzTransmission = HasLayeredState(slab.state, LayeredStateFuzz)
                                           ? LayeredFuzzTransmission(slab.fuzzRoughness, slab.fuzzAmount, NoV)
                                           : 1.0;
        slabs[slabIndex] = slab;
        placements[slabIndex] = BeginLayeredPlacement(coverage, slab.roughness);
        leaves[slabIndex] =
            LayeredSlabNode(slab, coverage, NoV, LayeredSpecularTransmission(slab, NoV), fuzzTransmission);
    }

#if MATERIAL_LAYERED_COMPLEX
    CombineMaterialLayeredClosures(closures, leaves, placements);
#endif

    // 보이는 closure를 세고 평균 값을 모은다. 하나만 보이면 only가 그것이다.
    LayeredSlab only = slabs[0];
    uint visibleCount = 0u;
    bool scatters = false;
    float3 weightSum = float3(0.0, 0.0, 0.0);
    float3 topNormal = float3(0.0, 0.0, 0.0);
    float topRoughness = 0.0;
    float topWeight = 0.0;
    [unroll]
    for (uint placedIndex = 0u; placedIndex < MATERIAL_LAYERED_CLOSURES; ++placedIndex) {
        LayeredSlab placed = slabs[placedIndex];
        const LayeredPlacement placement = placements[placedIndex];
#if MATERIAL_LAYERED_COMPLEX
        placed.weight = placement.weight;
        placed.transmittanceAbove = placement.transmittanceAbove;
        placed.coverageAbove = placement.coverageAbove;
        placed.roughness = placement.roughness;
#endif
        const bool visible = any(placed.weight > 0.0);
        if (visible) {
            only = placed;
            visibleCount += 1u;
            const uint scatterKind = LayeredScatterKind(placed.state);
            scatters = scatters || (scatterKind != LayeredScatterNone && scatterKind != LayeredScatterSimpleVolume);
            weightSum += placed.weight;
            result.f0 += placed.f0 * placed.weight;
            result.diffuse += placed.diffuseAlbedo * placed.weight;
            result.emissive += max(closures.items[placedIndex].emissive, 0.0) * placed.weight;
            // clear coat면 위층 거칠기가 보이는 만큼 섞는다(LayeredSurfaceFromAttributes.rsh와 같다).
            topNormal += bases.normals[LayeredClosureBasis(placedIndex)] * placement.topWeight;
            topRoughness += (placed.simpleClearCoat ? lerp(placed.roughness, placed.hazeRoughness, placed.hazeWeight)
                                                    : placed.roughness) *
                            placement.topWeight;
            topWeight += placement.topWeight;
        }

        slabs[placedIndex] = placed;
    }

    const float3 meanF0 = result.f0 / max(weightSum, LayeredEpsilon);
    result.kind = visibleCount == 0u ? LayeredKindNone : ChooseLayeredSlabKind(only, visibleCount);
    if (result.kind == LayeredKindSingle && ChooseLayeredDedicated(only) == LayeredDedicatedClearCoat) {
        only.state = LayeredClearCoatStoredState(only.state);
        scatters = false;
        [unroll]
        for (uint storedIndex = 0u; storedIndex < MATERIAL_LAYERED_CLOSURES; ++storedIndex) {
            slabs[storedIndex].state = LayeredClearCoatStoredState(slabs[storedIndex].state);
        }
    }

    result.slabs = slabs;
    result.bases = bases;
    result.only = only;
    result.visibleCount = visibleCount;
    result.scatters = scatters;
    // 서로 반대인 법선을 섞으면 0이 된다. 그때는 첫 기저를 쓴다.
    const float lengthSquared = dot(topNormal, topNormal);
    result.topNormal = lengthSquared > 1.0e-8 ? topNormal / sqrt(max(lengthSquared, 1.0e-8)) : bases.normals[0];
    result.topRoughness = saturate(topRoughness / max(topWeight, LayeredEpsilon));
    result.ambientOcclusion = GBufferAmbientOcclusion(meanF0, saturate(closures.ambientOcclusion));
    return result;
}

// occlusionCode는 머리에 담을 값이다(LayeredHeader::occlusionCode).
LayeredPixelData PackLayeredClosures(LayeredPlacedClosures placed, LayeredClosureFrame frame, float occlusionCode) {
    LayeredPixelData data;
    data.words = BeginLayeredWords();
    data.topLayer = 0u;
    data.scatter = uint2(0u, 0u);
    LayeredHeader header;
    header.kind = placed.kind;
    header.flags = frame.flags | (placed.scatters ? LayeredFlagSubsurface : 0u);
    header.occlusionCode = occlusionCode;
    header.closureCount = placed.visibleCount;
    header.basisCount = MATERIAL_LAYERED_BASES;
    header.basisTypes = MATERIAL_LAYERED_BASIS_TANGENTS;
    header.complexPath = LayeredComplexPathSlab;
    if (placed.visibleCount != 0u) {
        LayeredTopLayer topLayer;
        topLayer.kind = LayeredTopSurface;
        topLayer.normal = placed.topNormal;
        topLayer.roughness = placed.topRoughness;
        data.topLayer = PackLayeredTopLayer(topLayer);
    }

#if MATERIAL_LAYERED_COMPLEX
    if (header.kind == LayeredKindComplex) {
        PackLayeredComplexHeader(data.words, header, placed.bases);
        // 묶는 코드가 길어 펼치지 않는다(closure가 많으면 컴파일이 몇 배 느려진다).
#if MATERIAL_LAYERED_CLOSURES > 1
        [loop]
#else
        [unroll]
#endif
        for (uint packedIndex = 0u; packedIndex < MATERIAL_LAYERED_CLOSURES; ++packedIndex) {
            if (any(placed.slabs[packedIndex].weight > 0.0)) {
                PackLayeredComplexSlab(data.words, placed.slabs[packedIndex], frame.noise);
            }
        }
    } else
#endif
    if (header.kind == LayeredKindSingle) {
        PackLayeredSingle(data.words, header, placed.only, frame.noise);
    } else if (header.kind == LayeredKindSimple) {
        PackLayeredSimple(data.words, header, placed.only, frame.noise);
    }

    return data;
}
