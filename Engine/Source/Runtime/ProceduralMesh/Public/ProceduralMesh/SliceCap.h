#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Result.h>
#include <ProceduralMesh/ProceduralMeshSection.h>
#include <ProceduralMesh/SectionSliceEdge.h>
#include <ProceduralMesh/SliceCapReport.h>

namespace rocks {

// SliceSection이 모은 선으로 닫힌 다각형을 찾아 section 뒤에 자른 면을 더한다(UE
// SliceProceduralMesh의 cap 부분 — Docs/Design/DynamicMesh 3.5절). 면은 평면 뒤쪽을 본다(남은
// 조각의 바깥). 안에 든 다각형은 구멍이 되고, 구멍 안의 다각형은 다시 채운다. UV0은 평면 위의
// 자리를 64 cm로 나눈 값이다.
//
// edges: 끝점의 자리가 같은 선을 잇고, 짝이 없는 끝점은 0.01 cm 안에서 짝을 찾는다. 차례는 가리지
// 않는다. 방향은 한 점에 선이 넷 이상 모일 때 어느 쪽이 속인지 정하는 데 쓴다. 모두 같은 쪽으로
// 돌면 되고, 모두 거꾸로여도 결과가 같다.
// report: 메운 수와 버린 수. 버린 것이 있어도 나머지를 더하고 성공이다.
//
// 오류: 단위가 아닌 평면 법선·유한하지 않은 선은 InvalidArgument, 정점 번호가 uint32를 넘으면
// Overflow, 할당 실패 OutOfMemory. 실패하면 section과 report는 그대로다.
//
// 사용 예:
//   const usize firstVertex = kept.vertices.Size();
//   const usize firstIndex = kept.indices.Size();
//   SliceCapReport report;
//   if (auto made = AppendSliceCap(edges.View(), plane, kept, report); !made) { return made; }
//   if (auto made = AppendFlippedCap(kept, firstVertex, firstIndex, other); !made) { return made; }
ROCKS_PROCEDURALMESH_API Result<void> AppendSliceCap(Span<const SectionSliceEdge> edges,
                                                     const Plane<double>& plane,
                                                     ProceduralMeshSection& section,
                                                     SliceCapReport& report) noexcept;

// from의 firstVertex·firstIndex부터 끝까지를 뒤집어 to 뒤에 더한다(반대쪽 조각의 자른 면). 법선을
// 뒤집고 삼각형 차례를 바꾼다. 접선 방향은 두고 flipBitangent를 바꾸므로 UV와 normal map의 방향이
// 맞는다.
//
// 오류: 범위 밖 시작 번호·firstVertex보다 앞의 정점을 쓰는 삼각형은 InvalidArgument, 정점 번호가
// uint32를 넘으면 Overflow, 할당 실패 OutOfMemory. 실패하면 to는 그대로다. from과 to는 같은
// 구간이어도 된다.
ROCKS_PROCEDURALMESH_API Result<void> AppendFlippedCap(const ProceduralMeshSection& from,
                                                       usize firstVertex, usize firstIndex,
                                                       ProceduralMeshSection& to) noexcept;

} // namespace rocks
