#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <MeshOperations/MeshWeightMap.h>

// 정점을 옮기는 계산이 함께 쓰는 함수다. 배열은 모두 정점 번호로 찾고 길이가 VertexIdLimit이다.
namespace rocks {

class DynamicMesh;

namespace mesh_vertex_math {

// 모든 정점의 자리다. 빈 번호는 0이다.
Result<void> ReadPositions(const DynamicMesh& mesh, Array<Vec3d>& positions) noexcept;
// 자리를 쓰고, 법선 층이 있으면 다시 센다. 오류: 유한하지 않은 자리 InvalidArgument(그때까지의
// 정점은 옮긴 뒤다 — 먼저 AreFinite로 본다), allocator 오류.
Result<void> WritePositions(DynamicMesh& mesh, Span<const Vec3d> positions) noexcept;
bool AreFinite(const DynamicMesh& mesh, Span<const Vec3d> positions) noexcept;

// 정점마다 경계면 1이다.
Result<void> MarkBoundary(const DynamicMesh& mesh, Array<uint8>& boundary) noexcept;

// positions에 놓은 메시의 정점 법선이다(넓이와 각의 무게). 넓이가 없으면 0 벡터다.
void ComputeNormals(const DynamicMesh& mesh, Span<const Vec3d> positions,
                    Span<Vec3d> normals) noexcept;

// 이웃의 가운데다. boundaryOnly면 경계인 이웃만 센다. 셀 이웃이 없으면 제자리다.
Vec3d NeighborCenter(const DynamicMesh& mesh, Span<const Vec3d> positions, uint32 vertex,
                     Span<const uint8> boundary, bool boundaryOnly) noexcept;

// 가중치가 0일 때 atZero, 1일 때 atOne인 값이다. 맵이 없으면 atOne이다.
double Weighted(const DynamicMesh& mesh, const MeshWeightMap& map, uint32 vertex, double atZero,
                double atOne) noexcept;

} // namespace mesh_vertex_math

} // namespace rocks
