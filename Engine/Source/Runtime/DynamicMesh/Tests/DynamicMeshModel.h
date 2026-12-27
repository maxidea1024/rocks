#pragma once

#include <Core/Containers/Array.h>
#include <DynamicMesh/DynamicMesh.h>

namespace rocks::dynamic_mesh_test {

// 무작위 편집 시험의 정답이다. 삼각형마다 정점 셋만 들고, 이웃은 물을 때마다 처음부터 센다.
class DynamicMeshModel {
public:
    explicit DynamicMeshModel(Allocator& allocator) noexcept
        : vertices_(allocator), triangles_(allocator) {
    }

    // mesh의 요소를 그대로 옮겨 정답으로 삼는다.
    bool Read(const DynamicMesh& mesh) noexcept;

    void SetVertex(uint32 vertex, bool alive) noexcept;
    // vertices의 첫 값이 InvalidMeshId면 지운 삼각형이다.
    void SetTriangle(uint32 triangle, const MeshIndexTriple& vertices) noexcept;

    // 삼각형이 없는 정점을 지운다. 세 정점만 본다.
    void DropIsolated(const MeshIndexTriple& vertices) noexcept;

    // 두 정점을 함께 쓰는 삼각형 수다. except는 세지 않는다.
    uint32 CountEdgeUses(uint32 a, uint32 b, uint32 except) const noexcept;
    uint32 CountVertexUses(uint32 vertex) const noexcept;

    // 요소와 개수, 경계 모서리의 수가 mesh와 같은지다.
    bool Matches(const DynamicMesh& mesh) const noexcept;

    // 정점마다 둘레 조회(이웃, 삼각형, 경계, 묶음)가 같은지다.
    bool MatchesAround(const DynamicMesh& mesh) const noexcept;

    bool IsVertex(uint32 vertex) const noexcept {
        return vertex < vertices_.Size() && vertices_[vertex];
    }

    bool IsTriangle(uint32 triangle) const noexcept {
        return triangle < triangles_.Size() && triangles_[triangle][0] != InvalidMeshId;
    }

    const MeshIndexTriple& Triangle(uint32 triangle) const noexcept {
        return triangles_[triangle];
    }

    uint32 TriangleLimit() const noexcept {
        return static_cast<uint32>(triangles_.Size());
    }

    uint32 VertexLimit() const noexcept {
        return static_cast<uint32>(vertices_.Size());
    }

private:
    // vertex를 쓰는 삼각형을 모서리로 이어진 묶음으로 나눈 수다.
    uint32 CountFans(uint32 vertex) const noexcept;
    bool MatchesVertex(const DynamicMesh& mesh, uint32 vertex) const noexcept;

    Array<bool> vertices_;
    Array<MeshIndexTriple> triangles_;
};

} // namespace rocks::dynamic_mesh_test
