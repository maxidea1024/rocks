#pragma once

#include "MeshDrawGeometry.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::editor {

// 클릭한 광선에서 이만큼(cm) 안에 있는 변을 고른다(UE WorldSpaceMinClickDistance).
inline constexpr double MeshEdgePickDistance = 10.0;

// 변을 찾는 광선이다. 메시 공간이고 cm다.
struct MeshEdgePickRay {
    Ray<double> ray{};
    // 원근이면 삼각형의 앞뒤를 눈 자리로, 직교면 광선 방향으로 가린다.
    bool perspective = true;
    Vec3d eye{};
};

// 광선에 가장 가까운 변과 같은 자리에 놓인 변들을 out에 채운다(앞 내용은 버린다). 뒤나 옆을 보이는
// 삼각형의 변과 길이가 없는 변은 후보가 아니다. 거리가 같으면(직교에서 겹쳐 보이는 변) 눈에 가까운
// 것이다. twoSided는 섹션마다 양면 머티리얼인지이고, 짧으면 나머지는
// 단면이다. 찾지 못하면 out은 빈다. 오류: 할당 실패.
//
// 사용 예:
//   Array<MeshEdge> picked(allocator);
//   if (FindMeshEdges(geometry, twoSided, ray, picked)) { selection.Toggle(picked.View()); }
Result<void> FindMeshEdges(const MeshDrawGeometry& geometry, Span<const bool> twoSided,
                           const MeshEdgePickRay& ray, Array<MeshEdge>& out) noexcept;

// 고른 변들이다. 겹치지 않는다. 메시나 LOD가 바뀌면 번호의 뜻이 달라지므로 비운다. 소유 스레드
// 전용이다.
class MeshEdgeSelection final {
public:
    explicit MeshEdgeSelection(Allocator& allocator) noexcept : edges_(allocator) {
    }

    Span<const MeshEdge> Edges() const noexcept {
        return edges_.View();
    }

    bool Contains(const MeshEdge& edge) const noexcept;

    // 고르지 않은 것을 더한다. 오류: 할당 실패(그대로다).
    Result<void> Add(Span<const MeshEdge> edges) noexcept;
    // 첫 변을 골랐으면 모두 빼고, 아니면 모두 더한다. 오류: 할당 실패(그대로다).
    Result<void> Toggle(Span<const MeshEdge> edges) noexcept;
    void Clear() noexcept {
        edges_.Clear();
    }

private:
    Array<MeshEdge> edges_;
};

} // namespace rocks::editor
