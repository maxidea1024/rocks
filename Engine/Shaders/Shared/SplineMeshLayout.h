// 스플라인 메시 값의 배치다(Docs/Design/Renderer 56.3절). InstanceCustomData 안에 float4로 놓인다.
// HLSL(SplineMeshFormula.rsh)과 C++ 업로드(Renderer SplineMeshValues)가 같은 번호를 쓴다. 배치를
// 바꾸면 56.3절 테이블·셰이더·업로드를 함께 바꾼다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_SPLINE_MESH_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_SPLINE_MESH_CONSTANT inline constexpr rocks::uint32
#endif

// 시작 위치(xyz, cm)와 시작 roll(라디안).
ROCKS_SPLINE_MESH_CONSTANT SplineMeshStartPositionFloat4 = 0;
// 끝 위치와 끝 roll.
ROCKS_SPLINE_MESH_CONSTANT SplineMeshEndPositionFloat4 = 1;
// 시작 접선과, 곡선의 시작에 놓이는 메시 진행 축 값(cm).
ROCKS_SPLINE_MESH_CONSTANT SplineMeshStartTangentFloat4 = 2;
// 끝 접선과, 곡선의 끝까지의 메시 길이(cm, 음수면 거꾸로, 0이면 모두 시작 자리).
ROCKS_SPLINE_MESH_CONSTANT SplineMeshEndTangentFloat4 = 3;
// 단면 배율: 시작 xy, 끝 xy.
ROCKS_SPLINE_MESH_CONSTANT SplineMeshScaleFloat4 = 4;
// 단면 offset(cm): 시작 xy, 끝 xy.
ROCKS_SPLINE_MESH_CONSTANT SplineMeshOffsetFloat4 = 5;
// 위 방향(xyz)과 모드: 진행 축(0–2) + SplineMeshSmoothMode.
ROCKS_SPLINE_MESH_CONSTANT SplineMeshUpFloat4 = 6;
// 휘는 자리의 범위(x 최소, y 최대), Polyte cluster 경계 배율(z), 예약.
ROCKS_SPLINE_MESH_CONSTANT SplineMeshRatioFloat4 = 7;
// Polyte culling의 값(56.10.1절): 거리 배율의 상한(x), 오차 배율(y), 비율에 대한 2차 미분의
// 상한(z, cm), 예약.
ROCKS_SPLINE_MESH_CONSTANT SplineMeshPolyteFloat4 = 8;
// 값 하나의 float4 수다. 같은 배치의 이전 프레임 값이 바로 뒤에 온다.
ROCKS_SPLINE_MESH_CONSTANT SplineMeshFloat4Count = 9;
ROCKS_SPLINE_MESH_CONSTANT SplineMeshElementCount = 18;
// roll, 배율, offset을 smoothstep으로 잇는다.
ROCKS_SPLINE_MESH_CONSTANT SplineMeshSmoothMode = 4;

ROCKS_SHADER_STATIC_ASSERT(SplineMeshElementCount == 2 * SplineMeshFloat4Count,
                           "a spline mesh stores the current and the previous values");

#undef ROCKS_SPLINE_MESH_CONSTANT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
