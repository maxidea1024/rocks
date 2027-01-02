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
        : nodes_(allocator), triangles_(allocator), clusters_(allocator) {
    }

    // positions(정점 번호로 찾는다)에 놓은 mesh로 짓는다. positions는 Nearest를 부르는 동안
    // 그대로여야 한다. 오류: 할당 실패.
    Result<void> Build(const DynamicMesh& mesh, Span<const Vec3d> positions) noexcept;
    // 가장 가까운 점이다. 삼각형이 없으면 point다.
    Vec3d Nearest(const Vec3d& point) const noexcept;

    // Winding을 쓸 수 있게 한다. Build 뒤에 부른다. 오류: 할당 실패.
    Result<void> PrepareWinding() noexcept;
    // 면이 point를 감싼 횟수다(winding number — UE TFastWindingTree). 겉이 밖을 보는 닫힌 면의 안은
    // 1, 밖은 0이고, 구멍이 있으면 그 사이의 값이 이어진다. 먼 면은 묶어서 어림한다.
    double Winding(const Vec3d& point) const noexcept;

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

    // 가지 하나의 면들을 멀리서 본 것이다.
    struct Cluster {
        // 겉을 향한 넓이 벡터의 합이다.
        Vec3d area;
        Vec3d center;
        double size = 0.0;
        // 이보다 가까우면 어림하지 않는다.
        double nearSquared = 0.0;
    };

    void Fit(Node& node) const noexcept;
    uint32 Split(const Node& node, uint32 depth) noexcept;

    Array<Node> nodes_;
    Array<Face> triangles_;
    // nodes_와 같은 차례다. PrepareWinding 전에는 비어 있다.
    Array<Cluster> clusters_;
};

} // namespace rocks
