// 머티리얼의 closure 여럿을 다층 표면 화소 데이터로 묶는다(Docs/Design/LayeredSurface 8.9절 — UE
// SubstrateExport.ush). closure마다 slab을 만들고, 연산 트리(CombineMaterialLayeredClosures)로 무게를 정하고,
// 보이는 것만 저장한다. 생성 원문 뒤에 include한다.
//
// 사용 예(base pass PS):
//   LayeredMaterialClosures closures = (LayeredMaterialClosures)0;
//   closures.ambientOcclusion = 1.0;
//   EvaluateMaterialLayeredClosures(inputs, closures);
//   const LayeredClosurePixel layered = LayeredPixelFromClosures(closures, frame, flags, noise, roughRefraction);
#pragma once

#include "/Engine/Private/Layered/LayeredClosurePlacement.rsh"
#include "/Engine/Private/Layered/LayeredRoughRefraction.rsh"
#include "/Engine/Private/Layered/LayeredSurfaceFromAttributes.rsh"

struct LayeredClosurePixel {
    LayeredPixelData data;
    // closure마다의 값 × 무게의 합이다. 확산색과 F0는 Unlit 보기 모드가 쓴다.
    float3 emissive;
    float3 diffuse;
    float3 f0;
};

// flags는 LayeredFlag* 표지다(산란 표지는 여기서 더한다). noise는 색을 줄일 때 더하는 [0, 1) 화면 노이즈다.
// roughRefraction이면 겉층의 거친 굴절(11.2절)도 저장한다.
LayeredClosurePixel LayeredPixelFromClosures(LayeredMaterialClosures closures, LayeredClosureFrame frame, uint flags,
                                             float noise, bool roughRefraction) {
    LayeredClosurePixel result;
    result.data.words = BeginLayeredWords();
    result.data.topLayer = 0u;
    result.data.scatter = uint2(0u, 0u);
    result.emissive = float3(0.0, 0.0, 0.0);
    result.diffuse = float3(0.0, 0.0, 0.0);
    result.f0 = float3(0.0, 0.0, 0.0);
    const PlacedLayeredClosures placed = PlaceLayeredClosures(closures, frame);

    // 보이는 closure를 세고 평균 값을 모은다. 하나만 보이면 only가 그것이다.
    LayeredSlab only = placed.slabs[0];
    uint visibleCount = 0u;
    bool scatters = false;
    bool special = false;
    float3 weightSum = float3(0.0, 0.0, 0.0);
    float3 topNormal = float3(0.0, 0.0, 0.0);
    float topRoughness = 0.0;
    float topWeight = 0.0;
    [unroll]
    for (uint placedIndex = 0u; placedIndex < MATERIAL_LAYERED_CLOSURES; ++placedIndex) {
        const LayeredSlab slab = placed.slabs[placedIndex];
        const float slabTopWeight = placed.topWeights[placedIndex];
        const bool visible = any(slab.weight > 0.0);
        if (visible) {
            only = slab;
            visibleCount += 1u;
            const uint scatterKind = LayeredScatterKind(slab.state);
            scatters = scatters || (scatterKind != LayeredScatterNone && scatterKind != LayeredScatterSimpleVolume);
            special = special || HasLayeredState(slab.state, LayeredStateGlint | LayeredStateSpecularProfile);
            weightSum += slab.weight;
            result.f0 += slab.f0 * slab.weight * LayeredGlintMean(slab);
            result.diffuse += slab.diffuseAlbedo * slab.weight;
            result.emissive += max(closures.items[placedIndex].emissive, 0.0) * slab.weight;
            topNormal += placed.bases.normals[LayeredClosureBasis(placedIndex)] * slabTopWeight;
            topRoughness += LayeredTopRoughness(slab) * slabTopWeight;
            topWeight += slabTopWeight;
        }
    }

    const float3 meanF0 = result.f0 / max(weightSum, LayeredEpsilon);
    LayeredHeader header;
    header.kind = visibleCount == 0u ? LayeredKindNone : ChooseLayeredSlabKind(only, visibleCount);
    header.flags = flags | (scatters ? LayeredFlagSubsurface : 0u);
    header.ambientOcclusion = GBufferAmbientOcclusion(meanF0, saturate(closures.ambientOcclusion));
    header.closureCount = visibleCount;
    header.basisCount = MATERIAL_LAYERED_BASES;
    header.basisTypes = MATERIAL_LAYERED_BASIS_TANGENTS;
    header.complexPath = special ? LayeredComplexPathSpecialSlab : LayeredComplexPathSlab;
    if (visibleCount != 0u) {
        LayeredTopLayer topLayer;
        topLayer.kind = LayeredTopSurface;
        // 서로 반대인 법선을 섞으면 0이 된다. 그때는 첫 기저를 쓴다.
        const float lengthSquared = dot(topNormal, topNormal);
        topLayer.normal =
            lengthSquared > 1.0e-8 ? topNormal / sqrt(max(lengthSquared, 1.0e-8)) : placed.bases.normals[0];
        topLayer.roughness = saturate(topRoughness / max(topWeight, LayeredEpsilon));
        result.data.topLayer = PackLayeredTopLayer(topLayer);
    }

#if MATERIAL_LAYERED_COMPLEX
    if (header.kind == LayeredKindComplex) {
        PackLayeredComplexHeader(result.data.words, header, placed.bases);
        // 묶는 코드가 길어 펼치지 않는다(closure가 많으면 컴파일이 몇 배 느려진다).
#if MATERIAL_LAYERED_CLOSURES > 1
        [loop]
#else
        [unroll]
#endif
        for (uint packedIndex = 0u; packedIndex < MATERIAL_LAYERED_CLOSURES; ++packedIndex) {
            if (any(placed.slabs[packedIndex].weight > 0.0)) {
                PackLayeredComplexSlab(result.data.words, placed.slabs[packedIndex], noise);
            }
        }

        const LayeredRoughLayer roughLayer = LayeredRoughLayerOf(placed.root);
        if (roughRefraction && visibleCount > 1u && roughLayer.coverage > 0.0 && roughLayer.deviation > 0.0) {
            result.data.words.values[0] |= LayeredHeaderRoughRefraction;
            result.data.scatter.x = PackLayeredRoughLayer(roughLayer);
        }
    } else
#endif
    if (header.kind == LayeredKindSingle) {
        PackLayeredSingle(result.data.words, header, only, noise);
    } else if (header.kind == LayeredKindSimple) {
        PackLayeredSimple(result.data.words, header, only, noise);
    }

    return result;
}
