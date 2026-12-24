#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

// 시뮬레이션 메시의 이웃 정점 표다(Docs/Design/MeshEditor 14.3절 8 — UE FClothMeshPaintAdapter의
// NeighborMap). 천 칠하기의 Smooth·Fill이 쓴다.
//
// 이웃은 같은 삼각형의 다른 두 꼭짓점이고, 삼각형 차례로 처음 나온 순서이며 겹치지 않는다.
//
// 사용 예(고른 천 LOD가 바뀔 때 한 번 만든다):
//   ClothPaintTopology topology(allocator);
//   if (auto built = topology.Build(simMesh.indices.View(), vertexCount); !built) { ... }
//   for (const uint32 neighbor : topology.Neighbors(vertex)) { ... }
//
// 스레드: Build 뒤에는 읽기만 한다(여러 스레드가 함께 읽어도 된다).
class ClothPaintTopology {
public:
    explicit ClothPaintTopology(Allocator& allocator) noexcept
        : offsets_(allocator), neighbors_(allocator) {
    }

    // indices(삼각형 목록)로 표를 만든다. 앞선 표는 바뀐다.
    //
    // 오류: index 수가 3의 배수가 아니거나 번호가 vertexCount 밖이면 InvalidArgument, 할당 실패.
    // 실패하면 앞선 표가 그대로다.
    ROCKS_MESHTOOLS_API Result<void> Build(Span<const uint32> indices, uint32 vertexCount) noexcept;

    uint32 VertexCount() const noexcept {
        return offsets_.IsEmpty() ? 0 : static_cast<uint32>(offsets_.Size() - 1);
    }

    // 정점의 이웃이다. 번호가 표 밖이거나 삼각형이 쓰지 않는 정점이면 빈다.
    Span<const uint32> Neighbors(uint32 vertex) const noexcept {
        if (vertex >= VertexCount()) {
            return {};
        }

        return neighbors_.View().Slice(offsets_[vertex], offsets_[vertex + 1] - offsets_[vertex]);
    }

    // 임시 메모리를 이 allocator에서 받는 칠하기 함수가 쓴다.
    Allocator& GetAllocator() const noexcept {
        return offsets_.GetAllocator();
    }

private:
    // 정점마다 neighbors_의 시작 자리다(길이 = 정점 수 + 1).
    Array<uint32> offsets_;
    Array<uint32> neighbors_;
};

} // namespace rocks
