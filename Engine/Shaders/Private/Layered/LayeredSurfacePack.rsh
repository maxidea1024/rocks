// 다층 표면 화소 데이터를 묶는다(Docs/Design/LayeredSurface 8.2·8.3절 — UE SubstrateExport.ush
// PackSubstrateOut). 단어를 지역 배열에 순서대로 모은다. base pass는 앞 LayeredTargetWords개를 렌더
// 타깃으로, 나머지를 배열 텍스처로 낸다.
//
// 배열 길이는 넣기 전에 ROCKS_LAYERED_SURFACE_WORDS로 정한다(머티리얼의 uintPerPixel). 번역기가 센
// 수와 같으므로 넘치지 않는다.
//
// 사용 예:
//   LayeredWords words = BeginLayeredWords();
//   header.kind = ChooseLayeredSlabKind(slab, 1u);
//   PackLayeredSingle(words, header, slab, noise);
#pragma once

#include "/Engine/Private/Layered/LayeredSurfaceTypes.rsh"

#if !defined(ROCKS_LAYERED_SURFACE_WORDS)
#error ROCKS_LAYERED_SURFACE_WORDS must be the word count of the material
#endif

struct LayeredWords {
    uint values[ROCKS_LAYERED_SURFACE_WORDS];
    uint count;
};

LayeredWords BeginLayeredWords() {
    LayeredWords words;
    [unroll]
    for (uint clearIndex = 0u; clearIndex < ROCKS_LAYERED_SURFACE_WORDS; ++clearIndex) {
        words.values[clearIndex] = 0u;
    }

    words.count = 0u;
    return words;
}

void AppendLayeredWord(inout LayeredWords words, uint value) {
    // 상수 자리에만 쓰게 펼친다(FXC는 구조체 안 배열의 동적 자리 쓰기를 받지 않는다).
    [unroll]
    for (uint slot = 0u; slot < ROCKS_LAYERED_SURFACE_WORDS; ++slot) {
        words.values[slot] = slot == words.count ? value : words.values[slot];
    }

    words.count += 1u;
}

// 이 slab 하나만 보이면 어느 배치로 저장하는지 고른다. 무게가 1이 아니거나 이방성·glint·specular
// profile이 있으면 복합이다(단일은 최상층 데이터의 법선만 쓰므로 접선이 없다).
uint ChooseLayeredSlabKind(LayeredSlab slab, uint visibleClosures) {
    const uint complexBits = LayeredStateAnisotropy | LayeredStateGlint | LayeredStateSpecularProfile;
    const uint singleBits = LayeredStateHaze | LayeredStateF90 | LayeredStateMeanFreePath | LayeredStateFuzz |
                            LayeredStateThin;
    const bool fullWeight = all(slab.weight == float3(1.0, 1.0, 1.0));
    const bool complexSlab = visibleClosures != 1u || !fullWeight || HasLayeredState(slab.state, complexBits);
    const bool singleSlab =
        HasLayeredState(slab.state, singleBits) || LayeredScatterKind(slab.state) != LayeredScatterNone;
    return complexSlab ? LayeredKindComplex : (singleSlab ? LayeredKindSingle : LayeredKindSimple);
}

// 단일 slab이 세 단어로 끝나는 전용 배치다(UE SINGLE_OPTLEGACYMODE_* 선택 순서).
uint ChooseLayeredDedicated(LayeredSlab slab) {
    const uint scatter = LayeredScatterKind(slab.state);
    const bool fuzz = HasLayeredState(slab.state, LayeredStateFuzz);
    const bool thin = HasLayeredState(slab.state, LayeredStateThin);
    uint mode = LayeredDedicatedNone;
    if (HasLayeredState(slab.state, LayeredStateHaze) && slab.simpleClearCoat) {
        mode = LayeredDedicatedClearCoat;
    } else if (fuzz && slab.roughness == slab.fuzzRoughness && scatter == LayeredScatterNone) {
        mode = LayeredDedicatedCloth;
    } else if (scatter == LayeredScatterTwoSidedWrap && !fuzz && !thin) {
        mode = LayeredDedicatedTwoSidedWrap;
    } else if (scatter == LayeredScatterWrap && !fuzz && !thin) {
        mode = LayeredDedicatedWrap;
    } else if (scatter == LayeredScatterProfile && !fuzz && !thin) {
        mode = LayeredDedicatedProfile;
    }

    return mode;
}

// clear coat 전용 배치가 저장하지 않는 기능(산란, fuzz, F90, 얇은 면)을 뺀 state다. 화소를 다시 읽는 조명과 base pass의
// 구운 조명이 같은 표면을 보게 한다.
uint LayeredClearCoatStoredState(uint state) {
    const uint dropped = LayeredStateMeanFreePath | LayeredStateFuzz | LayeredStateF90 | LayeredStateThin;
    return WithLayeredScatterKind(state, LayeredScatterNone) & ~dropped;
}

uint PackLayeredHeaderCommon(LayeredHeader header) {
    return (header.kind & LayeredKindMask) | (header.flags & LayeredFlagMask) |
           (EncodeUnorm(header.occlusionCode, 8u) << LayeredOcclusionShift);
}

// 확산색 20 bit와 F0 하위 12 bit다.
uint PackDiffuseAndF0Low(uint diffuseCode, uint f0Code) {
    return diffuseCode | ((f0Code & LayeredF0LowMask) << LayeredColorBits);
}

void PackSlabCore(inout LayeredWords words, LayeredSlab slab, float noise) {
    const uint f0Code = EncodeColor776(slab.f0, noise);
    AppendLayeredWord(words, PackDiffuseAndF0Low(EncodeColor776(slab.diffuseAlbedo, noise), f0Code));
    AppendLayeredWord(words, (f0Code >> LayeredF0LowBits) | (EncodeUnorm(slab.roughness, 8u) << 8) |
                                 (EncodeUnorm(slab.anisotropy * 0.5 + 0.5, 8u) << 16) |
                                 (EncodeUnorm(slab.phaseAnisotropy * 0.5 + 0.5, 8u) << 24));
}

void PackSlabFeatures(inout LayeredWords words, LayeredSlab slab, float noise) {
    const uint scatter = LayeredScatterKind(slab.state);
    const bool hasF90 = HasLayeredState(slab.state, LayeredStateF90);
    if (hasF90 || HasLayeredState(slab.state, LayeredStateHaze)) {
        const uint haze = EncodeHaze(slab, slab.hazeRoughness);
        AppendLayeredWord(words, hasF90 ? (haze << 16) | EncodeF90(slab.f90) : haze);
    }

    if (scatter != LayeredScatterNone) {
        const uint profileWord = (slab.scatterProfile & 0xFFu) | (EncodeUnorm(slab.scatterRadius, 8u) << 8) |
                                 (EncodeFloat10(slab.thickness) << 16);
        AppendLayeredWord(words,
                          scatter == LayeredScatterProfile ? profileWord : PackRG11B10Ufloat(slab.meanFreePath));
    }

    if (HasLayeredState(slab.state, LayeredStateFuzz)) {
        AppendLayeredWord(words, EncodeColor776(slab.fuzzColor, noise) |
                                     (EncodeDitheredUnorm(slab.fuzzAmount, 6u, noise) << 20) |
                                     (EncodeDitheredUnorm(slab.fuzzRoughness, 6u, noise) << 26));
    }

    if (HasLayeredState(slab.state, LayeredStateTransmittanceAbove)) {
        AppendLayeredWord(words, EncodeColorAndValue(slab.transmittanceAbove, slab.coverageAbove));
    }

#if LAYERED_SURFACE_GLINT
    if (HasLayeredState(slab.state, LayeredStateGlint)) {
        // UV 24 bit 둘의 남는 자리에 비율 16 bit를 나눠 담는다.
        const uint2 uvCode = EncodeLayeredGlintUv(slab.glintUv);
        const uint densityCode = EncodeUnorm(slab.glintDensity, 16u);
        AppendLayeredWord(words, uvCode.x | ((densityCode & 0xFFu) << 24));
        AppendLayeredWord(words, uvCode.y | ((densityCode >> 8) << 24));
        AppendLayeredWord(words, PackHalf2(slab.glintUvDx));
        AppendLayeredWord(words, PackHalf2(slab.glintUvDy));
    }
#endif
#if LAYERED_SURFACE_SPECULAR_PROFILE
    if (HasLayeredState(slab.state, LayeredStateSpecularProfile)) {
        AppendLayeredWord(words, EncodeUnorm(slab.specularProfile, 8u));
    }
#endif
}

void PackLayeredSimple(inout LayeredWords words, LayeredHeader header, LayeredSlab slab, float noise) {
    const uint f0Code = EncodeColor776(slab.f0, noise);
    AppendLayeredWord(words, PackLayeredHeaderCommon(header) | (EncodeUnorm(slab.roughness, 8u) << 16) |
                                 ((f0Code >> LayeredF0LowBits) << 24));
    AppendLayeredWord(words, PackDiffuseAndF0Low(EncodeColor776(slab.diffuseAlbedo, noise), f0Code));
}

// 전용 배치의 셋째 단어다. 거칠기는 최상층 데이터가 갖는다. clear coat는 최상층 데이터가 두 거칠기를
// 섞은 값을 가지므로 아래층 거칠기를 여기에 둔다.
uint PackDedicatedWord(LayeredSlab slab, uint mode, uint opacityCode) {
    uint word = 0u;
    if (mode == LayeredDedicatedClearCoat) {
        word = EncodeHaze(slab, slab.roughness);
    } else if (mode == LayeredDedicatedCloth) {
        word = PackRGBA8Unorm(float4(slab.fuzzColor, slab.fuzzAmount));
    } else if (mode == LayeredDedicatedProfile) {
        word = (slab.scatterProfile & 0xFFu) | (EncodeUnorm(slab.scatterRadius, 8u) << 8) |
               ((EncodeHaze(slab, slab.hazeRoughness) & 0xFFFFu) << 16);
    } else {
        word = EncodeFloat10(slab.meanFreePath.b) | (EncodeFloat10(slab.meanFreePath.g) << 10) |
               (EncodeFloat10(slab.meanFreePath.r) << 20) | ((opacityCode >> 5) << 30);
    }

    return word;
}

void PackLayeredSingle(inout LayeredWords words, LayeredHeader header, LayeredSlab slab, float noise) {
    const uint mode = ChooseLayeredDedicated(slab);
    const uint common = PackLayeredHeaderCommon(header) | (mode << LayeredDedicatedShift);
    if (mode == LayeredDedicatedNone) {
        // 보이는 closure가 하나이므로 늘 최상층이다(다른 층이 coverage 0으로 빠졌을 수 있다).
        const uint state = slab.state | LayeredStateTopLayer | LayeredStateGreyWeight;
        AppendLayeredWord(words, common | (ExtractBits(state, 0u, LayeredSingleStateBits) << LayeredSingleStateShift));
        PackSlabCore(words, slab, noise);
        slab.state = state & ~LayeredStateTransmittanceAbove;
        PackSlabFeatures(words, slab, noise);
    } else {
        const bool wrap = mode == LayeredDedicatedWrap || mode == LayeredDedicatedTwoSidedWrap;
        const uint opacityCode = wrap ? EncodeUnorm(LayeredWrapOpacity(slab.phaseAnisotropy), 7u) : 0u;
        const uint f0Code = EncodeColor776(slab.f0, noise);
        AppendLayeredWord(words, common | ((opacityCode & 0x1Fu) << LayeredSingleStateShift) |
                                     ((f0Code >> LayeredF0LowBits) << 24));
        AppendLayeredWord(words, PackDiffuseAndF0Low(EncodeColor776(slab.diffuseAlbedo, noise), f0Code));
        AppendLayeredWord(words, PackDedicatedWord(slab, mode, opacityCode));
    }
}

// 복합 배치의 머리와 공유 기저다. 이어서 보이는 closure마다 PackLayeredComplexSlab을 부른다.
void PackLayeredComplexHeader(inout LayeredWords words, LayeredHeader header, LayeredBases bases) {
    AppendLayeredWord(words, PackLayeredHeaderCommon(header) | (header.closureCount << LayeredClosureCountShift) |
                                 (header.basisCount << LayeredBasisCountShift) |
                                 (header.basisTypes << LayeredBasisTypesShift) |
                                 (header.complexPath << LayeredComplexPathShift));
    [unroll]
    for (uint basisIndex = 0u; basisIndex < LayeredMaxBases; ++basisIndex) {
        const bool hasTangent = ((header.basisTypes >> basisIndex) & 1u) == LayeredBasisTangent;
        const float3 normal = bases.normals[basisIndex];
        if (basisIndex < header.basisCount) {
            AppendLayeredWord(words, hasTangent ? EncodeNormalTangent(normal, bases.tangents[basisIndex])
                                                : EncodeNormal32(normal));
        }
    }
}

void PackLayeredComplexSlab(inout LayeredWords words, LayeredSlab slab, float noise) {
    const bool grey = slab.weight.r == slab.weight.g && slab.weight.g == slab.weight.b;
    const bool covered = any(slab.transmittanceAbove < float3(1.0, 1.0, 1.0));
    const uint weightCode = grey ? EncodeFloat10(slab.weight.r) : 0u;
    uint state = slab.state & ~(LayeredStateGreyWeight | LayeredStateTransmittanceAbove);
    state = state | (grey ? LayeredStateGreyWeight : 0u) | (covered ? LayeredStateTransmittanceAbove : 0u);
    slab.state = InsertBits(state, weightCode, LayeredStateWeightShift, LayeredStateWeightBits);
    AppendLayeredWord(words, slab.state);
    if (!grey) {
        AppendLayeredWord(words, PackRG11B10Ufloat(slab.weight));
    }

    PackSlabCore(words, slab, noise);
    PackSlabFeatures(words, slab, noise);
}

void PackLayeredEye(inout LayeredWords words, LayeredHeader header, LayeredEye eye) {
    AppendLayeredWord(words, PackLayeredHeaderCommon(header) | (EncodeUnorm(eye.irisMask, 8u) << 16) |
                                 (EncodeUnorm(eye.irisDistance, 8u) << 24));
    AppendLayeredWord(words, EncodeColorAndValue(eye.diffuseAlbedo, eye.roughness));
    const uint2 iris = QuantizeOctahedral(eye.irisNormal, 8u);
    const uint2 plane = QuantizeOctahedral(eye.irisPlaneNormal, 8u);
    AppendLayeredWord(words, iris.x | (iris.y << 8) | (plane.x << 16) | (plane.y << 24));
}

void PackLayeredHair(inout LayeredWords words, LayeredHeader header, LayeredHair hair) {
    AppendLayeredWord(words, PackLayeredHeaderCommon(header));
    AppendLayeredWord(words, EncodeColorAndValue(hair.baseColor, hair.roughness));
    AppendLayeredWord(words,
                      PackRGBA8Unorm(float4(hair.scatter, hair.specular, hair.backlit, hair.complexTransmittance)));
}

void PackLayeredToon(inout LayeredWords words, LayeredHeader header, LayeredToon toon) {
    AppendLayeredWord(words, PackLayeredHeaderCommon(header) | (EncodeUnorm(toon.roughness, 8u) << 16) |
                                 (EncodeUnorm(toon.specular, 8u) << 24));
    AppendLayeredWord(words, EncodeColorAndValue(toon.baseColor, toon.metallic));
    AppendLayeredWord(words, toon.pattern);
}

void PackLayeredWater(inout LayeredWords words, LayeredHeader header, LayeredWater water, float noise) {
    const uint colorCode = EncodeColor776(water.baseColor, noise);
    AppendLayeredWord(words, PackLayeredHeaderCommon(header) | (water.separateMainLight ? 0x10000u : 0u) |
                                 (EncodeUnorm(water.roughness, 7u) << 17) | ((colorCode >> LayeredF0LowBits) << 24));
    AppendLayeredWord(words, EncodeSignal776(float3(water.topOpacity, water.metallic, water.specular), noise) |
                                 ((colorCode & LayeredF0LowMask) << LayeredColorBits));
}

uint PackLayeredTopLayer(LayeredTopLayer topLayer) {
    return topLayer.kind | (EncodeUnorm(topLayer.roughness, 8u) << LayeredTopRoughnessShift) |
           (EncodeNormal22(topLayer.normal) << LayeredTopNormalShift);
}

// 산란 데이터 두 단어다. 파랑 MFP는 종류 3 bit 자리를 내느라 가수 1 bit를 버린다(UE와 같다).
uint2 PackLayeredScatter(LayeredScatter scatter) {
    uint word = 0u;
    if (scatter.kind == LayeredScatterProfile) {
        word = (EncodeUnorm(scatter.radius, 8u) << 16) | ((scatter.profile & 0xFFu) << 24);
    } else if (scatter.kind == LayeredScatterWrap || scatter.kind == LayeredScatterTwoSidedWrap) {
        word = EncodeUnorm(scatter.wrapOpacity, 8u) << 8;
    } else {
        word = (EncodeFloat10(scatter.meanFreePath.r) << 22) | (EncodeFloat10(scatter.meanFreePath.g) << 12) |
               ((EncodeFloat10(scatter.meanFreePath.b) & 0x3FEu) << 2);
    }

    return uint2(word | scatter.kind, EncodeColorAndValue(scatter.baseColor, 0.0));
}
