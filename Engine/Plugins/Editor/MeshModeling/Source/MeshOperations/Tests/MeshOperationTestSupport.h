#pragma once

#include <Core/Memory/SystemAllocator.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/DynamicMeshCheck.h>
#include <DynamicMesh/MeshAttributes.h>
#include <DynamicMesh/MeshNormals.h>
#include <DynamicMesh/MeshPrimitives.h>
#include <MeshOperations/MeshOperationStop.h>
#include <TestSupport/Test.h>

// 메시 계산 시험이 함께 쓰는 메시다(Docs/Design/MeshModeling 4.4절).
namespace rocks::mesh_operation_test {

class NeverStop final : public MeshOperationStop {
public:
    bool IsRequested() const noexcept override {
        return false;
    }
};

class AlwaysStop final : public MeshOperationStop {
public:
    bool IsRequested() const noexcept override {
        return true;
    }
};

inline bool IsSound(const DynamicMesh& mesh) noexcept {
    MeshCheckIssue issue;
    const auto checked = CheckMesh(mesh, {}, issue);
    return checked.IsOk() && checked.Value();
}

inline bool IsNear(const Vec3d& left, const Vec3d& right, double tolerance = 1.0e-6) noexcept {
    return (left - right).Length() <= tolerance;
}

// XY 평면의 한 칸이 1cm인 격자다. 정점 (x, y)의 번호는 y * (size + 1) + x이고 겉은 +Z다. 층은
// EnableStandardLayers의 것이고 UV는 자리와 같다.
inline bool BuildFlatGrid(DynamicMesh& mesh, uint32 size) noexcept {
    if (!EnableStandardLayers(mesh)) {
        return false;
    }

    for (uint32 y = 0; y <= size; ++y) {
        for (uint32 x = 0; x <= size; ++x) {
            if (!mesh.AddVertex({static_cast<double>(x), static_cast<double>(y), 0.0})) {
                return false;
            }
        }
    }

    for (uint32 y = 0; y < size; ++y) {
        for (uint32 x = 0; x < size; ++x) {
            const uint32 corner = y * (size + 1) + x;
            const uint32 above = corner + size + 1;
            uint32 triangle = InvalidMeshId;
            if (mesh.AddTriangle({{corner, above, corner + 1}}, triangle) != MeshEditStatus::Ok ||
                mesh.AddTriangle({{corner + 1, above, above + 1}}, triangle) !=
                    MeshEditStatus::Ok) {
                return false;
            }
        }
    }

    MeshUvOverlay& uvs = *mesh.Attributes().UvLayer(0);
    if (!uvs.CreatePerVertex()) {
        return false;
    }

    for (const uint32 element : uvs.Elements()) {
        const Vec3d position = mesh.Position(uvs.ElementVertex(element));
        if (uvs.SetValue(element, Vec2(static_cast<float>(position.x),
                                       static_cast<float>(position.y))) != MeshEditStatus::Ok) {
            return false;
        }
    }

    return ComputeVertexNormals(mesh).IsOk();
}

// 부호 있는 부피다. 겉이 밖을 보는 닫힌 면이면 양수다.
inline double Volume(const DynamicMesh& mesh) noexcept {
    double sum = 0.0;
    for (const uint32 triangle : mesh.Triangles()) {
        Vec3d points[3];
        mesh.TrianglePositions(triangle, points);
        sum += Dot(points[0], Cross(points[2], points[1]));
    }

    return sum / 6.0;
}

} // namespace rocks::mesh_operation_test
