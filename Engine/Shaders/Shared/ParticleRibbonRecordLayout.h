// ribbon 입자 묶음 레코드의 배치다(Docs/Design/Renderer 53.13b절 FU13b). 장면 자원 particleData에
// 묶음마다 레코드 하나와 표를 두고, 정점 입력 PlumeRibbon이 읽는다. 앞 네 칸(값 구간·머리·기준점)은
// sprite 레코드(ParticleSpriteRecordLayout.h)와 같은 자리다. 배치를 바꾸면 53.13b절·셰이더·채우기를
// 함께 바꾼다.
#pragma once

#include "ParticleSpriteRecordLayout.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_RIBBON_RECORD_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_RIBBON_RECORD_CONSTANT inline constexpr rocks::uint32
#endif

// ---- 레코드 안 uint4 번호(0–3은 sprite와 같다) ----
// 표의 시작 dword: (순 번호 → 입자 번호, 접선·거리, 순 번호 → 리본 번호, 리본)이다. 리본 번호 표가
// 없으면 ParticleRibbonNoTable이고 모든 순 번호가 리본 0이다.
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonRecordTablesUint4 = 4;
// (단면 정점 시작 dword, 단면 사각형 시작 dword, 사각형 수, 대각선을 바꾸는 첫 사각형)이다.
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonRecordSliceUint4 = 5;
// (UV0 V 배율, UV0 V offset, UV1 V 배율, UV1 V offset)이다.
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonRecordVUint4 = 6;
// 속성 offset 표와 기본값 표다(sprite와 같은 규칙).
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonRecordOffsetsUint4 = 7;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonRecordDefaultsUint4 = 13;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonRecordUint4Count = 34;

ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonNoTable = ~0u;

// ---- 표 원소의 dword 수 ----
// (접선 xyz, 거리)다.
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonTangentWords = 4;
// 리본: U0 (배율, offset, 분포), U1 (배율, offset, 분포), 첫·마지막 순 번호다(UE
// FRibbonMultiRibbonInfoBufferEntry).
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonInfoWords = 8;
// 단면 정점: 위치 xy, 법선 xy, V다.
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonSliceVertexWords = 5;
// 단면 사각형: 정점 둘(하위·상위 16 bit)이다.
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonSlicePairWords = 1;

// ---- 속성 번호(C++ render::RenderRibbonAttribute와 같은 순서) ----
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonAttributePosition = 0;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonAttributeVelocity = 1;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonAttributeWidth = 2;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonAttributeTwist = 3;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonAttributeColor = 4;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonAttributeFacing = 5;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonAttributeNormalizedAge = 6;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonAttributeMaterialRandom = 7;
// dynamic parameter 0–3은 8–11이다.
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonAttributeDynamicParameter = 8;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonAttributeDistanceFromStart = 12;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonAttributeU0Override = 13;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonAttributeV0RangeOverride = 14;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonAttributeU1Override = 15;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonAttributeV1RangeOverride = 16;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonAttributePreviousPosition = 17;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonAttributePreviousWidth = 18;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonAttributePreviousTwist = 19;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonAttributePreviousFacing = 20;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonAttributeCount = 21;

// ---- 플래그(1·2는 sprite의 local 공간·정밀 이동과 같다) ----
// 단면 위쪽을 법선으로 쓴다(UE UseGeometryNormals).
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonFlagGeometryNormals = 4u;
// 카메라 반대쪽을 보는 법선을 뒤집는다(UE ShouldFlipNormalToView).
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonFlagFlipNormalToView = 8u;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonFacingShift = 8;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonFacingMask = 3u;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonU0DistributionShift = 10;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonU1DistributionShift = 12;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonDistributionMask = 3u;

// ---- 방식 값(C++ enum과 같다) ----
// UE ENiagaraRibbonFacingMode.
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonFacingScreen = 0;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonFacingCustom = 1;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonFacingCustomSide = 2;
// UE ENiagaraRibbonUVDistributionMode.
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonUniformDistribution = 0;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonLengthDistribution = 1;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonTiledDistribution = 2;
ROCKS_RIBBON_RECORD_CONSTANT ParticleRibbonTiledFromStartDistribution = 3;

ROCKS_SHADER_STATIC_ASSERT(ParticleRibbonRecordOffsetsUint4 +
                                   (ParticleRibbonAttributeCount + 3) / 4 ==
                               ParticleRibbonRecordDefaultsUint4,
                           "the ribbon offset table must end where the default table starts");
ROCKS_SHADER_STATIC_ASSERT(ParticleRibbonRecordDefaultsUint4 + ParticleRibbonAttributeCount ==
                               ParticleRibbonRecordUint4Count,
                           "the ribbon record must end with the default table");

#undef ROCKS_RIBBON_RECORD_CONSTANT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
