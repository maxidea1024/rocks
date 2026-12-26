#pragma once

#include <DynamicMesh/DynamicMesh.h>

namespace rocks::detail {

// 검사(DynamicMeshCheck.cpp)와 법선 계산(MeshNormals.cpp), 시험이 메시의 저장소를 직접 본다.
struct DynamicMeshAccess {
    static auto& Vertices(DynamicMesh& mesh) noexcept {
        return mesh.vertices_;
    }

    static const auto& Vertices(const DynamicMesh& mesh) noexcept {
        return mesh.vertices_;
    }

    static auto& Edges(DynamicMesh& mesh) noexcept {
        return mesh.edges_;
    }

    static const auto& Edges(const DynamicMesh& mesh) noexcept {
        return mesh.edges_;
    }

    static auto& Triangles(DynamicMesh& mesh) noexcept {
        return mesh.triangles_;
    }

    static const auto& Triangles(const DynamicMesh& mesh) noexcept {
        return mesh.triangles_;
    }

    static auto& Elements(MeshOverlayBase& overlay) noexcept {
        return overlay.elements_;
    }

    static auto& Corners(MeshOverlayBase& overlay) noexcept {
        return overlay.corners_;
    }

    static const auto& Corners(const MeshOverlayBase& overlay) noexcept {
        return overlay.corners_;
    }
};

} // namespace rocks::detail
