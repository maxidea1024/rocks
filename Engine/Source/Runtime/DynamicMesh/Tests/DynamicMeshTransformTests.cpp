// 메시를 변환으로 옮기는 시험이다(Docs/Design/DynamicMesh 6.3절).
#include "DynamicMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/RandomStream.h>
#include <DynamicMesh/MeshNormals.h>
#include <DynamicMesh/MeshTangents.h>
#include <DynamicMesh/MeshTransform.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace dynamic_mesh_transform_tests_file {

using namespace rocks::dynamic_mesh_test;

constexpr float Tolerance = 1.0e-4f;

Transform MakeTransform(const Vec3d& scale) noexcept {
    const Vec3d axis = Vec3d(1.0, 2.0, 3.0).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
    return Transform(Quatd::FromUnitAxisAngle(axis, 0.7), Vec3d(10.0, -20.0, 30.0), scale);
}

// 면마다 법선이 따로이고, UV와 접선이 있는 팔면체다.
void BuildShaded(DynamicMesh& mesh) noexcept {
    BuildOctahedron(mesh);
    CHECK(ComputeNormalsByAngle(mesh, 0.0));
    CHECK(mesh.Attributes().SetUvLayerCount(1));
    MeshUvOverlay& uv = *mesh.Attributes().UvLayer(0);
    CHECK(uv.CreatePerVertex());
    RandomStream random(7);
    for (const uint32 element : uv.Elements()) {
        const Vec2 value(static_cast<float>(random.NextDouble01()),
                         static_cast<float>(random.NextDouble01()));
        CHECK(uv.SetValue(element, value) == MeshEditStatus::Ok);
    }

    CHECK(ComputeTangents(mesh));
}

bool IsNear(const DynamicMesh& left, const DynamicMesh& right) noexcept {
    if (left.VertexIdLimit() != right.VertexIdLimit() ||
        left.TriangleIdLimit() != right.TriangleIdLimit()) {
        return false;
    }

    for (const uint32 vertex : left.Vertices()) {
        if (!left.Position(vertex).Equals(right.Position(vertex), 1.0e-9)) {
            return false;
        }
    }

    for (const uint32 triangle : left.Triangles()) {
        if (!(left.TriangleVertices(triangle) == right.TriangleVertices(triangle))) {
            return false;
        }
    }

    const MeshNormalOverlay& normals = *left.Attributes().Normals();
    for (const uint32 element : normals.Elements()) {
        if (!normals.GetValue(element).Equals(right.Attributes().Normals()->GetValue(element),
                                              Tolerance)) {
            return false;
        }
    }

    const MeshTangentOverlay& tangents = *left.Attributes().Tangents();
    for (const uint32 element : tangents.Elements()) {
        const Vec4 a = tangents.GetValue(element);
        const Vec4 b = right.Attributes().Tangents()->GetValue(element);
        if (!Vec3(a.x, a.y, a.z).Equals(Vec3(b.x, b.y, b.z), Tolerance) || a.w != b.w) {
            return false;
        }
    }

    return true;
}

// morph의 차이는 위치와 함께 돌고 늘어난다. 옮기기는 더하지 않는다.
TEST(DynamicMeshTransform_MorphsFollowTheShape) {
    for (const Vec3d& scale : {Vec3d(1, 1, 1), Vec3d(2, 0.5, 3), Vec3d(-2, 0.5, 3)}) {
        const Transform transform = MakeTransform(scale);
        SystemAllocator allocator;
        DynamicMesh mesh(allocator);
        BuildOctahedron(mesh);
        REQUIRE(mesh.Attributes().AddMorphLayer("Smile"));
        MeshMorphLayer& morph = *mesh.Attributes().MorphLayer(0);
        const Vec3 delta(1, 2, -3);
        REQUIRE(morph.Set(2, delta) == MeshEditStatus::Ok);
        const Vec3d end = mesh.Position(2) + Vec3d(delta);
        REQUIRE(TransformMesh(mesh, transform));
        const Vec3d moved = mesh.Position(2) + Vec3d(morph.Get(2));
        CHECK(moved.Equals(transform.TransformPoint(end), 1.0e-5) && morph.Get(3) == Vec3());
        REQUIRE(InverseTransformMesh(mesh, transform));
        CHECK(morph.Get(2).Equals(delta, Tolerance));
    }
}

// 옮긴 메시의 값이 옮긴 모양에서 새로 계산한 값과 같은지다. 부호의 여덟 가지를 모두 본다.
TEST(DynamicMeshTransform_ValuesMatchTheMovedShape) {
    for (uint32 signs = 0; signs < 8; ++signs) {
        const Transform transform = MakeTransform(Vec3d(
            (signs & 1) != 0 ? -2.0 : 2.0, (signs & 2) != 0 ? -0.5 : 0.5, signs & 4 ? -3.0 : 3.0));
        SystemAllocator allocator;
        DynamicMesh before(allocator);
        BuildShaded(before);
        DynamicMesh moved(allocator);
        REQUIRE(moved.CopyFrom(before));
        REQUIRE(TransformMesh(moved, transform));
        CHECK(IsSound(moved));
        for (const uint32 vertex : before.Vertices()) {
            CHECK(moved.Position(vertex) == transform.TransformPoint(before.Position(vertex)));
        }

        const Vec3d center = transform.TransformPoint(Vec3d());
        for (const uint32 triangle : moved.Triangles()) {
            const Vec3d face = moved.TriangleNormal(triangle);
            // 겉이 겉으로 남는다.
            CHECK(Dot(face, moved.TriangleCentroid(triangle) - center) > 0.0);
            for (const uint32 element :
                 moved.Attributes().Normals()->TriangleElements(triangle).ids) {
                CHECK(
                    moved.Attributes().Normals()->GetValue(element).Equals(Vec3(face), Tolerance));
            }
        }

        // 면이 평평하므로 접선과 부호도 모양과 UV에서 계산한 값과 같다.
        DynamicMesh computed(allocator);
        REQUIRE(computed.CopyFrom(moved));
        REQUIRE(ComputeTangents(computed));
        for (const uint32 triangle : moved.Triangles()) {
            const MeshIndexTriple own = moved.Attributes().Tangents()->TriangleElements(triangle);
            const MeshIndexTriple other =
                computed.Attributes().Tangents()->TriangleElements(triangle);
            for (uint32 corner = 0; corner < 3; ++corner) {
                const Vec4 a = moved.Attributes().Tangents()->GetValue(own[corner]);
                const Vec4 b = computed.Attributes().Tangents()->GetValue(other[corner]);
                CHECK(Vec3(a.x, a.y, a.z).Equals(Vec3(b.x, b.y, b.z), 1.0e-3f) && a.w == b.w);
            }
        }

        REQUIRE(InverseTransformMesh(moved, transform));
        CHECK(IsSound(moved) && IsNear(before, moved));
    }
}

TEST(DynamicMeshTransform_ZeroScaleFlattens) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    REQUIRE(ComputeVertexNormals(mesh));
    // 옆을 보는 법선은 눌린 면에서 방향을 잃는다. 돌리기만 한 값이 남는다.
    MeshNormalOverlay& normals = *mesh.Attributes().Normals();
    REQUIRE(normals.SetValue(0, Vec3(1.0f, 0.0f, 0.0f)) == MeshEditStatus::Ok);
    REQUIRE(normals.SetValue(1, Vec3()) == MeshEditStatus::Ok);
    const Transform flat(Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.5 * math::Pi<double>),
                         Vec3d(), Vec3d(1.0, 1.0, 0.0));
    REQUIRE(TransformMesh(mesh, flat));
    CHECK(normals.GetValue(0).Equals(Vec3(0.0f, 1.0f, 0.0f), Tolerance));
    CHECK(normals.GetValue(1) == Vec3());
    CHECK(normals.GetValue(2).Equals(Vec3(0.0f, 0.0f, 1.0f), Tolerance));

    const uint64 shape = mesh.ShapeVersion();
    CHECK(InverseTransformMesh(mesh, flat).Error() == ErrorCode::InvalidArgument);
    CHECK(mesh.ShapeVersion() == shape);
}

// 배율의 곱이 넘쳐도 방향은 남는다.
TEST(DynamicMeshTransform_HugeScaleKeepsDirections) {
    SystemAllocator allocator;
    DynamicMesh before(allocator);
    BuildShaded(before);
    for (const double scale : {1.0e100, 1.0e-100}) {
        DynamicMesh moved(allocator);
        REQUIRE(moved.CopyFrom(before));
        REQUIRE(TransformMesh(moved,
                              Transform(Quatd::Identity(), Vec3d(), Vec3d(scale, scale, scale))));
        const MeshNormalOverlay& normals = *before.Attributes().Normals();
        for (const uint32 element : normals.Elements()) {
            CHECK(moved.Attributes().Normals()->GetValue(element).Equals(normals.GetValue(element),
                                                                         Tolerance));
        }
    }
}

TEST(DynamicMeshTransform_RefusalsChangeNothing) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildShaded(mesh);
    // 마지막 정점만 옮긴 자리가 넘친다.
    const uint32 last = mesh.VertexIdLimit() - 1;
    REQUIRE(mesh.SetPosition(last, Vec3d(0.0, 0.0, 1.0e200)) == MeshEditStatus::Ok);
    DynamicMesh copy(allocator);
    REQUIRE(copy.CopyFrom(mesh));
    const uint64 versions[] = {mesh.ShapeVersion(), mesh.TopologyVersion(),
                               mesh.AttributeVersion()};
    const Transform huge(Quatd::Identity(), Vec3d(), Vec3d(1.0e200, 1.0e200, -1.0e200));
    const Transform tiny(Quatd::Identity(), Vec3d(), Vec3d(1.0e-200, 1.0e-200, 1.0e-200));
    const Transform broken(Quatd::Identity(),
                           Vec3d(platform::PlatformMath::QuietNaN<double>(), 0.0, 0.0),
                           Vec3d(1.0, 1.0, 1.0));
    CHECK(TransformMesh(mesh, huge).Error() == ErrorCode::InvalidArgument);
    CHECK(InverseTransformMesh(mesh, tiny).Error() == ErrorCode::InvalidArgument);
    CHECK(TransformMesh(mesh, broken).Error() == ErrorCode::InvalidArgument);
    CHECK(InverseTransformMesh(mesh, broken).Error() == ErrorCode::InvalidArgument);
    CHECK(IsSameMesh(mesh, copy) && IsSameAttributes(mesh, copy));
    CHECK(mesh.ShapeVersion() == versions[0] && mesh.TopologyVersion() == versions[1] &&
          mesh.AttributeVersion() == versions[2]);
}

TEST(DynamicMeshTransform_EmptyAndPlainMeshes) {
    SystemAllocator allocator;
    DynamicMesh empty(allocator);
    CHECK(TransformMesh(empty, MakeTransform(Vec3d(-1.0, 1.0, 1.0))));
    CHECK(empty.VertexCount() == 0);
    // 되돌릴 수 없는 배율은 메시와 관계없이 거부한다.
    const Transform flat(Quatd::Identity(), Vec3d(), Vec3d(1.0, 0.0, 1.0));
    CHECK(InverseTransformMesh(empty, flat).Error() == ErrorCode::InvalidArgument);

    // 법선과 접선 층이 없는 메시는 켜지 않는다.
    DynamicMesh plain(allocator);
    BuildTetrahedron(plain);
    REQUIRE(TransformMesh(plain, MakeTransform(Vec3d(1.0, -1.0, 1.0))));
    CHECK(IsSound(plain) && plain.Attributes().Normals() == nullptr &&
          plain.Attributes().Tangents() == nullptr);
}

} // namespace dynamic_mesh_transform_tests_file
