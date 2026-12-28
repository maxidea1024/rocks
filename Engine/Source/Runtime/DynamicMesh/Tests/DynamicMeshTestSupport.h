#pragma once

#include <Base/InitializerList.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <DynamicMesh/DynamicMesh.h>

// DynamicMesh 시험이 함께 쓰는 메시와 비교 함수다(Docs/Design/DynamicMesh 5.8절).
namespace rocks::dynamic_mesh_test {

// CheckMesh가 맞다고 하는지다. 아니면 어긋난 규칙을 시험 실패로 남긴다.
bool IsSound(const DynamicMesh& mesh) noexcept;

// 번호, 위치, 이웃이 모두 같은지다. 고리의 차례는 보지 않는다.
bool IsSameMesh(const DynamicMesh& left, const DynamicMesh& right) noexcept;

// 켜 둔 층과 값, 원소 번호가 모두 같은지다. 두 메시의 요소가 같을 때만 부른다.
bool IsSameAttributes(const DynamicMesh& left, const DynamicMesh& right) noexcept;

// 정점을 더한다. 실패하면 시험 실패로 남긴다.
uint32 AddPoint(DynamicMesh& mesh, double x, double y, double z) noexcept;
// 삼각형을 더한다. 실패하면 시험 실패로 남기고 InvalidMeshId다.
uint32 AddFace(DynamicMesh& mesh, uint32 a, uint32 b, uint32 c) noexcept;

// XY 평면의 격자다. 정점 (x, y)의 번호는 y * (columns + 1) + x다. 앞면은 +Z다.
void BuildGrid(DynamicMesh& mesh, uint32 columns, uint32 rows) noexcept;

// 바깥이 앞면인 사면체다. 정점 0은 원점이고 1–3은 X·Y·Z 축 위다.
void BuildTetrahedron(DynamicMesh& mesh) noexcept;

// 바깥이 앞면인 팔면체다. 정점 0이 위, 1이 아래, 2–5가 둘레다.
void BuildOctahedron(DynamicMesh& mesh) noexcept;

// 정점 0 둘레의 부채꼴이다. 둘레 정점은 1부터이고 closed면 원판이다.
void BuildFan(DynamicMesh& mesh, uint32 triangles, bool closed) noexcept;

} // namespace rocks::dynamic_mesh_test
