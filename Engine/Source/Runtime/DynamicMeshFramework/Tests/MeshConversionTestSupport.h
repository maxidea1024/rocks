#pragma once

#include <Base/InitializerList.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/DynamicMeshCheck.h>
#include <MeshSource/MeshSource.h>
#include <MeshSource/MeshSourceValidation.h>
#include <TestSupport/Test.h>

// 메시 변환 시험이 함께 쓰는 메시다(Docs/Design/DynamicMesh 5.8절).
namespace rocks::mesh_conversion_test {

inline bool IsSound(const DynamicMesh& mesh) noexcept {
    MeshCheckIssue issue;
    const auto checked = CheckMesh(mesh, {}, issue);
    return checked.IsOk() && checked.Value();
}

inline bool IsValid(const MeshSource& source) noexcept {
    MeshDiagnostic failure;
    const auto valid = ValidateMeshSource(source, {}, &failure);
    if (!valid) {
        test::RecordFailure(MeshIssueName(failure.issue), __FILE__, __LINE__);
    }

    return valid.IsOk();
}

inline uint32 AddPoint(DynamicMesh& mesh, double x, double y, double z) noexcept {
    const auto added = mesh.AddVertex(Vec3d(x, y, z));
    CHECK(added);
    return added ? added.Value() : InvalidMeshId;
}

inline uint32 AddFace(DynamicMesh& mesh, uint32 a, uint32 b, uint32 c) noexcept {
    uint32 triangle = InvalidMeshId;
    CHECK(mesh.AddTriangle({{a, b, c}}, triangle) == MeshEditStatus::Ok);
    return triangle;
}

// XY 평면의 격자다. 정점 (x, y)의 번호는 y * (columns + 1) + x다. 앞면은 +Z다.
inline void BuildGrid(DynamicMesh& mesh, uint32 columns, uint32 rows) noexcept {
    for (uint32 y = 0; y <= rows; ++y) {
        for (uint32 x = 0; x <= columns; ++x) {
            (void)AddPoint(mesh, x, y, 0);
        }
    }

    for (uint32 y = 0; y < rows; ++y) {
        for (uint32 x = 0; x < columns; ++x) {
            const uint32 corner = y * (columns + 1) + x;
            const uint32 above = corner + columns + 1;
            (void)AddFace(mesh, corner, above, corner + 1);
            (void)AddFace(mesh, corner + 1, above, above + 1);
        }
    }
}

// 정점과 삼각형으로 원본을 만든다. 코너는 삼각형마다 셋이고, 삼각형마다 다각형 하나다. 묶음은
// groups개이고 삼각형 i는 i % groups번 묶음이다.
inline void BuildSource(MeshSource& source, std::initializer_list<Vec3> points,
                        std::initializer_list<MeshIndexTriple> triangles,
                        uint32 groups = 1) noexcept {
    for (const Vec3& point : points) {
        CHECK(source.AddVertex(point));
    }

    for (uint32 group = 0; group < groups; ++group) {
        CHECK(source.AddPolygonGroup());
    }

    uint32 index = 0;
    for (const MeshIndexTriple& triangle : triangles) {
        uint32 corners[3] = {};
        for (uint32 corner = 0; corner < 3; ++corner) {
            corners[corner] = source.AddCorner(triangle[corner]).Value();
            const uint32 a = triangle[corner];
            const uint32 b = triangle[(corner + 1) % 3];
            bool known = a == b;
            for (const MeshEdgeVertices& edge : source.Edges()) {
                known = known || (edge.first == (a < b ? a : b) && edge.second == (a < b ? b : a));
            }

            if (!known) {
                CHECK(source.AddEdge(a, b));
            }
        }

        const auto polygon = source.AddPolygon(corners, index++ % groups);
        CHECK(polygon && source.AddTriangle(corners[0], corners[1], corners[2], polygon.Value()));
    }

    CHECK(IsValid(source));
}

} // namespace rocks::mesh_conversion_test
