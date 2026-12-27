// 머티리얼의 closure 여럿을 다층 표면 화소 데이터로 묶는다(Docs/Design/LayeredSurface 8.9절 — UE
// SubstrateExport.ush). 자리를 정한 closure(LayeredClosurePlacement.rsh)를 화소 값으로 간추리고, 보이는 것만 저장한다.
// 간추린 값은 구운 조명(LayeredStaticLighting.rsh)도 쓴다. 생성 원문 뒤에 include한다.
//
// 사용 예(base pass PS):
//   LayeredMaterialClosures closures = (LayeredMaterialClosures)0;
//   closures.ambientOcclusion = 1.0;
//   EvaluateMaterialLayeredClosures(inputs, closures);
//   const LayeredSurfaceClosures surface =
//       SummarizeLayeredClosures(closures, PlaceLayeredClosures(closures, frame));
//   const LayeredPixelData data =
//       PackLayeredClosures(surface, flags, noise, roughRefraction, surface.ambientOcclusion);
#pragma once

#include "/Engine/Private/Layered/LayeredClosurePlacement.rsh"
#include "/Engine/Private/Layered/LayeredRoughRefraction.rsh"
#include "/Engine/Private/Layered/LayeredSurfaceFromAttributes.rsh"

// 저장할 closure들과 화소 하나로 간추린 값이다.
struct LayeredSurfaceClosures {
    // slab의 상태는 저장하는 상태다(clear coat 하나면 전용 배치가 담지 않는 상태를 뺐다).
    PlacedLayeredClosures placed;
    // 보이는 closure가 하나일 때 그 slab이다.
    LayeredSlab only;
    uint visibleCount;
    // 화소 종류(LayeredKind*)다.
    uint kind;
    // 화면 공간 산란이나 wrap이 있는가다.
    bool scatters;
    // glint나 specular profile이 있는가다.
    bool special;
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

LayeredSurfaceClosures SummarizeLayeredClosures(LayeredMaterialClosures closures, PlacedLayeredClosures placed) {
    LayeredSurfaceClosures result;
    result.placed = placed;
    result.only = placed.slabs[0];
    result.visibleCount = 0u;
    result.scatters = false;
    result.special = false;
    result.emissive = float3(0.0, 0.0, 0.0);
    result.diffuse = float3(0.0, 0.0, 0.0);
    result.f0 = float3(0.0, 0.0, 0.0);

    // 보이는 closure를 세고 평균 값을 모은다. 하나만 보이면 only가 그것이다.
    float3 weightSum = float3(0.0, 0.0, 0.0);
    float3 topNormal = float3(0.0, 0.0, 0.0);
    float topRoughness = 0.0;
    float topWeight = 0.0;
    [unroll]
    for (uint index = 0u; index < MATERIAL_LAYERED_CLOSURES; ++index) {
        const LayeredSlab slab = placed.slabs[index];
        const float slabTopWeight = placed.topWeights[index];
        const bool visible = any(slab.weight > 0.0);
        if (visible) {
            result.only = slab;
            result.visibleCount += 1u;
            const uint scatterKind = LayeredScatterKind(slab.state);
            result.scatters =
                result.scatters || (scatterKind != LayeredScatterNone && scatterKind != LayeredScatterSimpleVolume);
            result.special =
                result.special || HasLayeredState(slab.state, LayeredStateGlint | LayeredStateSpecularProfile);
            weightSum += slab.weight;
            result.f0 += slab.f0 * slab.weight * LayeredGlintMean(slab);
            result.diffuse += slab.diffuseAlbedo * slab.weight;
            result.emissive += max(closures.items[index].emissive, 0.0) * slab.weight;
            topNormal += placed.bases.normals[LayeredClosureBasis(index)] * slabTopWeight;
            topRoughness += LayeredTopRoughness(slab) * slabTopWeight;
            topWeight += slabTopWeight;
        }
    }

    result.kind =
        result.visibleCount == 0u ? LayeredKindNone : ChooseLayeredSlabKind(result.only, result.visibleCount);
    if (result.kind == LayeredKindSingle && ChooseLayeredDedicated(result.only) == LayeredDedicatedClearCoat) {
        result.only.state = LayeredClearCoatStoredState(result.only.state);
        result.scatters = false;
        [unroll]
        for (uint storedIndex = 0u; storedIndex < MATERIAL_LAYERED_CLOSURES; ++storedIndex) {
            result.placed.slabs[storedIndex].state =
                LayeredClearCoatStoredState(result.placed.slabs[storedIndex].state);
        }
    }

    // 서로 반대인 법선을 섞으면 0이 된다. 그때는 첫 기저를 쓴다.
    const float lengthSquared = dot(topNormal, topNormal);
    result.topNormal =
        lengthSquared > 1.0e-8 ? topNormal / sqrt(max(lengthSquared, 1.0e-8)) : placed.bases.normals[0];
    result.topRoughness = saturate(topRoughness / max(topWeight, LayeredEpsilon));
    const float3 meanF0 = result.f0 / max(weightSum, LayeredEpsilon);
    result.ambientOcclusion = GBufferAmbientOcclusion(meanF0, saturate(closures.ambientOcclusion));
    return result;
}

// flags는 LayeredFlag* 마커다(산란 마커는 여기서 더한다). noise는 색을 줄일 때 더하는 [0, 1) 화면 노이즈다.
// roughRefraction이면 겉층의 거친 굴절(11.2절)도 저장한다. occlusionCode는 헤더에 담을 값이다
// (LayeredHeader::occlusionCode).
LayeredPixelData PackLayeredClosures(LayeredSurfaceClosures surface, uint flags, float noise, bool roughRefraction,
                                     float occlusionCode) {
    LayeredPixelData data;
    data.words = BeginLayeredWords();
    data.topLayer = 0u;
    data.scatter = uint2(0u, 0u);
    LayeredHeader header;
    header.kind = surface.kind;
    header.flags = flags | (surface.scatters ? LayeredFlagSubsurface : 0u);
    header.occlusionCode = occlusionCode;
    header.closureCount = surface.visibleCount;
    header.basisCount = MATERIAL_LAYERED_BASES;
    header.basisTypes = MATERIAL_LAYERED_BASIS_TANGENTS;
    header.complexPath = surface.special ? LayeredComplexPathSpecialSlab : LayeredComplexPathSlab;
    if (surface.visibleCount != 0u) {
        LayeredTopLayer topLayer;
        topLayer.kind = LayeredTopSurface;
        topLayer.normal = surface.topNormal;
        topLayer.roughness = surface.topRoughness;
        data.topLayer = PackLayeredTopLayer(topLayer);
    }

#if MATERIAL_LAYERED_COMPLEX
    if (header.kind == LayeredKindComplex) {
        PackLayeredComplexHeader(data.words, header, surface.placed.bases);
        // 묶는 코드가 길어 펼치지 않는다(closure가 많으면 컴파일이 몇 배 느려진다).
#if MATERIAL_LAYERED_CLOSURES > 1
        [loop]
#else
        [unroll]
#endif
        for (uint packedIndex = 0u; packedIndex < MATERIAL_LAYERED_CLOSURES; ++packedIndex) {
            if (any(surface.placed.slabs[packedIndex].weight > 0.0)) {
                PackLayeredComplexSlab(data.words, surface.placed.slabs[packedIndex], noise);
            }
        }

        const LayeredRoughLayer roughLayer = LayeredRoughLayerOf(surface.placed.root);
        if (roughRefraction && surface.visibleCount > 1u && roughLayer.coverage > 0.0 && roughLayer.deviation > 0.0) {
            data.words.values[0] |= LayeredHeaderRoughRefraction;
            data.scatter.x = PackLayeredRoughLayer(roughLayer);
        }
    } else
#endif
    if (header.kind == LayeredKindSingle) {
        PackLayeredSingle(data.words, header, surface.only, noise);
    } else if (header.kind == LayeredKindSimple) {
        PackLayeredSimple(data.words, header, surface.only, noise);
    }

    return data;
}
