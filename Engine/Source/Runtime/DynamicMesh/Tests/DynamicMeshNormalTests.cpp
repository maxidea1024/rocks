// 법선과 접선을 계산하는 시험이다(Docs/Design/DynamicMesh 5.6절).
#include "DynamicMeshFailures.h"
#include "DynamicMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <DynamicMesh/MeshNormals.h>
#include <DynamicMesh/MeshTangents.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace dynamic_mesh_normal_tests_file {

using namespace rocks::dynamic_mesh_test;

constexpr float Tolerance = 1.0e-5f;

// 바깥이 앞면인 정육면체다. 정점 번호의 비트가 x, y, z다. 원점이 가운데이고 한 변은 2다.
void BuildCube(DynamicMesh& mesh) noexcept {
    for (uint32 vertex = 0; vertex < 8; ++vertex) {
        (void)AddPoint(mesh, vertex & 1 ? 1 : -1, vertex & 2 ? 1 : -1, vertex & 4 ? 1 : -1);
    }

    constexpr uint32 Faces[6][4] = {{0, 1, 3, 2}, {4, 5, 7, 6}, {0, 1, 5, 4},
                                    {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 3, 7, 5}};
    for (const auto& face : Faces) {
        for (const uint32 last : {2u, 3u}) {
            const uint32 triangle = AddFace(mesh, face[0], face[last - 1], face[last]);
            if (Dot(mesh.TriangleNormal(triangle), mesh.TriangleCentroid(triangle)) < 0.0) {
                CHECK(mesh.ReverseTriangle(triangle) == MeshEditStatus::Ok);
            }
        }
    }

    CHECK(mesh.IsClosed() && IsSound(mesh));
}

MeshNormalOverlay& NormalsOf(DynamicMesh& mesh) noexcept {
    CHECK(mesh.Attributes().Normals() != nullptr);
    return *mesh.Attributes().Normals();
}

MeshTangentOverlay& TangentsOf(DynamicMesh& mesh) noexcept {
    CHECK(mesh.Attributes().Tangents() != nullptr);
    return *mesh.Attributes().Tangents();
}

// 정점마다 하나인 UV를 uvAt(위치)로 채운다.
template <typename UvAt>
MeshUvOverlay& FillUv(DynamicMesh& mesh, const UvAt& uvAt) noexcept {
    CHECK(mesh.Attributes().SetUvLayerCount(1));
    MeshUvOverlay& uv = *mesh.Attributes().UvLayer(0);
    CHECK(uv.CreatePerVertex());
    for (const uint32 element : uv.Elements()) {
        const Vec2 value = uvAt(mesh.Position(uv.ElementVertex(element)));
        CHECK(uv.SetValue(element, value) == MeshEditStatus::Ok);
    }

    return uv;
}

TEST(DynamicMeshNormals_SmoothCorners) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildCube(mesh);
    REQUIRE(ComputeVertexNormals(mesh));
    const MeshNormalOverlay& normals = NormalsOf(mesh);
    CHECK(IsSound(mesh) && normals.ElementCount() == 8);
    // 면마다 대각선이 한쪽으로만 나 있지만, 각과 넓이를 함께 보면 세 면의 무게가 같다.
    for (const uint32 element : normals.Elements()) {
        const Vec3 expected(mesh.Position(normals.ElementVertex(element)).NormalizedOr(Vec3d()));
        CHECK(normals.GetValue(element).Equals(expected, Tolerance));
    }

    // 넓이만 보면 대각선이 닿는 면이 두 번 세어진다.
    REQUIRE(ComputeVertexNormals(mesh, MeshNormalWeights{.byArea = true, .byAngle = false}));
    uint32 skewed = 0;
    for (const uint32 element : normals.Elements()) {
        const Vec3 expected(mesh.Position(normals.ElementVertex(element)).NormalizedOr(Vec3d()));
        skewed += normals.GetValue(element).Equals(expected, 1.0e-3f) ? 0 : 1;
    }

    CHECK(skewed != 0);
}

TEST(DynamicMeshNormals_WeightsPickTheWinner) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    // 정점 0에서 XY 평면의 큰 삼각형과 XZ 평면의 작은 삼각형이 만난다. 벌어진 각은 90도로 같다.
    (void)AddPoint(mesh, 0, 0, 0);
    (void)AddPoint(mesh, 3, 0, 0);
    (void)AddPoint(mesh, 0, 3, 0);
    (void)AddPoint(mesh, 1, 0, 0);
    (void)AddPoint(mesh, 0, 0, 1);
    const Vec3d first = mesh.TriangleNormal(AddFace(mesh, 0, 1, 2));
    const Vec3d second = mesh.TriangleNormal(AddFace(mesh, 0, 3, 4));
    const auto at0 = [&](const MeshNormalWeights& weights) noexcept {
        CHECK(ComputeVertexNormals(mesh, weights));
        const MeshNormalOverlay& normals = NormalsOf(mesh);
        return normals.GetValue(normals.ElementAt(0, 0));
    };
    const Vec3 byArea((first * 9.0 + second).NormalizedOr(Vec3d()));
    const Vec3 even((first + second).NormalizedOr(Vec3d()));
    CHECK(at0({}).Equals(byArea, Tolerance));
    CHECK(at0({.byArea = true, .byAngle = false}).Equals(byArea, Tolerance));
    CHECK(at0({.byArea = false, .byAngle = true}).Equals(even, Tolerance));
    CHECK(at0({.byArea = false, .byAngle = false}).Equals(even, Tolerance));
}

TEST(DynamicMeshNormals_SharpEdgesByAngle) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildCube(mesh);
    REQUIRE(ComputeNormalsByAngle(mesh, 40.0));
    const MeshNormalOverlay& normals = NormalsOf(mesh);
    CHECK(IsSound(mesh) && normals.ElementCount() == 24);
    for (const uint32 triangle : mesh.Triangles()) {
        const Vec3 face(mesh.TriangleNormal(triangle));
        for (const uint32 element : normals.TriangleElements(triangle).ids) {
            CHECK(normals.GetValue(element).Equals(face, Tolerance));
        }
    }

    // 면 사이의 각은 90도다.
    REQUIRE(ComputeNormalsByAngle(mesh, 89.0) && normals.ElementCount() == 24);
    REQUIRE(ComputeNormalsByAngle(mesh, 91.0) && normals.ElementCount() == 8);
    // 0이면 같은 평면의 두 삼각형도 나눠 쓰지 않는다.
    REQUIRE(ComputeNormalsByAngle(mesh, 0.0) && normals.ElementCount() == 36);
    REQUIRE(ComputeNormalsByAngle(mesh, 180.0) && normals.ElementCount() == 8);
    const uint64 version = mesh.AttributeVersion();
    for (const double degrees : {-1.0, 181.0, platform::PlatformMath::QuietNaN<double>()}) {
        CHECK(ComputeNormalsByAngle(mesh, degrees).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(mesh.AttributeVersion() == version);
}

TEST(DynamicMeshNormals_SharpEdgesByGroup) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildCube(mesh);
    CHECK(ComputeNormalsByGroup(mesh, 0).Error() == ErrorCode::InvalidArgument);
    CHECK(mesh.Attributes().Normals() == nullptr);
    REQUIRE(mesh.Attributes().SetGroupLayerCount(2));
    // 윗면(z = 1)만 다른 묶음이다.
    for (const uint32 triangle : mesh.Triangles()) {
        const uint32 group = mesh.TriangleCentroid(triangle).z > 0.9 ? 1 : 0;
        REQUIRE(mesh.Attributes().GroupLayer(1)->Set(triangle, group) == MeshEditStatus::Ok);
    }

    REQUIRE(ComputeNormalsByGroup(mesh, 1));
    const MeshNormalOverlay& normals = NormalsOf(mesh);
    CHECK(IsSound(mesh) && normals.ElementCount() == 12);
    for (const uint32 edge : mesh.Edges()) {
        const MeshIndexPair ends = mesh.EdgeVertices(edge);
        const MeshIndexPair sides = mesh.EdgeTriangles(edge);
        const bool rim = mesh.Position(ends[0]).z > 0.9 && mesh.Position(ends[1]).z > 0.9 &&
                         mesh.TriangleNormal(sides[0]) != mesh.TriangleNormal(sides[1]);
        CHECK(normals.IsSeamEdge(edge) == rim);
    }
}

TEST(DynamicMeshNormals_RecomputeKeepsTheSeams) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildCube(mesh);
    CHECK(RecomputeNormals(mesh).Error() == ErrorCode::InvalidArgument);
    CHECK(RecomputeNormalsOf(mesh, {}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(ComputeNormalsByAngle(mesh, 40.0));
    MeshNormalOverlay& normals = NormalsOf(mesh);
    REQUIRE(normals.UnsetTriangle(3) == MeshEditStatus::Ok);
    const auto unused = normals.AddElement(Vec3(0, 7, 0));
    REQUIRE(unused);
    // 윗면을 기울인다. 이음매는 40도로 다시 정하지 않는다.
    REQUIRE(mesh.SetPosition(4, Vec3d(-1, -1, 9)) == MeshEditStatus::Ok);
    REQUIRE(mesh.SetPosition(5, Vec3d(1, -1, 9)) == MeshEditStatus::Ok);
    DynamicMesh partial(allocator);
    REQUIRE(partial.CopyFrom(mesh));
    const uint32 count = normals.ElementCount();
    REQUIRE(RecomputeNormals(mesh));
    CHECK(IsSound(mesh) && normals.ElementCount() == count && !normals.IsTriangleSet(3));
    CHECK(normals.GetValue(unused.Value()) == Vec3(0, 7, 0));
    for (const uint32 triangle : mesh.Triangles()) {
        for (const uint32 element : normals.TriangleElements(triangle).ids) {
            CHECK(element == InvalidMeshId ||
                  math::Abs(normals.GetValue(element).Length() - 1.0f) < Tolerance);
        }
    }

    // 옮긴 정점을 쓰는 삼각형만 다시 세도 결과가 같다. 없는 번호와 겹친 번호는 상관없다.
    Array<uint32> around(allocator);
    for (const uint32 vertex : {4u, 5u}) {
        for (const uint32 triangle : partial.VertexTriangles(vertex)) {
            REQUIRE(around.TryPushBack(triangle));
        }
    }

    REQUIRE(around.TryPushBack(77u));
    REQUIRE(RecomputeNormalsOf(partial, around.View()));
    const MeshNormalOverlay& others = NormalsOf(partial);
    for (const uint32 element : normals.Elements()) {
        CHECK(normals.GetValue(element).Equals(others.GetValue(element), Tolerance));
    }
}

TEST(DynamicMeshNormals_CancelledAndEmptyTriangles) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    // 앞뒤로 포갠 두 장이 원소를 나눠 쓴다. 서로 지워지므로 먼저 더한 쪽이 남는다.
    (void)AddPoint(mesh, 0, 0, 0);
    (void)AddPoint(mesh, 1, 0, 0);
    (void)AddPoint(mesh, 0, 1, 0);
    const Vec3 front(mesh.TriangleNormal(AddFace(mesh, 0, 1, 2)));
    (void)AddFace(mesh, 0, 2, 1);
    REQUIRE(ComputeVertexNormals(mesh));
    for (const uint32 element : NormalsOf(mesh).Elements()) {
        CHECK(NormalsOf(mesh).GetValue(element) == front);
    }

    // 거의 지워져 반올림만 남은 방향도 쓰지 않는다. 두 면은 1e-9라디안만큼 어긋났다.
    DynamicMesh thin(allocator);
    (void)AddPoint(thin, 0, 0, 0);
    (void)AddPoint(thin, 1, 0, 0);
    (void)AddPoint(thin, 0, 1, 0);
    (void)AddPoint(thin, 0, 1, 1.0e-9);
    (void)AddFace(thin, 0, 1, 2);
    (void)AddFace(thin, 0, 3, 1);
    REQUIRE(ComputeVertexNormals(thin));
    for (const uint32 element : NormalsOf(thin).Elements()) {
        CHECK(math::Abs(NormalsOf(thin).GetValue(element).z) > 0.99f);
    }

    DynamicMesh flat(allocator);
    for (uint32 point = 0; point < 3; ++point) {
        (void)AddPoint(flat, point, 0, 0);
    }

    (void)AddFace(flat, 0, 1, 2);
    REQUIRE(ComputeVertexNormals(flat));
    for (const uint32 element : NormalsOf(flat).Elements()) {
        CHECK(NormalsOf(flat).GetValue(element) == Vec3(0, 0, 1));
    }

    DynamicMesh empty(allocator);
    CHECK(ComputeVertexNormals(empty) && NormalsOf(empty).ElementCount() == 0);
}

TEST(DynamicMeshNormals_TiesDoNotDependOnTheOrder) {
    SystemAllocator allocator;
    RandomStream random(3);
    const auto coordinate = [&random]() noexcept { return random.NextDouble01() * 10.0 - 5.0; };
    for (uint32 round = 0; round < 200; ++round) {
        DynamicMesh mesh(allocator);
        for (uint32 point = 0; point < 3; ++point) {
            (void)AddPoint(mesh, coordinate(), coordinate(), coordinate());
        }

        // 뒷장은 시작 정점이 달라 넓이의 마지막 자리가 앞장과 다를 수 있다.
        const Vec3 front(mesh.TriangleNormal(AddFace(mesh, 0, 1, 2)));
        const uint32 back = AddFace(mesh, 1, 0, 2);
        for (const MeshNormalWeights weights :
             {MeshNormalWeights{}, MeshNormalWeights{.byArea = false}}) {
            REQUIRE(ComputeVertexNormals(mesh, weights));
            const uint32 both[2] = {back, 0};
            REQUIRE(RecomputeNormalsOf(mesh, both, weights));
            for (const uint32 element : NormalsOf(mesh).Elements()) {
                CHECK(NormalsOf(mesh).GetValue(element).Equals(front, Tolerance));
            }
        }

        // 완전히 접힌 모서리는 180도에서도 나뉜다.
        REQUIRE(ComputeNormalsByAngle(mesh, 180.0));
        CHECK(NormalsOf(mesh).ElementCount() == 6);
    }
}

TEST(DynamicMeshNormals_IgnoreSlivers) {
    SystemAllocator allocator;
    RandomStream random(4);
    uint32 rounded = 0;
    for (uint32 round = 0; round < 200; ++round) {
        DynamicMesh mesh(allocator);
        // 비스듬한 선분 0-1과 그 위의 점 2에 넓이 없는 삼각형을 두고, 진짜 면이 2를 나눠 쓴다.
        const Vec3d from(random.NextDouble01() * 9.0, random.NextDouble01() * 9.0, 0);
        const Vec3d to(random.NextDouble01() * 9.0 + 10.0, random.NextDouble01() * 9.0, 0);
        const Vec3d on = Lerp(from, to, 0.2 + random.NextDouble01() * 0.6);
        for (const Vec3d& at : {from, to, on, on + Vec3d(0, -30, 0)}) {
            REQUIRE(mesh.AddVertex(at));
        }

        const uint32 sliver = AddFace(mesh, 0, 1, 2);
        (void)AddFace(mesh, 0, 2, 3);
        (void)AddFace(mesh, 2, 1, 3);
        rounded += mesh.TriangleArea(sliver) != 0.0 ? 1 : 0;
        CHECK(mesh.TriangleNormal(sliver) == Vec3d());
        const Vec3 up(mesh.TriangleNormal(1));
        REQUIRE(ComputeVertexNormals(mesh, {.byArea = false, .byAngle = true}));
        const MeshNormalOverlay& normals = NormalsOf(mesh);
        for (const uint32 element : normals.Elements()) {
            CHECK(normals.GetValue(element).Equals(up, Tolerance));
        }

        // 방향이 없는 삼각형은 어느 면과도 90도인 것으로 본다.
        REQUIRE(ComputeNormalsByAngle(mesh, 80.0) && normals.ElementCount() == 7);
        CHECK(normals.GetValue(normals.ElementAt(sliver, 2)) == Vec3(0, 0, 1));
        REQUIRE(ComputeNormalsByAngle(mesh, 100.0) && normals.ElementCount() == 4);
    }

    // 반올림이 실제로 끼어드는 입력이어야 뜻이 있다.
    CHECK(rounded > 50);
}

TEST(DynamicMeshNormals_HugeAndTinyMeshes) {
    for (const double scale : {1.0e-120, 1.0e-30, 1.0e60, 1.0e150}) {
        SystemAllocator allocator;
        DynamicMesh mesh(allocator);
        BuildCube(mesh);
        for (const uint32 vertex : mesh.Vertices()) {
            REQUIRE(mesh.SetPosition(vertex, mesh.Position(vertex) * scale) == MeshEditStatus::Ok);
        }

        REQUIRE(ComputeNormalsByAngle(mesh, 40.0) && NormalsOf(mesh).ElementCount() == 24);
        for (const uint32 element : NormalsOf(mesh).Elements()) {
            CHECK(math::Abs(NormalsOf(mesh).GetValue(element).Length() - 1.0f) < Tolerance);
        }
    }
}

TEST(DynamicMeshNormals_RecomputingAPartAllocatesNothing) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    DynamicMesh mesh(allocator);
    BuildFan(mesh, 5000, true);
    REQUIRE(ComputeVertexNormals(mesh));
    REQUIRE(mesh.RemoveTriangle(7) == MeshEditStatus::Ok);
    REQUIRE(mesh.SetPosition(0, Vec3d(0, 0, 1)) == MeshEditStatus::Ok);
    DynamicMesh whole(system);
    REQUIRE(whole.CopyFrom(mesh) && RecomputeNormals(whole));
    Array<uint32> all(system);
    for (const uint32 triangle : mesh.VertexTriangles(0)) {
        REQUIRE(all.TryPushBack(triangle));
    }

    allocator.FailOnAttempt(1);
    // 두 번 불러도 표시가 남지 않는다.
    CHECK(RecomputeNormalsOf(mesh, all.View()) && RecomputeNormalsOf(mesh, all.View()));
    allocator.DisableFailure();
    CHECK(IsSound(mesh));
    for (const uint32 element : NormalsOf(mesh).Elements()) {
        CHECK(NormalsOf(mesh).GetValue(element).Equals(NormalsOf(whole).GetValue(element),
                                                       Tolerance));
    }

    // 표시가 남으면 값이 다시 바뀌지 않는다.
    REQUIRE(mesh.SetPosition(0, Vec3d(0, 0, 0)) == MeshEditStatus::Ok);
    REQUIRE(RecomputeNormalsOf(mesh, all.View()));
    for (const uint32 element : NormalsOf(mesh).Elements()) {
        CHECK(math::Abs(NormalsOf(mesh).GetValue(element).z) > 0.9999f);
    }
}

TEST(DynamicMeshTangents_FollowTheUvAxes) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    REQUIRE(ComputeVertexNormals(mesh));
    (void)FillUv(mesh, [](const Vec3d& at) noexcept {
        return Vec2(static_cast<float>(at.x), static_cast<float>(at.y));
    });
    REQUIRE(ComputeTangents(mesh));
    CHECK(IsSound(mesh) && TangentsOf(mesh).ElementCount() == 9);
    // 앞면은 +Z다. Cross(+Z, +X)는 +Y이므로 V가 +Y로 커지면 부호가 +1이다.
    for (const uint32 element : TangentsOf(mesh).Elements()) {
        CHECK(TangentsOf(mesh).GetValue(element).Equals(Vec4(1, 0, 0, 1), Tolerance));
    }

    (void)FillUv(mesh, [](const Vec3d& at) noexcept {
        return Vec2(static_cast<float>(at.y), static_cast<float>(at.x));
    });
    REQUIRE(ComputeTangents(mesh));
    for (const uint32 element : TangentsOf(mesh).Elements()) {
        CHECK(TangentsOf(mesh).GetValue(element).Equals(Vec4(0, 1, 0, -1), Tolerance));
    }
}

TEST(DynamicMeshTangents_SplitWhereTheUvIsMirrored) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 1);
    REQUIRE(ComputeVertexNormals(mesh));
    const MeshUvOverlay& uv = FillUv(mesh, [](const Vec3d& at) noexcept {
        return Vec2(static_cast<float>(math::Abs(at.x - 1.0)), static_cast<float>(at.y));
    });
    REQUIRE(ComputeTangents(mesh));
    const MeshTangentOverlay& tangents = TangentsOf(mesh);
    CHECK(IsSound(mesh) && uv.ElementCount() == 6 && tangents.ElementCount() == 8);
    CHECK(tangents.IsSeamEdge(mesh.FindEdge(1, 4)) && !uv.IsSeamEdge(mesh.FindEdge(1, 4)));
    for (const uint32 triangle : mesh.Triangles()) {
        const float side = mesh.TriangleCentroid(triangle).x > 1.0 ? 1.0f : -1.0f;
        for (const uint32 element : tangents.TriangleElements(triangle).ids) {
            CHECK(tangents.GetValue(element).Equals(Vec4(side, 0, 0, side), Tolerance));
        }
    }
}

// 길이가 0인 법선은 계산할 값이라 없는 것과 같다. −X를 보는 벽에 U = +Y, V = +Z면 거울상이다.
TEST(DynamicMeshTangents_ZeroNormalsUseTheFace) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    const Vec3d corners[4] = {Vec3d(0, 0, 0), Vec3d(0, 0, 1), Vec3d(0, 1, 0), Vec3d(0, 1, 1)};
    for (uint32 vertex = 0; vertex < 4; ++vertex) {
        REQUIRE(mesh.SetPosition(vertex, corners[vertex]) == MeshEditStatus::Ok);
    }

    REQUIRE(Vec3(mesh.TriangleNormal(0)).Equals(Vec3(-1, 0, 0), Tolerance));
    REQUIRE(mesh.Attributes().EnableNormals() && NormalsOf(mesh).CreatePerVertex());
    (void)FillUv(mesh, [](const Vec3d& at) noexcept {
        return Vec2(static_cast<float>(at.y), static_cast<float>(at.z));
    });
    REQUIRE(ComputeTangents(mesh));
    // 두 삼각형은 면의 법선을 쓰므로 원소를 나눠 쓰지 않는다.
    CHECK(TangentsOf(mesh).ElementCount() == 6);
    for (const uint32 element : TangentsOf(mesh).Elements()) {
        CHECK(TangentsOf(mesh).GetValue(element).Equals(Vec4(0, 1, 0, -1), Tolerance));
    }

    // 한 코너만 값이 있으면 그 코너만 제 원소를 쓴다.
    const uint32 shared = mesh.TriangleVertices(0)[1];
    REQUIRE(NormalsOf(mesh).SetValue(NormalsOf(mesh).ElementAt(0, shared), Vec3(-2, 0, 0)) ==
            MeshEditStatus::Ok);
    const bool isShared = mesh.VertexTriangleCount(shared) == 2;
    REQUIRE(ComputeTangents(mesh));
    CHECK(TangentsOf(mesh).ElementCount() == (isShared ? 5u : 6u));
}

TEST(DynamicMeshTangents_FollowOtherSeams) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildCube(mesh);
    REQUIRE(ComputeNormalsByAngle(mesh, 40.0));
    MeshUvOverlay& uv = FillUv(mesh, [](const Vec3d& at) noexcept {
        return Vec2(static_cast<float>(at.x + at.z * 0.3), static_cast<float>(at.y - at.z * 0.4));
    });
    REQUIRE(ComputeTangents(mesh));
    const MeshNormalOverlay& normals = NormalsOf(mesh);
    const MeshTangentOverlay& tangents = TangentsOf(mesh);
    // 법선이 갈라진 자리에서 접선도 갈라진다.
    CHECK(IsSound(mesh) && tangents.ElementCount() == 24);
    for (const uint32 triangle : mesh.Triangles()) {
        for (const uint32 vertex : mesh.TriangleVertices(triangle).ids) {
            const Vec4 tangent = tangents.GetValue(tangents.ElementAt(triangle, vertex));
            const Vec3 normal = normals.GetValue(normals.ElementAt(triangle, vertex));
            const Vec3 direction(tangent.x, tangent.y, tangent.z);
            CHECK(math::Abs(direction.Length() - 1.0f) < Tolerance);
            CHECK(math::Abs(Dot(direction, normal)) < Tolerance);
        }
    }

    // UV에만 이음매가 있어도 갈라진다. 값이 없는 삼각형에는 접선도 없다.
    DynamicMesh sheet(allocator);
    BuildGrid(sheet, 2, 1);
    REQUIRE(ComputeVertexNormals(sheet));
    MeshUvOverlay& split = FillUv(sheet, [](const Vec3d& at) noexcept {
        return Vec2(static_cast<float>(at.x), static_cast<float>(at.y));
    });
    const uint32 right[1] = {sheet.EdgeTriangles(sheet.FindEdge(1, 4))[1]};
    uint32 created = InvalidMeshId;
    REQUIRE(split.SplitElement(split.ElementAt(right[0], 1), right, created) == MeshEditStatus::Ok);
    REQUIRE(ComputeTangents(sheet) && TangentsOf(sheet).ElementCount() == 7);
    REQUIRE(split.UnsetTriangle(0) == MeshEditStatus::Ok);
    REQUIRE(ComputeTangents(sheet));
    CHECK(IsSound(sheet) && !TangentsOf(sheet).IsTriangleSet(0));
    CHECK(TangentsOf(sheet).IsTriangleSet(1));

    // 법선이 없는 삼각형은 면의 법선을 쓰고 나눠 쓰지 않는다. 정점 0은 삼각형 0만 쓴다.
    REQUIRE(split.CreatePerVertex() && NormalsOf(sheet).UnsetTriangle(0) == MeshEditStatus::Ok);
    REQUIRE(ComputeTangents(sheet));
    CHECK(TangentsOf(sheet).ElementCount() == 5 + 3);
    // 법선이 없는 것끼리도 나눠 쓰지 않는다.
    REQUIRE(NormalsOf(sheet).UnsetTriangle(1) == MeshEditStatus::Ok && ComputeTangents(sheet));
    CHECK(TangentsOf(sheet).ElementCount() == 4 + 3 + 3);
    CHECK(uv.ElementCount() == 8);
}

TEST(DynamicMeshTangents_FlattenedUvs) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 1);
    REQUIRE(ComputeVertexNormals(mesh));
    // 오른쪽 칸은 UV가 선으로 눌렸다. 가운데 정점에서는 왼쪽의 원소를 함께 쓴다.
    (void)FillUv(mesh, [](const Vec3d& at) noexcept {
        return Vec2(static_cast<float>(at.x > 1.0 ? 1.0 : at.x), static_cast<float>(at.y));
    });
    REQUIRE(ComputeTangents(mesh));
    const MeshTangentOverlay& tangents = TangentsOf(mesh);
    CHECK(IsSound(mesh) && tangents.ElementCount() == 6);
    for (const uint32 triangle : mesh.VertexTriangles(1)) {
        const Vec4 value = tangents.GetValue(tangents.ElementAt(triangle, 1));
        CHECK(value.Equals(Vec4(1, 0, 0, 1), Tolerance));
    }

    // 눌린 삼각형뿐인 정점은 법선에 수직인 방향이다.
    const uint32 outside = mesh.EdgeTriangles(mesh.FindEdge(2, 5))[0];
    const Vec4 loose = tangents.GetValue(tangents.ElementAt(outside, 2));
    CHECK(math::Abs(loose.z) < Tolerance &&
          math::Abs(Vec3(loose.x, loose.y, 0).Length() - 1.0f) < Tolerance);

    CHECK(ComputeTangents(mesh, 1).Error() == ErrorCode::InvalidArgument);
    mesh.Attributes().DisableNormals();
    mesh.Attributes().DisableTangents();
    CHECK(ComputeTangents(mesh).Error() == ErrorCode::InvalidArgument);
    CHECK(mesh.Attributes().Tangents() == nullptr);
}

// 넓이가 없는 삼각형과 비스듬한 선으로 눌린 UV는 이웃의 접선을 흔들지 않는다. 반올림 때문에
// 행렬식은 정확히 0이 아니다.
TEST(DynamicMeshTangents_IgnoreRoundedSlivers) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    // T자 이음을 메운 삼각형 [0, 1, 2]의 세 점은 한 직선 위다.
    (void)AddPoint(mesh, 0, 0, 0);
    (void)AddPoint(mesh, 30, 10, 0);
    (void)AddPoint(mesh, 21, 7, 0);
    (void)AddPoint(mesh, 31, -23, 0);
    (void)AddFace(mesh, 0, 1, 2);
    (void)AddFace(mesh, 0, 2, 3);
    (void)AddFace(mesh, 2, 1, 3);
    REQUIRE(mesh.Attributes().EnableNormals() && NormalsOf(mesh).CreatePerVertex());
    for (const uint32 element : NormalsOf(mesh).Elements()) {
        (void)NormalsOf(mesh).SetValue(element, Vec3(0, 0, 1));
    }

    for (const double mirror : {1.0, -1.0}) {
        (void)FillUv(mesh, [&](const Vec3d& at) noexcept {
            return Vec2(static_cast<float>(at.x * 0.01 * mirror), static_cast<float>(at.y * 0.01));
        });
        REQUIRE(ComputeTangents(mesh));
        CHECK(IsSound(mesh) && TangentsOf(mesh).ElementCount() == 4);
        const Vec4 expected(static_cast<float>(mirror), 0, 0, static_cast<float>(mirror));
        for (const uint32 element : TangentsOf(mesh).Elements()) {
            CHECK(TangentsOf(mesh).GetValue(element).Equals(expected, 1.0e-4f));
        }

        // UV가 멀쩡해도 넓이가 없는 삼각형은 섞지 않는다. 그 삼각형이 없는 메시와 접선이 같다.
        MeshUvOverlay& bent = *mesh.Attributes().UvLayer(0);
        REQUIRE(bent.SetValue(bent.ElementAt(0, 2), Vec2(0.3f, 0.5f)) == MeshEditStatus::Ok);
        DynamicMesh without(allocator);
        REQUIRE(without.CopyFrom(mesh) && without.RemoveTriangle(0) == MeshEditStatus::Ok);
        REQUIRE(ComputeTangents(mesh) && ComputeTangents(without));
        CHECK(TangentsOf(mesh).ElementCount() == TangentsOf(without).ElementCount());
        for (const uint32 triangle : without.Triangles()) {
            for (uint32 corner = 0; corner < 3; ++corner) {
                const uint32 mixed = TangentsOf(mesh).TriangleElements(triangle)[corner];
                const uint32 alone = TangentsOf(without).TriangleElements(triangle)[corner];
                CHECK(TangentsOf(mesh).GetValue(mixed) == TangentsOf(without).GetValue(alone));
            }
        }
    }

    RandomStream random(5);
    for (uint32 round = 0; round < 200; ++round) {
        DynamicMesh sheet(allocator);
        // 원점에서 먼 UV는 반올림이 더 크다.
        const float offset = round % 2 == 0 ? 0.0f : 100.0f;
        BuildGrid(sheet, 1, 1);
        REQUIRE(ComputeVertexNormals(sheet));
        MeshUvOverlay& uv = FillUv(sheet, [offset](const Vec3d& at) noexcept {
            return Vec2(static_cast<float>(at.x) + offset, static_cast<float>(at.y));
        });
        // 삼각형 1의 셋째 정점을 다른 두 정점을 잇는 비스듬한 선 위로 옮긴다.
        const double t = random.NextDouble01() * 3.0;
        const float slope = 0.1f + static_cast<float>(random.NextDouble01());
        const uint32 corner = uv.ElementAt(1, 3);
        REQUIRE(uv.SetValue(uv.ElementAt(1, 1), Vec2(slope + offset, 0)) == MeshEditStatus::Ok);
        const Vec2 on(static_cast<float>(offset + slope * (1.0 - t)), static_cast<float>(t));
        REQUIRE(uv.SetValue(corner, on) == MeshEditStatus::Ok);
        REQUIRE(ComputeTangents(sheet));
        CHECK(TangentsOf(sheet).ElementCount() == 4);
        const uint32 shared = TangentsOf(sheet).ElementAt(1, 2);
        CHECK(TangentsOf(sheet).GetValue(shared).Equals(Vec4(1, 0, 0, 1), 1.0e-4f));
    }
}

// 아무렇게나 휜 면에서도 접선은 U가 커지는 쪽이고 부호는 V가 커지는 쪽을 가리킨다.
TEST(DynamicMeshTangents_PointAlongTheUvOnCurvedMeshes) {
    for (uint64 seed = 1; seed <= 4; ++seed) {
        SystemAllocator allocator;
        RandomStream random(seed);
        DynamicMesh mesh(allocator);
        BuildGrid(mesh, 6, 6);
        const double mirror = seed % 2 == 0 ? -1.0 : 1.0;
        MeshUvOverlay& uv = FillUv(mesh, [&](const Vec3d& at) noexcept {
            return Vec2(static_cast<float>(at.x * mirror), static_cast<float>(at.y));
        });
        for (const uint32 vertex : mesh.Vertices()) {
            const Vec3d& at = mesh.Position(vertex);
            const Vec3d bent(at.x, at.y, random.NextDouble01() * 0.5);
            REQUIRE(mesh.SetPosition(vertex, bent) == MeshEditStatus::Ok);
        }

        REQUIRE(ComputeVertexNormals(mesh) && ComputeTangents(mesh));
        const MeshTangentOverlay& tangents = TangentsOf(mesh);
        CHECK(IsSound(mesh) && tangents.ElementCount() == uv.ElementCount());
        for (const uint32 triangle : mesh.Triangles()) {
            for (const uint32 vertex : mesh.TriangleVertices(triangle).ids) {
                const Vec4 tangent = tangents.GetValue(tangents.ElementAt(triangle, vertex));
                const Vec3 normal =
                    NormalsOf(mesh).GetValue(NormalsOf(mesh).ElementAt(triangle, vertex));
                const Vec3 direction(tangent.x, tangent.y, tangent.z);
                CHECK(math::Abs(Dot(direction, normal)) < Tolerance);
                CHECK(direction.x * static_cast<float>(mirror) > 0.5f);
                CHECK((Cross(normal, direction) * tangent.w).y > 0.5f);
            }
        }
    }
}

TEST(DynamicMeshAttributes_CreatesFromCorners) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    REQUIRE(mesh.RemoveTriangle(0, IsolatedVertices::Keep) == MeshEditStatus::Ok);
    // 삼각형 1은 [1, 2, 3], 2는 [0, 2, 1]이다. 0번은 비었다.
    REQUIRE(mesh.InsertTriangle(2, {{0, 2, 1}}) == MeshEditStatus::Ok);
    REQUIRE(mesh.Attributes().EnableColors());
    MeshColorOverlay& colors = *mesh.Attributes().Colors();
    constexpr uint32 None = InvalidMeshId;
    const uint32 sound[9] = {None, None, None, 0, 1, 2, 3, 1, 4};
    REQUIRE(colors.CreateFromCorners(sound, 5));
    CHECK(IsSound(mesh) && colors.ElementCount() == 5 && colors.ElementUseCount(1) == 2);
    CHECK((colors.TriangleElements(2) == MeshIndexTriple{{3, 1, 4}}));
    CHECK(colors.ElementVertex(4) == 1 && colors.GetValue(4) == Vec4(0, 0, 0, 0));

    const uint64 version = mesh.AttributeVersion();
    const auto refuses = [&](const uint32(&groups)[9], uint32 count) noexcept {
        CHECK(colors.CreateFromCorners(groups, count).Error() == ErrorCode::InvalidArgument);
    };
    refuses(sound, 6);
    refuses(sound, 4);
    refuses(sound, None);
    refuses({0, 1, 2, None, None, None, None, None, None}, 3);
    refuses({None, None, None, 0, 1, None, None, None, None}, 2);
    refuses({None, None, None, 0, 1, 2, 0, 1, 3}, 4);
    refuses({None, None, None, 0, 0, 1, None, None, None}, 2);
    CHECK(colors.CreateFromCorners(Span<const uint32>(sound, 6), 5).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(mesh.AttributeVersion() == version && colors.ElementCount() == 5);
}

TEST(DynamicMeshNormals_OutOfMemoryChangesNothing) {
    const auto build = [](DynamicMesh& mesh) noexcept {
        BuildCube(mesh);
        CHECK(ComputeVertexNormals(mesh));
        (void)FillUv(mesh, [](const Vec3d& at) noexcept {
            return Vec2(static_cast<float>(at.x + at.z), static_cast<float>(at.y));
        });
        CHECK(mesh.Attributes().EnableTangents() && mesh.Attributes().SetGroupLayerCount(1));
        CHECK(mesh.Attributes().Tangents()->CreatePerVertex());
    };
    const auto code = [](const Result<void>& result) noexcept {
        return result ? ErrorCode::None : result.Error();
    };
    CheckFailures(3, build,
                  [&](DynamicMesh& mesh) noexcept { return code(ComputeVertexNormals(mesh)); });
    CheckFailures(4, build, [&](DynamicMesh& mesh) noexcept {
        return code(ComputeNormalsByAngle(mesh, 40.0));
    });
    CheckFailures(3, build,
                  [&](DynamicMesh& mesh) noexcept { return code(ComputeNormalsByGroup(mesh, 0)); });
    CheckFailures(1, build,
                  [&](DynamicMesh& mesh) noexcept { return code(RecomputeNormals(mesh)); });
    CheckFailures(5, build,
                  [&](DynamicMesh& mesh) noexcept { return code(ComputeTangents(mesh)); });

    // 없던 층을 켜다가 실패하면 층이 남지 않는다.
    SystemAllocator system;
    bool finished = false;
    for (uint32 attempt = 1; attempt <= 64 && !finished; ++attempt) {
        test::NFailAllocator allocator(system);
        DynamicMesh mesh(allocator);
        build(mesh);
        mesh.Attributes().DisableTangents();
        allocator.FailOnAttempt(attempt);
        const auto computed = ComputeTangents(mesh);
        allocator.DisableFailure();
        finished = computed.IsOk();
        CHECK((mesh.Attributes().Tangents() != nullptr) == finished && IsSound(mesh));
    }

    CHECK(finished);
    finished = false;
    for (uint32 attempt = 1; attempt <= 64 && !finished; ++attempt) {
        test::NFailAllocator allocator(system);
        DynamicMesh mesh(allocator);
        BuildCube(mesh);
        allocator.FailOnAttempt(attempt);
        const auto computed = ComputeNormalsByAngle(mesh, 40.0);
        allocator.DisableFailure();
        finished = computed.IsOk();
        CHECK((mesh.Attributes().Normals() != nullptr) == finished && IsSound(mesh));
    }

    CHECK(finished);
}

} // namespace dynamic_mesh_normal_tests_file
