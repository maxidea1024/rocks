// 스플라인 메시 정점 입력 타입 SplineMesh의 원문이다(Docs/Design/Renderer 56.5절). 정적 메시 원문과 같은 계약 함수를
// 주고 위치와 tangent 기저를 곡선을 따라 휜다(STATIC_MESH_SPLINE — SplineMeshDeform.rsh). 정점 stream은 정적 메시와
// 같다. 정점 입력 축 셰이더는 /Engine/Generated/VertexInput.rsh로 이 파일을 받는다.
// 첫 include(VERTEX_INPUT_DECLARE_SUPPLY)는 공급 기능만 정한다 — 이 정점 입력은 더하는 기능이 없다(53.13절 4.2).
#if !defined(VERTEX_INPUT_DECLARE_SUPPLY)
#pragma once

#define STATIC_MESH_SPLINE 1
#include "/Engine/Private/VertexInput/StaticMeshVertexInput.rsh"
#endif
