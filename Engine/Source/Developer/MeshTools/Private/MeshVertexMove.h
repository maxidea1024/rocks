#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MeshReduction/MeshVertexOrder.h>
#include <MeshTools/StaticMeshBuilder.h>

// 빌드 결과의 정점을 새 번호로 옮긴다(Docs/Design/MeshAnimationAssets 5.7.3절, 6.5절 18).
namespace rocks::mesh_vertex_move {

// 정점 배열 하나를 새 번호로 옮긴다. newIndex는 BuildVertexFetchOrder의 결과이고 used는 그 반환
// 값이다. 쓰지 않는 정점은 버린다. 채널이 여럿이면 채널마다 정점 수만큼 이어져 있다. 빈 배열은
// 그대로다. 오류: 할당 실패.
template <class T>
Result<void> MoveValues(Array<T>& values, Span<const uint32> newIndex, uint32 used,
                        uint32 channels) noexcept {
    if (values.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<T> moved(values.GetAllocator());
    if (auto resized = moved.TryResize(static_cast<usize>(used) * channels); !resized) {
        return resized;
    }

    const usize vertices = newIndex.Size();
    for (uint32 channel = 0; channel < channels; ++channel) {
        for (usize old = 0; old < vertices; ++old) {
            if (newIndex[old] != MeshVertexUnused) {
                moved[static_cast<usize>(channel) * used + newIndex[old]] =
                    values[channel * vertices + old];
            }
        }
    }

    values = Move(moved);
    return Result<void>::Success();
}

// mesh의 정점 속성, index, 섹션의 정점 범위를 새 번호로 바꾼다. 계약: 속성 배열의 크기가 서로 맞고
// newIndex는 mesh.indices에서 얻었다. 오류: 할당 실패(mesh는 고치던 중일 수 있다).
Result<void> MoveMesh(StaticMeshBuildResult& mesh, Span<const uint32> newIndex,
                      uint32 used) noexcept;

} // namespace rocks::mesh_vertex_move
