#include "MeshOperationTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <MeshOperations/DiffuseMesh.h>
#include <MeshOperations/OffsetMeshImplicit.h>
#include <MeshOperations/SmoothMeshImplicit.h>
#include <Platform/PlatformMath.h>

// 행렬을 풀어 정점을 옮기는 계산의 시험이다(Docs/Design/MeshModeling 4.4절).
namespace implicit_mesh_tests_file {

using namespace rocks;
using namespace rocks::mesh_operation_test;

namespace {

constexpr uint32 GridSize = 20;
constexpr uint32 Middle = 10 * (GridSize + 1) + 10;

struct Fixture {
    // 정점마다 높이가 다른 격자다. 경계는 평평하다.
    bool Start(double origin = 0.0) noexcept {
        if (!BuildFlatGrid(mesh, GridSize)) {
            return false;
        }

        for (const uint32 vertex : mesh.Vertices()) {
            Vec3d position = mesh.Position(vertex);
            if (!mesh.IsBoundaryVertex(vertex)) {
                position.z = static_cast<double>((vertex * 7919u) % 101u) / 50.0;
            }

            position += Vec3d(origin, origin, origin);
            if (mesh.SetPosition(vertex, position) != MeshEditStatus::Ok) {
                return false;
            }
        }

        return true;
    }

    // 이웃의 가운데에서 벗어난 높이의 합이다.
    double Roughness() const noexcept {
        double sum = 0.0;
        for (const uint32 vertex : mesh.Vertices()) {
            if (mesh.IsBoundaryVertex(vertex)) {
                continue;
            }

            double center = 0.0;
            uint32 count = 0;
            for (const uint32 neighbor : mesh.VertexNeighbors(vertex)) {
                center += mesh.Position(neighbor).z;
                ++count;
            }

            sum += math::Abs(mesh.Position(vertex).z - center / count);
        }

        return sum;
    }

    SystemAllocator allocator;
    DynamicMesh mesh{allocator};
    NeverStop stop;
};

TEST(SmoothMeshImplicit_FlattensAndKeepsTheBoundary) {
    for (const bool preserveUvs : {false, true}) {
        Fixture fixture;
        REQUIRE(fixture.Start());
        const double before = fixture.Roughness();
        REQUIRE(SmoothMeshImplicit(fixture.mesh, {.smoothness = 0.3, .preserveUvs = preserveUvs},
                                   fixture.stop));
        const double weak = fixture.Roughness();
        CHECK(weak < before * 0.7);
        CHECK(IsNear(fixture.mesh.Position(5), {5, 0, 0}, 0.0));

        Fixture strong;
        REQUIRE(strong.Start());
        REQUIRE(SmoothMeshImplicit(strong.mesh, {.smoothness = 1.0, .preserveUvs = preserveUvs},
                                   strong.stop));
        CHECK(strong.Roughness() < weak);
        CHECK(IsSound(strong.mesh));
    }
}

// 푼 자리는 (LᵀL + W)x = Wp를 만족한다. 이웃이 모두 여섯이고 경계가 먼 가운데에서 직접 센다.
TEST(SmoothMeshImplicit_SolvesTheSystem) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    DynamicMesh before(fixture.allocator);
    REQUIRE(before.CopyFrom(fixture.mesh));
    REQUIRE(
        SmoothMeshImplicit(fixture.mesh, {.smoothness = 0.4, .preserveUvs = false}, fixture.stop));
    const auto laplacian = [&](uint32 vertex) noexcept {
        Vec3d sum;
        for (const uint32 neighbor : fixture.mesh.VertexNeighbors(vertex)) {
            sum += fixture.mesh.Position(neighbor) - fixture.mesh.Position(vertex);
        }

        return sum;
    };
    Vec3d residual = laplacian(Middle) * -6.0;
    for (const uint32 neighbor : fixture.mesh.VertexNeighbors(Middle)) {
        residual += laplacian(neighbor);
    }

    const double power = 0.4 * 0.4 / 50.0 * fixture.mesh.VertexCount();
    residual += (fixture.mesh.Position(Middle) - before.Position(Middle)) * (1.0 / (power * power));
    CHECK(residual.Length() < 1.0e-9);
}

// 원점에서 멀리 있어도 결과가 같다.
TEST(SmoothMeshImplicit_IgnoresTheOrigin) {
    constexpr double Far = 1.0e6;
    Fixture near;
    Fixture far;
    REQUIRE(near.Start() && far.Start(Far));
    REQUIRE(SmoothMeshImplicit(near.mesh, {}, near.stop));
    REQUIRE(SmoothMeshImplicit(far.mesh, {}, far.stop));
    for (const uint32 vertex : near.mesh.Vertices()) {
        CHECK(IsNear(near.mesh.Position(vertex) + Vec3d(Far, Far, Far), far.mesh.Position(vertex),
                     1.0e-6));
    }
}

TEST(SmoothMeshImplicit_FollowsTheWeights) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.mesh.Attributes().SetWeightLayerCount(1));
    const uint32 free = Middle + 4;
    REQUIRE(fixture.mesh.Attributes().WeightLayer(0)->Set(free, 1.0f) == MeshEditStatus::Ok);
    const Vec3d held = fixture.mesh.Position(Middle);
    const Vec3d moved = fixture.mesh.Position(free);
    REQUIRE(SmoothMeshImplicit(fixture.mesh, {.weights = {.layer = 0}}, fixture.stop));
    CHECK(IsNear(fixture.mesh.Position(Middle), held, 1.0e-6));
    CHECK(!IsNear(fixture.mesh.Position(free), moved, 1.0e-2));
}

// 닫힌 메시는 줄어들고, 부피를 메우면 덜 준다.
TEST(SmoothMeshImplicit_CorrectsTheVolume) {
    double volumes[2] = {};
    for (const bool correct : {false, true}) {
        Fixture fixture;
        REQUIRE(BuildCubeMesh(fixture.mesh, 10.0));
        REQUIRE(SmoothMeshImplicit(fixture.mesh,
                                   {.smoothness = 2.0, .volumeCorrection = correct ? 0.2 : 0.0},
                                   fixture.stop));
        volumes[correct ? 1 : 0] = Volume(fixture.mesh);
    }

    CHECK(volumes[0] > 0.0 && volumes[1] > volumes[0]);
}

TEST(DiffuseMesh_SmoothsMoreWithEveryStep) {
    for (const bool preserveUvs : {false, true}) {
        double last = 0.0;
        for (const uint32 steps : {0u, 1u, 5u}) {
            Fixture fixture;
            REQUIRE(fixture.Start());
            REQUIRE(DiffuseMesh(fixture.mesh, {.steps = steps, .preserveUvs = preserveUvs},
                                fixture.stop));
            CHECK(steps == 0 || fixture.Roughness() < last);
            CHECK(IsNear(fixture.mesh.Position(0), {0, 0, 0}, 0.0));
            last = fixture.Roughness();
        }
    }
}

// 평평한 판의 가운데는 민 거리에 가깝고, 경계로 갈수록 줄어 경계는 그대로다.
TEST(OffsetMeshImplicit_KeepsTheShape) {
    for (const double distance : {2.0, -2.0}) {
        Fixture fixture;
        REQUIRE(BuildFlatGrid(fixture.mesh, GridSize));
        REQUIRE(OffsetMeshImplicit(fixture.mesh, {.distance = distance, .smoothness = 2.0},
                                   fixture.stop));
        const double sign = distance < 0.0 ? -1.0 : 1.0;
        CHECK(fixture.mesh.Position(Middle).z * sign > 1.0);
        CHECK(fixture.mesh.Position(Middle).z * sign > fixture.mesh.Position(Middle - 9).z * sign);
        CHECK(IsNear(fixture.mesh.Position(5), {5, 0, 0}, 0.0));
    }

    // 밀지 않으면 굴곡이 그대로다.
    Fixture still;
    REQUIRE(still.Start());
    const Vec3d before = still.mesh.Position(Middle);
    REQUIRE(OffsetMeshImplicit(still.mesh, {.distance = 0.0}, still.stop));
    CHECK(IsNear(still.mesh.Position(Middle), before, 1.0e-9));
}

TEST(ImplicitMesh_RefusesAndStops) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const double nan = platform::PlatformMath::QuietNaN<double>();
    for (const double bad : {-1.0, 101.0, nan}) {
        CHECK(SmoothMeshImplicit(fixture.mesh, {.smoothness = bad}, fixture.stop).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(SmoothMeshImplicit(fixture.mesh, {.volumeCorrection = bad}, fixture.stop).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(DiffuseMesh(fixture.mesh, {.strength = bad}, fixture.stop).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(OffsetMeshImplicit(fixture.mesh, {.smoothness = bad}, fixture.stop).Error() ==
              ErrorCode::InvalidArgument);
    }

    CHECK(OffsetMeshImplicit(fixture.mesh, {.distance = nan}, fixture.stop).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(DiffuseMesh(fixture.mesh, {.steps = MeshDiffusionSettings::MaxSteps + 1}, fixture.stop)
              .Error() == ErrorCode::InvalidArgument);

    const Vec3d before = fixture.mesh.Position(Middle);
    AlwaysStop stopped;
    REQUIRE(SmoothMeshImplicit(fixture.mesh, {}, stopped));
    REQUIRE(DiffuseMesh(fixture.mesh, {}, stopped));
    REQUIRE(OffsetMeshImplicit(fixture.mesh, {}, stopped));
    REQUIRE(DiffuseMesh(fixture.mesh, {.strength = 0.0}, fixture.stop));
    REQUIRE(SmoothMeshImplicit(fixture.mesh, {.smoothness = 0.0}, fixture.stop));
    CHECK(IsNear(fixture.mesh.Position(Middle), before, 0.0));

    // 풀 정점이 없는 메시다.
    DynamicMesh single(fixture.allocator);
    REQUIRE(BuildFlatGrid(single, 1));
    CHECK(SmoothMeshImplicit(single, {.smoothness = 50.0}, fixture.stop));
    CHECK(DiffuseMesh(single, {}, fixture.stop));
    CHECK(OffsetMeshImplicit(single, {}, fixture.stop));
}

} // namespace

} // namespace implicit_mesh_tests_file
