#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Result.h>
#include <ProceduralMesh/ProceduralMeshSection.h>
#include <ProceduralMesh/SectionSliceEdge.h>

namespace rocks {

// source를 plane으로 자른다(UE SliceProceduralMesh의 구간 부분 — Docs/Design/DynamicMesh 3.4절).
// 평면 앞쪽(거리 > 0)의 조각이 kept, 나머지가 other다. 두 쪽에 걸친 삼각형은 평면에서 나누고,
// 새 정점의 값은 남는 쪽에서 빠지는 쪽으로 보간한다. collisionEnabled·visible은 두 결과에 옮긴다.
//
// other: 빠지는 조각. nullptr이면 버린다. kept와 다른 구간이어야 한다. 둘 다 source여도 된다.
// edges: 자르며 생긴 선을 뒤에 더한다. AppendSliceCap에 넘기면 잘린 자리를 메운다. 구간 여럿을 같은
// 평면으로 자를 때는 같은 배열에 모은다.
//
// 오류: 단위가 아닌 평면 법선·3의 배수가 아닌 번호 수·범위 밖 번호·유한하지 않은 위치·같은
// kept와 other는 InvalidArgument, 새 정점 번호가 uint32를 넘으면 Overflow, 할당 실패 OutOfMemory.
// 실패하면 출력은 모두 그대로다.
//
// 사용 예(z = 0에서 잘라 위쪽을 남긴다):
//   const Plane<double> plane(Vec3d(0.0, 0.0, 1.0), 0.0);
//   Array<SectionSliceEdge> edges(allocator);
//   auto sliced = SliceSection(section, plane, top, &bottom, edges);
ROCKS_PROCEDURALMESH_API Result<void> SliceSection(const ProceduralMeshSection& source,
                                                   const Plane<double>& plane,
                                                   ProceduralMeshSection& kept,
                                                   ProceduralMeshSection* other,
                                                   Array<SectionSliceEdge>& edges) noexcept;

} // namespace rocks
