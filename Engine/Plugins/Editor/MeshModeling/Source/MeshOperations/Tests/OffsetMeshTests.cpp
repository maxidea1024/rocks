#include "MeshOperationTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <MeshOperations/OffsetMesh.h>
#include <Platform/PlatformMath.h>

// 법선 쪽으로 미는 계산과 껍질의 시험이다(Docs/Design/MeshModeling 4.4절).
namespace offset_mesh_tests_file {

using namespace rocks;
using namespace rocks::mesh_operation_test;

namespace {

struct Fixture {
    SystemAllocator allocator;
    DynamicMesh mesh{allocator};
    NeverStop stop;
};

TEST(OffsetMesh_MovesAlongTheNormals) {
    Fixture fixture;
    REQUIRE(BuildFlatGrid(fixture.mesh, 4));
    REQUIRE(OffsetMesh(fixture.mesh, {.distance = 3.0}, fixture.stop));
    for (const uint32 vertex : fixture.mesh.Vertices()) {
        CHECK(math::Abs(fixture.mesh.Position(vertex).z - 3.0) < 1.0e-9);
    }

    REQUIRE(OffsetMesh(fixture.mesh, {.distance = -2.0, .steps = 0, .moveBoundary = false},
                       fixture.stop));
    CHECK(math::Abs(fixture.mesh.Position(12).z - 1.0) < 1.0e-9);
    CHECK(math::Abs(fixture.mesh.Position(0).z - 3.0) < 1.0e-9);
}

// 닫힌 면은 밖으로 밀면 커지고 안으로 밀면 작아진다.
TEST(OffsetMesh_GrowsAndShrinksClosedMeshes) {
    for (const double distance : {1.0, -1.0}) {
        Fixture fixture;
        REQUIRE(BuildCubeMesh(fixture.mesh, 10.0));
        const double before = Volume(fixture.mesh);
        REQUIRE(before > 0.0);
        REQUIRE(OffsetMesh(fixture.mesh, {.distance = distance}, fixture.stop));
        CHECK((Volume(fixture.mesh) > before) == (distance > 0.0));
    }
}

TEST(OffsetMesh_FollowsTheWeights) {
    Fixture fixture;
    REQUIRE(BuildFlatGrid(fixture.mesh, 2));
    REQUIRE(fixture.mesh.Attributes().SetWeightLayerCount(1));
    REQUIRE(fixture.mesh.Attributes().WeightLayer(0)->Set(4, 1.0f) == MeshEditStatus::Ok);
    REQUIRE(fixture.mesh.Attributes().WeightLayer(0)->Set(3, 0.5f) == MeshEditStatus::Ok);
    REQUIRE(OffsetMesh(fixture.mesh,
                       {.distance = -4.0, .steps = 1, .weights = {.layer = 0, .minimum = 2.0}},
                       fixture.stop));
    CHECK(IsNear(fixture.mesh.Position(4), {1, 1, -4}));
    CHECK(IsNear(fixture.mesh.Position(3), {0, 1, -3}));
    CHECK(IsNear(fixture.mesh.Position(0), {0, 0, -2}));
}

// 당긴 정점을 되돌리면 밀기만 한 면 위에 남는다.
TEST(OffsetMesh_ReprojectsSmoothedVertices) {
    double heights[2] = {};
    for (const bool reproject : {false, true}) {
        Fixture fixture;
        REQUIRE(BuildFlatGrid(fixture.mesh, 6));
        // 가운데를 지나는 산등성이다.
        for (uint32 column = 0; column <= 6; ++column) {
            REQUIRE(fixture.mesh.SetPosition(21 + column, {static_cast<double>(column), 3, 3}) ==
                    MeshEditStatus::Ok);
        }

        REQUIRE(OffsetMesh(fixture.mesh,
                           {.distance = 0.1, .steps = 2, .smoothing = 0.5, .reproject = reproject},
                           fixture.stop));
        CHECK(IsSound(fixture.mesh));
        heights[reproject ? 1 : 0] = fixture.mesh.Position(24).z;
    }

    CHECK(heights[1] > heights[0]);
}

// 평평한 판에 두께를 주면 닫힌 상자가 된다. 겉은 어느 쪽으로 밀어도 밖을 본다.
TEST(OffsetMesh_MakesAShell) {
    for (const double distance : {2.0, -2.0}) {
        Fixture fixture;
        REQUIRE(BuildFlatGrid(fixture.mesh, 3));
        MeshAttributes& attributes = fixture.mesh.Attributes();
        REQUIRE(attributes.AddSkinLayer(""));
        const MeshBoneWeight weight[] = {{5, 1}};
        REQUIRE(attributes.SkinLayer(0)->Set(0, MeshBoneWeights::From(weight)) ==
                MeshEditStatus::Ok);
        REQUIRE(
            OffsetMesh(fixture.mesh, {.distance = distance, .createShell = true}, fixture.stop));
        CHECK(IsSound(fixture.mesh) && fixture.mesh.IsClosed());
        CHECK(fixture.mesh.VertexCount() == 32 && fixture.mesh.TriangleCount() == 18 * 2 + 24);
        CHECK(math::Abs(Volume(fixture.mesh) - 18.0) < 1.0e-6);
        CHECK(attributes.SkinLayer(0)->Get(16).WeightOf(5) == MeshBoneWeights::Total);

        // 띠는 새 묶음이고, UV가 둘레를 따라 끊기지 않는다.
        uint32 strip = 0;
        float longest = 0.0f;
        for (const uint32 triangle : fixture.mesh.Triangles()) {
            CHECK(attributes.Normals()->IsTriangleSet(triangle) &&
                  attributes.UvLayer(0)->IsTriangleSet(triangle));
            if (attributes.GroupLayer(0)->Get(triangle) == 0) {
                continue;
            }

            ++strip;
            for (const uint32 element : attributes.UvLayer(0)->TriangleElements(triangle).ids) {
                longest = math::Max(longest, attributes.UvLayer(0)->GetValue(element).x);
            }
        }

        CHECK(strip == 24 && math::Abs(longest - 12.0f) < 0.01f);
        // 옆면의 법선은 판의 법선과 이어지지 않는다.
        for (const uint32 element : attributes.Normals()->Elements()) {
            const Vec3 normal = attributes.Normals()->GetValue(element);
            CHECK(math::Abs(normal.z) > 0.99f || math::Abs(normal.z) < 0.01f);
        }
    }
}

// 경계를 두면 두 면의 경계가 붙는다.
TEST(OffsetMesh_WeldsAFixedBoundary) {
    Fixture fixture;
    REQUIRE(BuildFlatGrid(fixture.mesh, 4));
    REQUIRE(OffsetMesh(fixture.mesh,
                       {.distance = 1.0, .steps = 1, .moveBoundary = false, .createShell = true},
                       fixture.stop));
    CHECK(IsSound(fixture.mesh) && fixture.mesh.TriangleCount() == 64);
    CHECK(fixture.mesh.IsClosed() && fixture.mesh.VertexCount() == 50 - 16);
    CHECK(Volume(fixture.mesh) > 0.0);
}

TEST(OffsetMesh_RefusesAndStops) {
    Fixture fixture;
    REQUIRE(BuildFlatGrid(fixture.mesh, 2));
    const MeshOffsetSettings bad[] = {{.distance = platform::PlatformMath::QuietNaN<double>()},
                                      {.steps = MeshOffsetSettings::MaxSteps + 1},
                                      {.smoothing = 2.0},
                                      {.smoothing = -1.0}};
    for (const MeshOffsetSettings& settings : bad) {
        CHECK(OffsetMesh(fixture.mesh, settings, fixture.stop).Error() ==
              ErrorCode::InvalidArgument);
    }

    AlwaysStop stopped;
    REQUIRE(OffsetMesh(fixture.mesh, {.distance = 5.0, .createShell = true}, stopped));
    CHECK(fixture.mesh.TriangleCount() == 8 && IsNear(fixture.mesh.Position(4), {1, 1, 0}));
}

} // namespace

} // namespace offset_mesh_tests_file
