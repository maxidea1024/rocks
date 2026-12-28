#include "DynamicMeshCollisionTestSupport.h"

#include <DynamicMeshFramework/DynamicMeshActor.generated.h>
#include <DynamicMeshFramework/DynamicMeshActor.h>

// 편집 메시 Actor 시험이다(Docs/Design/DynamicMesh 6.6절).
namespace dynamic_mesh_actor_tests_file {

using namespace dynamic_mesh_collision_test;

constexpr double CubeTop = 50.0;

TEST(DynamicMeshActor_StartsLikeUnreal) {
    CollisionBench bench;
    REQUIRE(bench.ready);
    const auto actor = bench.world->SpawnActor<DynamicMeshActor>();
    REQUIRE(actor);
    ObjectHandle root;
    REQUIRE(
        bench.world->With<DynamicMeshActor>(actor.Value(), [&](DynamicMeshActor& value) noexcept {
            root = value.DynamicMeshComponentHandle();
            CHECK(value.RootComponent() == root);
        }));
    REQUIRE(bench.world->With<DynamicMeshComponent>(root, [](DynamicMeshComponent& mesh) noexcept {
        CHECK(mesh.Mobility() == ComponentMobility::Movable);
        CHECK(mesh.CollisionProfileName() == StringView("BlockAll"));
        CHECK(!mesh.GeneratesOverlapEvents() && !mesh.UsesComplexCollision());
        CHECK(mesh.Complexity() == CollisionComplexity::Default);
        CHECK(mesh.IsMeshEmpty());
    }));

    // 삼각형을 충돌에 넣으면 바로 부딪친다.
    bench.component = root;
    CHECK(bench.Misses(0.0, 0.0));
    REQUIRE(bench.Edit([](DynamicMeshComponent& mesh) noexcept {
        mesh.SetComplexAsSimpleCollision(true);
        return mesh.ResetMeshToCube();
    }));
    // 윗면의 두 삼각형이 만나는 대각선을 피한다.
    CHECK(bench.HitsAt(10.0, 20.0, CubeTop) && bench.HitsAt(10.0, 20.0, CubeTop, true));
    CHECK(bench.Misses(CubeTop + 5.0, 0.0));
    REQUIRE(bench.Edit([](DynamicMeshComponent& mesh) noexcept { return mesh.ResetMesh(); }));
    CHECK(bench.Misses(0.0, 0.0));
}

} // namespace dynamic_mesh_actor_tests_file
