#pragma once

#include <DynamicMesh/DynamicMesh.h>

namespace rocks::detail {

// 검사(DynamicMeshCheck.cpp), 법선 계산(MeshNormals.cpp), 저장(DynamicMeshWrite.cpp,
// DynamicMeshRead.cpp), 시험이 메시의 저장소를 직접 본다.
struct DynamicMeshAccess {
    using Vertex = DynamicMesh::Vertex;
    using Edge = DynamicMesh::Edge;
    using Triangle = DynamicMesh::Triangle;
    using Element = MeshOverlayBase::Element;

    static constexpr uint32 OverlaySlots = MeshAttributes::OverlaySlots;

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

    static const auto& Elements(const MeshOverlayBase& overlay) noexcept {
        return overlay.elements_;
    }

    static uint32 ComponentCount(const MeshOverlayBase& overlay) noexcept {
        return overlay.componentCount_;
    }

    static float* Components(MeshOverlayBase& overlay, uint32 element) noexcept {
        return overlay.MutableComponents(element);
    }

    static const float* Components(const MeshOverlayBase& overlay, uint32 element) noexcept {
        return overlay.Components(element);
    }

    static auto& Corners(MeshOverlayBase& overlay) noexcept {
        return overlay.corners_;
    }

    static const auto& Corners(const MeshOverlayBase& overlay) noexcept {
        return overlay.corners_;
    }

    static auto& Values(MeshTriangleLayer& layer) noexcept {
        return layer.values_;
    }

    static auto& Values(MeshVertexLayer& layer) noexcept {
        return layer.values_;
    }

    // slot의 뜻은 MeshAttributes의 같은 이름과 같다. 없는 층이면 nullptr이다.
    static MeshOverlayBase* OverlayAt(MeshAttributes& attributes, uint32 slot) noexcept {
        return attributes.OverlayAt(slot);
    }

    static const MeshOverlayBase* OverlayAt(const MeshAttributes& attributes,
                                            uint32 slot) noexcept {
        return attributes.OverlayAt(slot);
    }

    static MeshTriangleLayer* TriangleLayerAt(MeshAttributes& attributes, uint32 slot) noexcept {
        return attributes.TriangleLayerAt(slot);
    }

    static const MeshTriangleLayer* TriangleLayerAt(const MeshAttributes& attributes,
                                                    uint32 slot) noexcept {
        return attributes.TriangleLayerAt(slot);
    }

    // 번호가 이 값 미만인 자리를 모두 잡는다.
    static MeshEditStatus ReserveLimits(DynamicMesh& mesh, usize vertexLimit, usize edgeLimit,
                                        usize triangleLimit) noexcept {
        return mesh.ReserveLimits(vertexLimit, edgeLimit, triangleLimit);
    }

    static MeshEditStatus ReserveElementIds(MeshOverlayBase& overlay, usize limit) noexcept {
        return overlay.ReserveElementIds(limit);
    }
};

} // namespace rocks::detail
