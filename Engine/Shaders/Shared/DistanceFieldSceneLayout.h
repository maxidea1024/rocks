// 장면 거리장 표의 배치다(Docs/Design/Renderer 37.5b절 3.4). 채우는 쪽은
// MeshDistanceFieldStreaming(에셋)과 DistanceFieldScene(객체), 읽는 쪽은
// DistanceField/DistanceFieldSceneCommon.rsh다. 칸은 모두 float이고 정수는 정수값 float이다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_DISTANCE_FIELD_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_DISTANCE_FIELD_CONSTANT inline constexpr rocks::uint32
#endif

// ---- atlas: brick 8³ voxel이 X·Y로 128개씩 놓이고 번호는 X가 가장 빠르다 ----
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldAtlasBricksPerAxis = 128u;
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldBrickSize = 8u;
// 이웃 brick과 겹치지 않는 voxel 수다(마지막 면은 이웃의 첫 면과 같다).
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldUniqueBrickSize = 7u;
// 표면에서 먼 칸의 값이다.
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldEmptyBrick = ~0u;

// ---- 에셋 표: 에셋마다 mip 셋이고 거친 것이 먼저다(올라오지 않은 mip의 칸은 0) ----
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldAssetMips = 3;
// 칸 수(xyz)와 올라온 mip 수(w — mip마다 같다)다.
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldAssetMipCells = 0;
// 상자 공간 위치 → 칸 좌표의 배율(xyz)과 칸 값 표의 시작(w)이다.
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldAssetMipScale = 1;
// 그 더함수(xyz)와 상자 공간의 부호화 폭(w)이다.
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldAssetMipAdd = 2;
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldAssetMipFloat4Count = 3;
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldAssetFloat4Count = 9;

// ---- 객체 표 ----
// 중심 상위(xyz)와 플래그(w)다. 상대 world는 중심 상위가 원점이다.
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldObjectCenterHigh = 0;
// 중심 하위(xyz)와 경계 구 반지름(w)이다.
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldObjectCenterLow = 1;
// world AABB 반 크기(xyz)와 GPU Scene 행(w — 없으면 −1)이다.
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldObjectExtent = 2;
// 상대 world → 상자 공간(열마다 float4 — dot(칸, float4(p, 1)))이다.
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldObjectWorldToVolume = 3;
// 상자 공간 → 상대 world(열마다 float4)다.
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldObjectVolumeToWorld = 6;
// 상자 공간 반 크기(xyz)와 표면 넓힘(w — 음수면 거의 양면)이다.
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldObjectVolumeExtent = 9;
// 최소·최대 그리기 거리의 제곱(xy), 에셋 번호(z), 자기 그림자를 드리우지 않는 거리(w, cm)다.
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldObjectDrawDistance = 10;
// 상자 공간 → world의 축 배율(xyz)과 그 최솟값(w)이다.
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldObjectVolumeScale = 11;
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldObjectFloat4Count = 12;

// ---- 장면 행 → 객체 번호의 표: 거리장 객체가 없는 행의 값이다 ----
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldNoObject = ~0u;

// ---- 객체 플래그(UE와 같은 값, 4는 비어 있다) ----
// 자주 움직인다(움직일 수 있는 인스턴스).
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldObjectOftenMoving = 1u;
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldObjectCastShadow = 2u;
// 발광 광원이다(RD3이 채운다).
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldObjectEmissiveLight = 8u;
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldObjectVisible = 16u;
// 숨어도 간접 조명에 기여한다.
ROCKS_DISTANCE_FIELD_CONSTANT DistanceFieldObjectIndirectWhileHidden = 32u;

ROCKS_SHADER_STATIC_ASSERT(DistanceFieldAssetFloat4Count ==
                               DistanceFieldAssetMips * DistanceFieldAssetMipFloat4Count,
                           "asset rows hold every mip");

#undef ROCKS_DISTANCE_FIELD_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
