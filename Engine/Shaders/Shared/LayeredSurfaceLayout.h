// 다층 표면(Adaptive 저장)의 화소 데이터 배치 상수다(Docs/Design/LayeredSurface 8.2절 — UE
// SubstrateDefinitions.h, Substrate.ush의 HEADER_*·BSDF_*). 묶기·풀기 셰이더와 C++ 렌더러가 같은
// 값을 쓴다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_LAYERED_UINT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_LAYERED_UINT inline constexpr rocks::uint32
#endif

// 한도다(UE SUBSTRATE_MAX_*).
ROCKS_LAYERED_UINT LayeredMaxClosures = 8;
ROCKS_LAYERED_UINT LayeredMaxOperators = 15;
ROCKS_LAYERED_UINT LayeredMaxBases = 4;
// base pass가 렌더 타깃으로 내는 uint 수다. 그 뒤는 배열 텍스처로 간다.
ROCKS_LAYERED_UINT LayeredTargetWords = 3;
// 화소 데이터 배열 텍스처의 장(Docs/Design/LayeredSurface 8.6절)이다: 단어 0–2, 산란 데이터 두 단어, 단어 3부터.
ROCKS_LAYERED_UINT LayeredScatterSlice = 3;
ROCKS_LAYERED_UINT LayeredExtraWordSlice = 5;
// 구운 조명을 받는 view는 배열 끝에 정적 그림자 채널 넷을 묶은 장 하나를 더 둔다(Docs/Design/Renderer 30.7.6절).
// PS 저장 이미지 view는 렌더 타깃 장을 빼고 이 장부터 본다.
ROCKS_LAYERED_UINT LayeredStorageFirstSlice = 3;
// 산란 데이터 uint 수다.
ROCKS_LAYERED_UINT LayeredScatterWords = 2;
// 화소당 byte 범위다.
ROCKS_LAYERED_UINT LayeredMinBytesPerPixel = 20;
ROCKS_LAYERED_UINT LayeredMaxBytesPerPixel = 256;

// 화소 종류(머리 bit 0–2)다.
ROCKS_LAYERED_UINT LayeredKindNone = 0;
ROCKS_LAYERED_UINT LayeredKindSimple = 1;
ROCKS_LAYERED_UINT LayeredKindSingle = 2;
ROCKS_LAYERED_UINT LayeredKindComplex = 3;
ROCKS_LAYERED_UINT LayeredKindWater = 4;
ROCKS_LAYERED_UINT LayeredKindHair = 5;
ROCKS_LAYERED_UINT LayeredKindEye = 6;
// Toon은 closure가 늘 하나라 복합 배치(UE COMPLEXPATH_MODE_TOON) 대신 단어 셋을 쓴다(Docs/Design/ToonShading
// 결정 TOD2).
ROCKS_LAYERED_UINT LayeredKindToon = 7;
ROCKS_LAYERED_UINT LayeredKindMask = 0x7;

// 머리 표지(bit 3–7)다. 앞 두 bit는 정적 조명 상태다(Docs/Design/Renderer 30.7.6절).
ROCKS_LAYERED_UINT LayeredStaticLightingShift = 3;
ROCKS_LAYERED_UINT LayeredStaticLightingBits = 2;
ROCKS_LAYERED_UINT LayeredStaticLightingNone = 0;
ROCKS_LAYERED_UINT LayeredStaticLightingLightmap = 1;
ROCKS_LAYERED_UINT LayeredStaticLightingVolume = 2;
// 볼륨 라이트맵과 한 점 그림자다.
ROCKS_LAYERED_UINT LayeredStaticLightingVolumeShadow = 3;
ROCKS_LAYERED_UINT LayeredFlagContactShadow = 0x20;
// 자기 전용 물체별 그림자를 받는 화소다(Docs/Design/Renderer 53.3절 — UE capsule 그림자 자리).
ROCKS_LAYERED_UINT LayeredFlagSelfShadowOnly = 0x40;
ROCKS_LAYERED_UINT LayeredFlagSubsurface = 0x80;
ROCKS_LAYERED_UINT LayeredFlagMask = 0xF8;

// 머리의 나머지 칸이다. occlusion은 GBuffer C 알파와 같은 부호의 byte다(구운 조명이 있는 view는 간접 조도 × AO, 아니면 AO).
ROCKS_LAYERED_UINT LayeredOcclusionShift = 8;
ROCKS_LAYERED_UINT LayeredHeaderCommonBits = 16;
ROCKS_LAYERED_UINT LayeredHeaderCommonMask = 0xFFFF;
ROCKS_LAYERED_UINT LayeredClosureCountShift = 16;
ROCKS_LAYERED_UINT LayeredClosureCountBits = 4;
ROCKS_LAYERED_UINT LayeredBasisCountShift = 20;
ROCKS_LAYERED_UINT LayeredBasisCountBits = 3;
ROCKS_LAYERED_UINT LayeredBasisTypesShift = 23;
ROCKS_LAYERED_UINT LayeredBasisTypesBits = 4;
ROCKS_LAYERED_UINT LayeredComplexPathShift = 27;
ROCKS_LAYERED_UINT LayeredComplexPathBits = 2;
// 복합 머리의 표지다: 산란 단어 0에 겉층의 거친 굴절(LayeredRoughRefraction.rsh)이 있다(11.2절).
ROCKS_LAYERED_UINT LayeredHeaderRoughRefraction = 0x20000000;

// closure 조명 PS가 더하는 빛(11.2절)이다: 모두, 거친 굴절 화소의 최상층을 뺀 나머지, 그 최상층만.
ROCKS_LAYERED_UINT LayeredLightAll = 0;
ROCKS_LAYERED_UINT LayeredLightWithoutTop = 1;
ROCKS_LAYERED_UINT LayeredLightTopOnly = 2;

// closure 조명 PS에 묶은 간접광 텍스처의 뜻(14.3절)이다: 화면 간접광과 반사 층이 그리는 closure의
// 것이다.
ROCKS_LAYERED_UINT LayeredIndirectOwnGather = 1;
ROCKS_LAYERED_UINT LayeredIndirectOwnReflection = 2;

// 복합 경로다.
ROCKS_LAYERED_UINT LayeredComplexPathSlab = 0;
ROCKS_LAYERED_UINT LayeredComplexPathSpecialSlab = 1;
ROCKS_LAYERED_UINT LayeredComplexPathToon = 2;

// 단일 slab의 전용 배치(머리 bit 16–18)다. 0이면 상태 11 bit와 기능 단어를 쓴다.
ROCKS_LAYERED_UINT LayeredDedicatedShift = 16;
ROCKS_LAYERED_UINT LayeredDedicatedBits = 3;
ROCKS_LAYERED_UINT LayeredDedicatedNone = 0;
ROCKS_LAYERED_UINT LayeredDedicatedClearCoat = 1;
ROCKS_LAYERED_UINT LayeredDedicatedCloth = 2;
ROCKS_LAYERED_UINT LayeredDedicatedWrap = 3;
ROCKS_LAYERED_UINT LayeredDedicatedProfile = 4;
ROCKS_LAYERED_UINT LayeredDedicatedTwoSidedWrap = 5;
ROCKS_LAYERED_UINT LayeredSingleStateShift = 19;
ROCKS_LAYERED_UINT LayeredSingleStateBits = 11;

// closure 상태 비트다.
ROCKS_LAYERED_UINT LayeredStateAnisotropy = 0x1;
ROCKS_LAYERED_UINT LayeredStateTopLayer = 0x2;
ROCKS_LAYERED_UINT LayeredStateScatterShift = 2;
ROCKS_LAYERED_UINT LayeredStateScatterBits = 3;
ROCKS_LAYERED_UINT LayeredStateGreyWeight = 0x20;
ROCKS_LAYERED_UINT LayeredStateHaze = 0x40;
ROCKS_LAYERED_UINT LayeredStateF90 = 0x80;
ROCKS_LAYERED_UINT LayeredStateMeanFreePath = 0x100;
ROCKS_LAYERED_UINT LayeredStateFuzz = 0x200;
ROCKS_LAYERED_UINT LayeredStateThin = 0x400;
ROCKS_LAYERED_UINT LayeredStateClosureShift = 11;
ROCKS_LAYERED_UINT LayeredStateClosureBits = 3;
ROCKS_LAYERED_UINT LayeredStateBasisShift = 14;
ROCKS_LAYERED_UINT LayeredStateBasisBits = 2;
ROCKS_LAYERED_UINT LayeredStateTransmittanceAbove = 0x10000;
ROCKS_LAYERED_UINT LayeredStateGlint = 0x20000;
ROCKS_LAYERED_UINT LayeredStateSpecularProfile = 0x40000;
ROCKS_LAYERED_UINT LayeredStateWeightShift = 22;
ROCKS_LAYERED_UINT LayeredStateWeightBits = 10;

// closure의 BSDF 종류(상태 bit 11–13)다.
ROCKS_LAYERED_UINT LayeredClosureSlab = 0;
ROCKS_LAYERED_UINT LayeredClosureVolumetricFogCloud = 1;
ROCKS_LAYERED_UINT LayeredClosureUnlit = 2;
ROCKS_LAYERED_UINT LayeredClosureHair = 3;
ROCKS_LAYERED_UINT LayeredClosureWater = 4;
ROCKS_LAYERED_UINT LayeredClosureEye = 5;
ROCKS_LAYERED_UINT LayeredClosureToon = 6;

// 산란 종류(상태 bit 2–4, 산란 데이터 bit 0–2)다.
ROCKS_LAYERED_UINT LayeredScatterNone = 0;
ROCKS_LAYERED_UINT LayeredScatterWrap = 1;
ROCKS_LAYERED_UINT LayeredScatterTwoSidedWrap = 2;
ROCKS_LAYERED_UINT LayeredScatterDiffusion = 3;
ROCKS_LAYERED_UINT LayeredScatterProfile = 4;
ROCKS_LAYERED_UINT LayeredScatterSimpleVolume = 5;
ROCKS_LAYERED_UINT LayeredScatterTransmittanceShadow = 6;

// 공유 기저 종류(머리 basisTypes의 기저마다 1 bit)다.
ROCKS_LAYERED_UINT LayeredBasisNormal = 0;
ROCKS_LAYERED_UINT LayeredBasisTangent = 1;

// 최상층 데이터의 종류(bit 0–1)와 칸이다.
ROCKS_LAYERED_UINT LayeredTopNone = 0;
ROCKS_LAYERED_UINT LayeredTopSurface = 1;
ROCKS_LAYERED_UINT LayeredTopWater = 2;
ROCKS_LAYERED_UINT LayeredTopRoughnessShift = 2;
ROCKS_LAYERED_UINT LayeredTopNormalShift = 10;
ROCKS_LAYERED_UINT LayeredTopNormalBits = 11;

ROCKS_SHADER_STATIC_ASSERT(LayeredScatterSlice == LayeredTargetWords &&
                               LayeredExtraWordSlice == LayeredScatterSlice + LayeredScatterWords,
                           "the scatter slices follow the render target slices");
ROCKS_SHADER_STATIC_ASSERT(LayeredStorageFirstSlice == LayeredTargetWords,
                           "the storage view starts after the render target slices");
ROCKS_SHADER_STATIC_ASSERT(LayeredMaxClosures < (1u << LayeredClosureCountBits),
                           "the closure count fits its header field");
ROCKS_SHADER_STATIC_ASSERT(LayeredMaxBases < (1u << LayeredBasisCountBits),
                           "the basis count fits its header field");
ROCKS_SHADER_STATIC_ASSERT(LayeredMaxBases <= LayeredBasisTypesBits,
                           "every basis has a type bit");
ROCKS_SHADER_STATIC_ASSERT((1u << (LayeredComplexPathShift + LayeredComplexPathBits)) <=
                               LayeredHeaderRoughRefraction,
                           "the rough refraction bit follows the complex path");
ROCKS_SHADER_STATIC_ASSERT(LayeredSingleStateShift + LayeredSingleStateBits <= 32u,
                           "the single slab header fits one word");
ROCKS_SHADER_STATIC_ASSERT(LayeredStateThin == (1u << (LayeredSingleStateBits - 1u)),
                           "the single slab state keeps every bit up to thin");
ROCKS_SHADER_STATIC_ASSERT(LayeredStateWeightShift + LayeredStateWeightBits == 32u,
                           "the grey weight fills the top of the state word");

#undef ROCKS_LAYERED_UINT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
