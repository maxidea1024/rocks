#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

// 삼각형과 정점의 순서를 GPU cache에 맞춘다(Docs/Design/Polyte 2.1절).
namespace rocks {

// 쓰이지 않는 정점의 새 번호다.
inline constexpr uint32 MeshVertexUnused = NumericLimits<uint32>::Max();

// 정점마다 위치가 bit까지 같은 첫 정점의 번호를 쓴다(+0과 −0은 같다). 속성이 달라 나뉜 정점을
// 하나로 볼 때 쓴다. 오류: 크기가 다르거나 유한하지 않은 위치면 InvalidArgument.
ROCKS_MESHREDUCTION_API Result<void> FindSharedPositions(Span<const Vec3> positions,
                                                         Span<uint32> firstVertex) noexcept;

// 삼각형 순서를 바꿔 방금 변환한 정점을 다시 쓰게 한다. 삼각형 집합과 감는 방향은 같다. 섹션이
// 여럿이면 섹션마다 부른다. 오류: index 수가 3의 배수가 아니거나 index가 vertexCount 이상이면
// InvalidArgument. 임시 메모리가 모자라면 Fatal이다.
ROCKS_MESHREDUCTION_API Result<void> OptimizeTriangleOrder(Span<uint32> indices,
                                                           uint32 vertexCount) noexcept;

// 처음 쓰이는 순서로 정점 번호를 다시 매긴다. newIndex는 정점 수만큼이고, 옛 번호 자리에 새 번호나
// MeshVertexUnused를 받는다. 반환: 쓰이는 정점 수. 정점 배열과 index는 호출자가 옮긴다.
// 오류: index가 newIndex.Size() 이상이면 InvalidArgument.
//
// 사용 예:
//   auto used = BuildVertexFetchOrder(indices, newIndex);
//   for (uint32& index : indices) { index = newIndex[index]; }
//   for (usize old = 0; old < newIndex.Size(); ++old) {
//       if (newIndex[old] != MeshVertexUnused) { packed[newIndex[old]] = positions[old]; }
//   }
ROCKS_MESHREDUCTION_API Result<uint32> BuildVertexFetchOrder(Span<const uint32> indices,
                                                             Span<uint32> newIndex) noexcept;

} // namespace rocks
