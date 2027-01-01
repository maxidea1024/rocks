#include "../../../Runtime/Navigation/Tests/NavTestGeometry.h"
#include "MeshBatchTestScene.h"

#include <Core/Math/Rotator.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavMeshTileBytes.h>
#include <Physics/PhysicsSettings.h>
#include <World/Actor.h>
#include <string.h>

// 레벨 메시 묶기 앞뒤의 navmesh 시험이다(Docs/Design/Navigation 13.7절): 원본 Actor로 지은
// navmesh와 묶은 인스턴스 메시로 지은 navmesh가 byte까지 같다. 충돌을 끈 Actor도 같다.
namespace rocks::mesh_batch_test::mesh_batch_navigation_file {

namespace {

constexpr uint64 NavigationSalt = 120;
constexpr double FloorHalf = 3000.0;
// 기본 agent가 오르지 못하는 메시의 반 크기(cm)다.
constexpr double WallHalf = 100.0;
// 충돌을 끈 의자의 자리다.
const Vec3d GhostSpot(-1500.0, 1400.0, 0.0);

Transform Turned(const Vec3d& location, double yaw, const Vec3d& scale) noexcept {
    return Transform(Rotator<double>(0.0, yaw, 0.0).ToQuaternion(), location, scale);
}

// 바닥 위에 world의 형상을 놓고 지은 navmesh다.
NavMesh BuildOver(World& world) noexcept {
    NavGeometry geometry;
    CHECK(test::nav_test_geometry::AddFloor(geometry, -FloorHalf, -FloorHalf, FloorHalf, FloorHalf,
                                            0.0));
    CHECK(CollectNavGeometry(world, PhysicsSettings{}, NavAreaTable(), geometry));
    return test::nav_test_geometry::BuildDefault(
        geometry, test::nav_test_geometry::Bounds(-FloorHalf, -FloorHalf, -500.0, FloorHalf,
                                                  FloorHalf, 1000.0));
}

bool HasNavAt(NavMesh& navMesh, const Vec3d& point) noexcept {
    return navMesh.ProjectPoint(point, Vec3d(30.0, 30.0, 50.0)).IsOk();
}

} // namespace

TEST(MeshBatchNavigation_BatchKeepsNavMesh) {
    MeshBatchScene scene("mesh-batch-navigation");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.scene.env.allocator;
    const Transform chairs[] = {Turned(Vec3d(-2000.0, -1500.0, 0.0), 25.0, Vec3d::One()),
                                Turned(Vec3d(1200.0, -900.0, 0.0), 0.0, Vec3d(2.0, 1.0, 1.5)),
                                Turned(Vec3d(700.0, 1900.0, 0.0), 40.0, Vec3d(-1.0, 1.0, 1.0))};
    Array<uint8> before(allocator);
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, NavigationSalt);
        REQUIRE(author.ready);
        Array<ObjectHandle> meshes(allocator);
        for (const Transform& chair : chairs) {
            REQUIRE(meshes.TryPushBack(author.Mesh(ChairMesh, chair)));
        }

        const ObjectHandle ghost = author.Mesh(ChairMesh, Turned(GhostSpot, 0.0, Vec3d::One()));
        REQUIRE(meshes.TryPushBack(ghost));
        REQUIRE(author.Edit<Actor>(author.OwnerOf(ghost), [](Actor& value) noexcept {
            return value.SetActorEnableCollision(false);
        }));
        REQUIRE(author.Save());
        for (const ObjectHandle mesh : meshes) {
            REQUIRE(ApplyCubeMesh(scene.scene, author.GetWorld(), mesh, WallHalf));
        }

        NavMesh navMesh = BuildOver(author.GetWorld());
        REQUIRE(navMesh.IsValid());
        for (const Transform& chair : chairs) {
            CHECK(!HasNavAt(navMesh, chair.translation));
        }

        CHECK(HasNavAt(navMesh, GhostSpot));
        REQUIRE(navigation::AppendTileBytes(navMesh, before));
    }

    REQUIRE(scene.Batch());
    OpenedBatch opened(scene.scene, BatchPrefabId);
    REQUIRE(opened.ready);
    CHECK(opened.components.Size() == 2);
    for (const ObjectHandle component : opened.components) {
        REQUIRE(ApplyCubeMesh(scene.scene, opened.world.Get(), component, WallHalf));
    }

    NavMesh navMesh = BuildOver(opened.world.Get());
    REQUIRE(navMesh.IsValid());
    CHECK(HasNavAt(navMesh, Vec3d::Zero()));
    CHECK(HasNavAt(navMesh, GhostSpot));
    for (const Transform& chair : chairs) {
        CHECK(!HasNavAt(navMesh, chair.translation));
    }

    Array<uint8> after(allocator);
    REQUIRE(navigation::AppendTileBytes(navMesh, after));
    REQUIRE(!before.IsEmpty() && before.Size() == after.Size());
    CHECK(memcmp(before.Data(), after.Data(), before.Size()) == 0);
}

} // namespace rocks::mesh_batch_test::mesh_batch_navigation_file
