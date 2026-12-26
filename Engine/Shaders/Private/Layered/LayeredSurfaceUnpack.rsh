// 다층 표면 화소 데이터를 푼다(Docs/Design/LayeredSurface 8.2절 — UE Substrate.ush
// UnpackSubstrateHeaderIn·UnpackSubstrateBSDFIn). closure마다 길이가 다르므로 순서대로만 읽는다.
//
// 넣기 전에 단어 하나를 읽는 함수를 정의한다:
//   uint LoadLayeredWord(uint2 pixel, uint index);
//
// 사용 예:
//   LayeredReader reader = BeginLayeredReader(pixel);
//   const LayeredPixel surface = ReadLayeredHeader(reader);
//   for (uint index = 0u; index < surface.header.closureCount; ++index) {
//       const LayeredSlab slab = ReadLayeredSlab(reader, surface, topLayer.roughness);
//   }
#pragma once

#include "/Engine/Private/Layered/LayeredSurfaceTypes.rsh"

struct LayeredReader {
    uint2 pixel;
    uint next;
};

struct LayeredPixel {
    LayeredHeader header;
    // 머리 단어와 첫 공유 기저의 자리다.
    uint headerWord;
    uint firstBasis;
};

LayeredReader BeginLayeredReader(uint2 pixel) {
    LayeredReader reader;
    reader.pixel = pixel;
    reader.next = 0u;
    return reader;
}

uint ReadLayeredWord(inout LayeredReader reader) {
    const uint word = LoadLayeredWord(reader.pixel, reader.next);
    reader.next += 1u;
    return word;
}

LayeredPixel ReadLayeredHeader(inout LayeredReader reader) {
    LayeredPixel surface;
    const uint word = ReadLayeredWord(reader);
    surface.headerWord = word;
    surface.firstBasis = reader.next;
    surface.header.kind = word & LayeredKindMask;
    surface.header.flags = word & LayeredFlagMask;
    surface.header.ambientOcclusion = DecodeUnorm(ExtractBits(word, LayeredOcclusionShift, 8u), 8u);
    // 복합이 아니면 closure가 하나다(빈 화소는 없다).
    surface.header.closureCount = surface.header.kind == LayeredKindNone ? 0u : 1u;
    surface.header.basisCount = 0u;
    surface.header.basisTypes = 0u;
    surface.header.complexPath = LayeredComplexPathSlab;
    if (surface.header.kind == LayeredKindComplex) {
        surface.header.closureCount = ExtractBits(word, LayeredClosureCountShift, LayeredClosureCountBits);
        surface.header.basisCount = ExtractBits(word, LayeredBasisCountShift, LayeredBasisCountBits);
        surface.header.basisTypes = ExtractBits(word, LayeredBasisTypesShift, LayeredBasisTypesBits);
        surface.header.complexPath = ExtractBits(word, LayeredComplexPathShift, LayeredComplexPathBits);
        reader.next += surface.header.basisCount;
    }

    return surface;
}

// 복합 화소의 공유 기저다. 접선을 저장하지 않은 기저는 법선에서 만든 접선을 준다.
void LoadLayeredBasis(uint2 pixel, LayeredPixel surface, uint basisIndex, out float3 normal, out float3 tangent) {
    const uint word = LoadLayeredWord(pixel, surface.firstBasis + basisIndex);
    if (((surface.header.basisTypes >> basisIndex) & 1u) == LayeredBasisTangent) {
        DecodeNormalTangent(word, normal, tangent);
    } else {
        float3 bitangent = float3(0.0, 1.0, 0.0);
        normal = DecodeNormal32(word);
        BuildOrthonormalBasis(normal, tangent, bitangent);
    }
}

void DecodeDiffuseAndF0(inout LayeredSlab slab, uint word, uint f0High) {
    slab.diffuseAlbedo = DecodeColor776(word & LayeredColorMask);
    slab.f0 = DecodeColor776((word >> LayeredColorBits) | (f0High << LayeredF0LowBits));
}

void DecodeHaze(inout LayeredSlab slab, uint word) {
    slab.hazeRoughness = DecodeUnorm(word & 0xFFu, 8u);
    slab.hazeWeight = DecodeUnorm((word >> 8) & 0x7Fu, 7u);
    slab.simpleClearCoat = (word & 0x8000u) != 0u;
    slab.clearCoatBottomNormal =
        float2(DecodeUnorm((word >> 16) & 0xFFu, 8u), DecodeUnorm((word >> 24) & 0xFFu, 8u));
}

void ReadSlabCore(inout LayeredReader reader, inout LayeredSlab slab) {
    const uint colors = ReadLayeredWord(reader);
    const uint values = ReadLayeredWord(reader);
    DecodeDiffuseAndF0(slab, colors, values & 0xFFu);
    slab.roughness = DecodeUnorm((values >> 8) & 0xFFu, 8u);
    slab.anisotropy = DecodeUnorm((values >> 16) & 0xFFu, 8u) * 2.0 - 1.0;
    slab.phaseAnisotropy = DecodeUnorm(values >> 24, 8u) * 2.0 - 1.0;
}

void ReadSlabFeatures(inout LayeredReader reader, inout LayeredSlab slab) {
    const uint scatter = LayeredScatterKind(slab.state);
    const bool hasF90 = HasLayeredState(slab.state, LayeredStateF90);
    if (hasF90 || HasLayeredState(slab.state, LayeredStateHaze)) {
        const uint hazeWord = ReadLayeredWord(reader);
        if (hasF90) {
            slab.f90 = DecodeF90(hazeWord & 0xFFFFu);
            // 아래층 법선은 함께 저장하지 못한다(없음 = 부호 128).
            DecodeHaze(slab, (hazeWord >> 16) | 0x80800000u);
        } else {
            DecodeHaze(slab, hazeWord);
        }
    }

    if (scatter != LayeredScatterNone) {
        const uint scatterWord = ReadLayeredWord(reader);
        if (scatter == LayeredScatterProfile) {
            slab.scatterProfile = scatterWord & 0xFFu;
            slab.scatterRadius = DecodeUnorm((scatterWord >> 8) & 0xFFu, 8u);
            slab.thickness = DecodeFloat10(scatterWord >> 16);
        } else {
            slab.meanFreePath = UnpackRG11B10Ufloat(scatterWord);
        }
    }

    if (HasLayeredState(slab.state, LayeredStateFuzz)) {
        const uint fuzzWord = ReadLayeredWord(reader);
        slab.fuzzColor = DecodeColor776(fuzzWord & LayeredColorMask);
        slab.fuzzAmount = DecodeUnorm((fuzzWord >> 20) & 0x3Fu, 6u);
        slab.fuzzRoughness = DecodeUnorm(fuzzWord >> 26, 6u);
    }

    if (HasLayeredState(slab.state, LayeredStateTransmittanceAbove)) {
        const float4 above = DecodeColorAndValue(ReadLayeredWord(reader));
        slab.transmittanceAbove = above.rgb;
        slab.coverageAbove = above.a;
    }

#if LAYERED_SURFACE_GLINT
    if (HasLayeredState(slab.state, LayeredStateGlint)) {
        const uint glintX = ReadLayeredWord(reader);
        const uint glintY = ReadLayeredWord(reader);
        slab.glintUv = DecodeLayeredGlintUv(uint2(glintX, glintY) & 0xFFFFFFu);
        slab.glintDensity = DecodeUnorm((glintX >> 24) | ((glintY >> 24) << 8), 16u);
        slab.glintUvDx = UnpackHalf2(ReadLayeredWord(reader));
        slab.glintUvDy = UnpackHalf2(ReadLayeredWord(reader));
    }
#endif
#if LAYERED_SURFACE_SPECULAR_PROFILE
    if (HasLayeredState(slab.state, LayeredStateSpecularProfile)) {
        slab.specularProfile = DecodeUnorm(ReadLayeredWord(reader) & 0xFFu, 8u);
    }
#endif
}

// 전용 배치의 셋째 단어다. slab.roughness는 부르는 쪽이 최상층 데이터의 값으로 채워 둔다.
void DecodeDedicatedWord(inout LayeredSlab slab, uint mode, uint headerWord, uint word) {
    if (mode == LayeredDedicatedClearCoat) {
        const float coatRoughness = slab.roughness;
        DecodeHaze(slab, word);
        slab.roughness = slab.hazeRoughness;
        slab.hazeRoughness = coatRoughness;
        slab.state |= LayeredStateHaze;
    } else if (mode == LayeredDedicatedCloth) {
        const float4 fuzz = UnpackRGBA8Unorm(word);
        slab.fuzzColor = fuzz.rgb;
        slab.fuzzAmount = fuzz.a;
        slab.fuzzRoughness = slab.roughness;
        slab.state |= LayeredStateFuzz;
    } else if (mode == LayeredDedicatedProfile) {
        slab.scatterProfile = word & 0xFFu;
        slab.scatterRadius = DecodeUnorm((word >> 8) & 0xFFu, 8u);
        DecodeHaze(slab, (word >> 16) | 0x80800000u);
        slab.state = WithLayeredScatterKind(slab.state, LayeredScatterProfile) | LayeredStateMeanFreePath |
                     LayeredStateHaze;
    } else {
        const uint opacityCode = ExtractBits(headerWord, LayeredSingleStateShift, 5u) | ((word >> 30) << 5);
        slab.meanFreePath = float3(DecodeFloat10(word >> 20), DecodeFloat10(word >> 10), DecodeFloat10(word));
        slab.phaseAnisotropy = saturate(1.0 - DecodeUnorm(opacityCode, 7u));
        slab.state = WithLayeredScatterKind(slab.state, mode == LayeredDedicatedTwoSidedWrap
                                                            ? LayeredScatterTwoSidedWrap
                                                            : LayeredScatterWrap) |
                     LayeredStateMeanFreePath;
    }
}

// 다음 slab closure 하나를 읽는다. 단순·단일·복합 화소에서만 부른다. topRoughness는 최상층 데이터의
// 거칠기다(단일 전용 배치가 쓴다).
LayeredSlab ReadLayeredSlab(inout LayeredReader reader, LayeredPixel surface, float topRoughness) {
    LayeredSlab slab = DefaultLayeredSlab();
    if (surface.header.kind == LayeredKindComplex) {
        slab.state = ReadLayeredWord(reader);
        if (HasLayeredState(slab.state, LayeredStateGreyWeight)) {
            const float grey = DecodeFloat10(slab.state >> LayeredStateWeightShift);
            slab.weight = float3(grey, grey, grey);
        } else {
            slab.weight = UnpackRG11B10Ufloat(ReadLayeredWord(reader));
        }

        ReadSlabCore(reader, slab);
        ReadSlabFeatures(reader, slab);
    } else if (surface.header.kind == LayeredKindSingle) {
        const uint mode = ExtractBits(surface.headerWord, LayeredDedicatedShift, LayeredDedicatedBits);
        if (mode == LayeredDedicatedNone) {
            slab.state = ExtractBits(surface.headerWord, LayeredSingleStateShift, LayeredSingleStateBits);
            ReadSlabCore(reader, slab);
            ReadSlabFeatures(reader, slab);
        } else {
            const uint colorWord = ReadLayeredWord(reader);
            DecodeDiffuseAndF0(slab, colorWord, surface.headerWord >> 24);
            slab.roughness = topRoughness;
            DecodeDedicatedWord(slab, mode, surface.headerWord, ReadLayeredWord(reader));
        }
    } else {
        DecodeDiffuseAndF0(slab, ReadLayeredWord(reader), surface.headerWord >> 24);
        slab.roughness = DecodeUnorm((surface.headerWord >> 16) & 0xFFu, 8u);
    }

    return slab;
}

LayeredEye ReadLayeredEye(inout LayeredReader reader, LayeredPixel surface) {
    LayeredEye eye;
    const float4 color = DecodeColorAndValue(ReadLayeredWord(reader));
    const uint normals = ReadLayeredWord(reader);
    eye.diffuseAlbedo = color.rgb;
    eye.roughness = color.a;
    eye.irisMask = DecodeUnorm((surface.headerWord >> 16) & 0xFFu, 8u);
    eye.irisDistance = DecodeUnorm(surface.headerWord >> 24, 8u);
    eye.irisNormal = DequantizeOctahedral(uint2(normals & 0xFFu, (normals >> 8) & 0xFFu), 8u);
    eye.irisPlaneNormal = DequantizeOctahedral(uint2((normals >> 16) & 0xFFu, normals >> 24), 8u);
    return eye;
}

LayeredHair ReadLayeredHair(inout LayeredReader reader) {
    LayeredHair hair;
    const float4 color = DecodeColorAndValue(ReadLayeredWord(reader));
    const float4 values = UnpackRGBA8Unorm(ReadLayeredWord(reader));
    hair.baseColor = color.rgb;
    hair.roughness = color.a;
    hair.scatter = values.r;
    hair.specular = values.g;
    hair.backlit = values.b;
    hair.complexTransmittance = values.a;
    return hair;
}

LayeredToon ReadLayeredToon(inout LayeredReader reader, LayeredPixel surface) {
    LayeredToon toon;
    const float4 color = DecodeColorAndValue(ReadLayeredWord(reader));
    toon.baseColor = color.rgb;
    toon.metallic = color.a;
    toon.roughness = DecodeUnorm((surface.headerWord >> 16) & 0xFFu, 8u);
    toon.specular = DecodeUnorm(surface.headerWord >> 24, 8u);
    toon.pattern = ReadLayeredWord(reader);
    return toon;
}

LayeredWater ReadLayeredWater(inout LayeredReader reader, LayeredPixel surface) {
    LayeredWater water;
    const uint word = ReadLayeredWord(reader);
    const float3 values = DecodeSignal776(word & LayeredColorMask);
    water.baseColor = DecodeColor776((word >> LayeredColorBits) | ((surface.headerWord >> 24) << LayeredF0LowBits));
    water.roughness = DecodeUnorm((surface.headerWord >> 17) & 0x7Fu, 7u);
    water.topOpacity = values.r;
    water.metallic = values.g;
    water.specular = values.b;
    water.separateMainLight = (surface.headerWord & 0x10000u) != 0u;
    return water;
}

LayeredTopLayer UnpackLayeredTopLayer(uint word) {
    LayeredTopLayer topLayer;
    topLayer.kind = word & 3u;
    topLayer.roughness = DecodeUnorm((word >> LayeredTopRoughnessShift) & 0xFFu, 8u);
    topLayer.normal = DecodeNormal22(word >> LayeredTopNormalShift);
    return topLayer;
}

LayeredScatter UnpackLayeredScatter(uint2 words) {
    LayeredScatter scatter;
    scatter.kind = words.x & 7u;
    scatter.baseColor = DecodeColorAndValue(words.y).rgb;
    scatter.meanFreePath = float3(0.0, 0.0, 0.0);
    scatter.wrapOpacity = 0.0;
    scatter.radius = 0.0;
    scatter.profile = 0u;
    if (scatter.kind == LayeredScatterProfile) {
        scatter.radius = DecodeUnorm((words.x >> 16) & 0xFFu, 8u);
        scatter.profile = words.x >> 24;
    } else if (scatter.kind == LayeredScatterWrap || scatter.kind == LayeredScatterTwoSidedWrap) {
        scatter.wrapOpacity = DecodeUnorm((words.x >> 8) & 0xFFu, 8u);
    } else {
        scatter.meanFreePath = float3(DecodeFloat10(words.x >> 22), DecodeFloat10(words.x >> 12),
                                      DecodeFloat10((words.x >> 2) & 0x3FEu));
    }

    return scatter;
}
