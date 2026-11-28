#include "FbxSmoothing.h"

namespace rocks::fbx {
namespace {

// 같은 정점의 양쪽 코너가 별도 normal 인덱스를 써도 방향이 같을 수 있다.
bool SameNormal(const ufbx_vertex_vec3& normals, uint32 a, uint32 b) noexcept {
    if (normals.indices[a] == normals.indices[b]) {
        return true;
    }

    const auto first = ufbx_vec3_normalize(ufbx_get_vertex_vec3(&normals, a));
    const auto second = ufbx_vec3_normalize(ufbx_get_vertex_vec3(&normals, b));
    const double x = first.x - second.x;
    const double y = first.y - second.y;
    const double z = first.z - second.z;
    constexpr double NormalDifferenceSquared = 1.e-8;
    return x * x + y * y + z * z <= NormalDifferenceSquared;
}

} // namespace

Result<void> FbxSmoothing::Build(const ufbx_mesh& mesh) noexcept {
    mesh_ = nullptr;
    if (auto sized = topology_.TryResize(mesh.num_indices); !sized) {
        return sized;
    }

    // ufbx는 winding 변환 때 edges의 시작·끝 코너도 다시 대응시킨다.
    // 최종 topology의 edge는 원본 ByEdge 배열 번호, face는 ByPolygon 배열 번호다.
    if (!topology_.IsEmpty()) {
        ufbx_compute_topology(&mesh, topology_.Data(), topology_.Size());
    }

    mesh_ = &mesh;
    return Result<void>::Success();
}

bool FbxSmoothing::IsHard(uint32 index) const noexcept {
    const auto& edge = topology_[index];
    if (edge.twin == UFBX_NO_INDEX || (edge.flags & UFBX_TOPO_NON_MANIFOLD) != 0) {
        return true;
    }

    const auto& other = topology_[edge.twin];
    const auto& mesh = *mesh_;
    if (mesh.face_hole.count && mesh.face_hole[other.face]) {
        return true;
    }

    const bool hasEdge = edge.edge < mesh.edge_smoothing.count;
    const bool hasGroups = edge.face < mesh.face_smoothing_groups.count &&
                           other.face < mesh.face_smoothing_groups.count;
    if (hasEdge) {
        if (!mesh.edge_smoothing[edge.edge]) {
            return true;
        }
    } else if (hasGroups) {
        if ((mesh.face_smoothing_groups[edge.face] & mesh.face_smoothing_groups[other.face]) == 0) {
            return true;
        }
    }

    // 별도 코너 법선이 있는 경우 양 끝 중 하나만 갈라져도 그 하드 엣지를 보존한다.
    // 생성 법선에는 작성자의 분할 정보가 없다. 평활 정보도 없으면 ufbx의 flat 기본값을 따른다.
    if (mesh.generated_normals || !mesh.vertex_normal.exists) {
        return !hasEdge && !hasGroups;
    }

    // ufbx의 twin은 방향 없는 정점 쌍이다. 감긴 방향이 섞인 원본에서도 같은
    // 컨트롤 포인트끼리 비교해야 서로 다른 정점의 법선을 경계로 오인하지 않는다.
    if (mesh.vertex_indices[index] == mesh.vertex_indices[edge.twin]) {
        return !SameNormal(mesh.vertex_normal, index, edge.twin) ||
               !SameNormal(mesh.vertex_normal, edge.next, other.next);
    }

    return !SameNormal(mesh.vertex_normal, index, other.next) ||
           !SameNormal(mesh.vertex_normal, edge.next, edge.twin);
}

} // namespace rocks::fbx
