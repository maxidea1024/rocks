#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MeshOperations/MeshElementKind.h>
#include <MeshOperations/MeshSelectionAction.h>

namespace rocks {

class DynamicMesh;

// 메시에서 고른 정점, 모서리, 면이다(Docs/Design/MeshModeling 7.2–7.3절 — UE
// FGroupTopologySelection과 UPolygonSelectionMechanic의 넓히기). 한 번에 한 종류만 고른다. 실패한
// 함수는 고른 것을 그대로 둔다.
//
// 사용 예(누른 면을 더하고 한 겹 넓힌 뒤 그 정점을 모은다):
//   MeshElementSelection selection(allocator);
//   (void)selection.Combine(MeshSelectionAction::Add, MeshElementKind::Triangle, {&hit, 1});
//   if (auto grown = selection.Grow(mesh); !grown) { return grown; }
//   if (auto read = selection.CollectVertices(mesh, vertices); !read) { return read; }
//
// 메시의 이웃이 바뀌면 비우고 다시 고른다. 한 번에 한 스레드만 쓴다.
class ROCKS_MESHOPERATIONS_API MeshElementSelection {
public:
    explicit MeshElementSelection(Allocator& allocator) noexcept : ids_(allocator) {
    }

    MeshElementKind Kind() const noexcept {
        return kind_;
    }
    // 작은 번호가 먼저다. 다음에 고칠 때까지 유효하다.
    Span<const uint32> Ids() const noexcept {
        return ids_.View();
    }
    bool IsEmpty() const noexcept {
        return ids_.IsEmpty();
    }
    bool Contains(MeshElementKind kind, uint32 id) const noexcept;
    bool Equals(const MeshElementSelection& other) const noexcept;

    void Clear() noexcept {
        ids_.Clear();
    }
    Result<void> CopyFrom(const MeshElementSelection& other) noexcept;
    // ids로 바꾼다. 차례와 겹침은 상관없다. 오류: 할당 실패.
    Result<void> Set(MeshElementKind kind, Span<const uint32> ids) noexcept;
    // ids를 합친다. 고른 것이 비었으면 kind가 새 종류다. 오류: 고른 것이 있는데 Replace가 아니고
    // 종류가 다르면 InvalidArgument, 할당 실패.
    Result<void> Combine(MeshSelectionAction action, MeshElementKind kind,
                         Span<const uint32> ids) noexcept;

    // 고른 요소의 정점을 겹치지 않게 작은 번호부터 vertices에 채운다. 오류: 할당 실패.
    Result<void> CollectVertices(const DynamicMesh& mesh, Array<uint32>& vertices) const noexcept;
    // 고른 요소의 정점 가운데 메시의 가장자리에 있거나, 둘레에 고르지 않은 같은 종류의 요소가 있는
    // 것이다. 오류: 할당 실패.
    Result<void> CollectBorder(const DynamicMesh& mesh, Array<uint32>& vertices) const noexcept;

    // 경계에 닿은 요소를 더한다. 오류: 할당 실패.
    Result<void> Grow(const DynamicMesh& mesh) noexcept;
    // 경계에 닿은 요소를 뺀다. 오류: 할당 실패.
    Result<void> Shrink(const DynamicMesh& mesh) noexcept;
    // 고른 것과 이어진 조각 전부로 넓힌다. 면은 모서리를, 모서리는 정점을 나눠 쓰면 이어졌다.
    // 오류: 할당 실패.
    Result<void> Flood(const DynamicMesh& mesh) noexcept;
    // 종류를 바꾼다. 정점으로는 고른 요소의 정점 모두, 모서리와 면으로는 정점이 모두 골라진
    // 것만이다. 오류: 할당 실패.
    Result<void> Convert(const DynamicMesh& mesh, MeshElementKind kind) noexcept;

private:
    MeshElementKind kind_ = MeshElementKind::Vertex;
    Array<uint32> ids_;
};

} // namespace rocks
