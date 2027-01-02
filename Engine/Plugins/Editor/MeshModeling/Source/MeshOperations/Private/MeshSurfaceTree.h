#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks {

class DynamicMesh;

// 면 위의 가장 가까운 점을 찾는 상자 트리다(UE FDynamicMeshAABBTree3). 정점이 옮겨질 때마다 다시
// 짓는다.
class MeshSurfaceTree {
public:
    explicit MeshSurfaceTree(Allocator& allocator) noexcept
        : nodes_(allocator), triangles_(allocator) {
    }

    // positions(정점 번호로 찾는다)에 놓은 mesh로 짓는다. positions는 Nearest를 부르는 동안
    // 그대로여야 한다. 오류: 할당 실패.
    Result<void> Build(const DynamicMesh& mesh, Span<const Vec3d> positions) noexcept;
    // 가장 가까운 점이다. 삼각형이 없으면 point다.
    Vec3d Nearest(const Vec3d& point) const noexcept;

private:
    struct Node {
        Vec3d min;
        Vec3d max;
        // 잎이면 triangles_의 시작이고, 아니면 첫 자식이다(둘째는 그 다음 칸).
        uint32 first = 0;
        // 잎의 삼각형 수다. 0이면 잎이 아니다.
        uint32 count = 0;
    };

    struct Face {
        Vec3d corners[3];
        Vec3d center;
    };

    void Fit(Node& node) const noexcept;
    uint32 Split(const Node& node, uint32 depth) noexcept;

    Array<Node> nodes_;
    Array<Face> triangles_;
};

} // namespace rocks
