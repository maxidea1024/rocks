#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks::mesh_reduction {

// 떨어진 조각의 차례를 섞어 두었다가 줄인 뒤에 되돌린다(Docs/Design/Polyte 2.2절). 조각은 자리가
// 같은 정점으로 이어진 삼각형들이다.
//
// 축소 라이브러리는 오차가 비슷한 모서리를 삼각형의 차례대로 접는다. 크기가 비슷한 카드가 많으면 앞
// 번호의 카드부터 없어져 뒤쪽에만 몰려 남는다. 차례를 섞으면 고르게 남는다.
class MeshPartOrder {
public:
    // 어느 삼각형에도 쓰이지 않는 정점의 조각 번호다.
    static constexpr uint32 NoPart = NumericLimits<uint32>::Max();

    explicit MeshPartOrder(Allocator& allocator) noexcept
        : vertexParts_(allocator), partRanks_(allocator), starts_(allocator), scratch_(allocator) {
    }

    // indices의 삼각형을 섞은 조각 차례로 옮긴다. 한 조각 안의 차례는 그대로다. 조각이 하나면
    // 아무것도 바꾸지 않는다. 같은 입력이면 늘 같은 차례다.
    // 계약: ValidMeshInput(positions, indices). 오류: 할당 실패(indices는 그대로다).
    Result<void> Shuffle(Span<const Vec3> positions, Span<uint32> indices) noexcept;

    // 남은 삼각형을 조각의 처음 차례로 되돌린다. indices는 Shuffle이 섞은 목록에서 삼각형이
    // 없어지거나, 정점이 같은 조각의 다른 정점으로 바뀐 것이다. 섞지 않았으면 아무것도 바꾸지
    // 않는다.
    void Restore(Span<uint32> indices) noexcept;

    // 정점마다의 조각 번호와, 조각마다 섞은 뒤의 차례다. 조각이 하나면 PartRanks가 빈다.
    Span<const uint32> VertexParts() const noexcept {
        return vertexParts_.View();
    }

    Span<const uint32> PartRanks() const noexcept {
        return partRanks_.View();
    }

private:
    Result<void> FindParts(Span<const Vec3> positions, Span<const uint32> indices) noexcept;
    Result<void> ShuffleRanks() noexcept;
    // 삼각형을 조각의 순위대로 놓는다. ranks가 비면 조각의 번호가 순위다.
    void Sort(Span<const uint32> ranks, Span<uint32> indices) noexcept;

    // 번호는 삼각형 목록에 나온 차례다.
    Array<uint32> vertexParts_;
    Array<uint32> partRanks_;
    Array<uint32> starts_;
    Array<uint32> scratch_;
};

} // namespace rocks::mesh_reduction
