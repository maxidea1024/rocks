#include "MeshOperationTestSupport.h"

#include <Base/InitializerList.h>
#include <MeshOperations/SmoothMesh.h>
#include <Platform/PlatformMath.h>

// 정점을 다듬는 계산의 시험이다(Docs/Design/MeshModeling 4.4절).
namespace smooth_mesh_tests_file {

using namespace rocks;
using namespace rocks::mesh_operation_test;

namespace {

struct Fixture {
    bool Start() noexcept {
        return BuildFlatGrid(mesh, 4);
    }

    SystemAllocator allocator;
    DynamicMesh mesh{allocator};
    NeverStop stop;
};

// 가운데 정점 하나를 올리면 한 걸음 뒤의 높이는 (1 - 세기) * 높이다. 이웃은 셈한 만큼 오른다.
TEST(SmoothMesh_MovesTowardTheNeighbors) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.mesh.SetPosition(12, {2, 2, 6}) == MeshEditStatus::Ok);
    REQUIRE(SmoothMesh(fixture.mesh, {.strength = 0.5, .steps = 1}, fixture.stop));
    CHECK(IsNear(fixture.mesh.Position(12), {2, 2, 3}));
    // 이웃 여섯 가운데 하나가 6만큼 높다.
    CHECK(IsNear(fixture.mesh.Position(11), {1, 2, 0.5}));
    CHECK(IsSound(fixture.mesh));
    const MeshNormalOverlay& normals = *fixture.mesh.Attributes().Normals();
    bool tilted = false;
    for (const uint32 element : normals.Elements()) {
        tilted = tilted || normals.GetValue(element).z < 0.99f;
    }

    CHECK(tilted);
}

TEST(SmoothMesh_KeepsOrFollowsTheBoundary) {
    for (const bool smooth : {false, true}) {
        Fixture fixture;
        REQUIRE(fixture.Start());
        REQUIRE(fixture.mesh.SetPosition(2, {2, -3, 0}) == MeshEditStatus::Ok);
        REQUIRE(SmoothMesh(fixture.mesh, {.strength = 1.0, .steps = 1, .smoothBoundary = smooth},
                           fixture.stop));
        // 켜면 경계의 두 이웃(1, 0)과 (3, 0)의 가운데로 0.9만큼 간다.
        CHECK(IsNear(fixture.mesh.Position(2), smooth ? Vec3d(2, -0.3, 0) : Vec3d(2, -3, 0)));
        CHECK(IsNear(fixture.mesh.Position(0), smooth ? Vec3d(0.45, 0.45, 0) : Vec3d(0, 0, 0)));
    }
}

TEST(SmoothMesh_FollowsTheWeights) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.mesh.Attributes().SetWeightLayerCount(1));
    REQUIRE(fixture.mesh.SetPosition(12, {2, 2, 6}) == MeshEditStatus::Ok);
    MeshVertexLayer& weights = *fixture.mesh.Attributes().WeightLayer(0);
    MeshSmoothSettings settings{.strength = 1.0, .steps = 1, .weights = {.layer = 0}};
    REQUIRE(SmoothMesh(fixture.mesh, settings, fixture.stop));
    CHECK(IsNear(fixture.mesh.Position(12), {2, 2, 6}));

    settings.weights.minimum = 0.5;
    REQUIRE(SmoothMesh(fixture.mesh, settings, fixture.stop));
    CHECK(IsNear(fixture.mesh.Position(12), {2, 2, 3}));

    // 1보다 큰 가중치는 1이다.
    REQUIRE(fixture.mesh.SetPosition(12, {2, 2, 6}) == MeshEditStatus::Ok);
    for (const uint32 vertex : fixture.mesh.Vertices()) {
        if (vertex != 12) {
            const Vec3d position = fixture.mesh.Position(vertex);
            REQUIRE(fixture.mesh.SetPosition(vertex, {position.x, position.y, 0}) ==
                    MeshEditStatus::Ok);
        }
    }

    REQUIRE(weights.Set(12, 8.0f) == MeshEditStatus::Ok);
    REQUIRE(SmoothMesh(fixture.mesh, settings, fixture.stop));
    CHECK(fixture.mesh.Position(12).z < 1.0e-6);
}

TEST(SmoothMesh_RefusesAndStops) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.mesh.SetPosition(12, {2, 2, 6}) == MeshEditStatus::Ok);
    const double nan = platform::PlatformMath::QuietNaN<double>();
    const MeshSmoothSettings bad[] = {{.strength = -0.1},
                                      {.strength = 1.1},
                                      {.strength = nan},
                                      {.steps = MeshSmoothSettings::MaxSteps + 1},
                                      {.weights = {.minimum = nan}}};
    for (const MeshSmoothSettings& settings : bad) {
        CHECK(SmoothMesh(fixture.mesh, settings, fixture.stop).Error() ==
              ErrorCode::InvalidArgument);
    }

    AlwaysStop stopped;
    REQUIRE(SmoothMesh(fixture.mesh, {}, stopped));
    REQUIRE(SmoothMesh(fixture.mesh, {.steps = 0}, fixture.stop));
    CHECK(IsNear(fixture.mesh.Position(12), {2, 2, 6}));

    DynamicMesh empty(fixture.allocator);
    CHECK(SmoothMesh(empty, {}, fixture.stop));
}

} // namespace

} // namespace smooth_mesh_tests_file
