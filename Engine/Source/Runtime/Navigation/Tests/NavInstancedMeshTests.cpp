// 인스턴스 정적 메시의 navmesh 시험이다(Docs/Design/Navigation 13.7절 NV13a): 같은 자리의 일반
// 메시와 같은 navmesh, 컴포넌트 이동·회전·거울, 빠지는 인스턴스와 컴포넌트, 레벨 navigation 데이터,
// DynamicModifiersOnly의 고정과 거두기.
#include "NavInstancedMeshTestSupport.h"
#include "NavStreamedLevelFixture.h"

#include <Navigation/NavGeometryExport.h>
#include <Physics/PhysicsSettings.h>

namespace rocks::test::nav_instanced_mesh_tests_file {

using namespace nav_instanced_mesh;
using namespace nav_streamed_level_fixture;

namespace {

// 인스턴스 자리(컴포넌트 공간)다. 첫째는 회전, 둘째는 고르지 않은 scale, 셋째는 거울이다. 어느 것도
// 원점에 없다.
const Vec3d InstanceSpots[] = {Vec3d(-2000.0, -1500.0, 0.0), Vec3d(1200.0, -900.0, 0.0),
                               Vec3d(700.0, 1900.0, 0.0)};
constexpr usize InstanceCount = sizeof(InstanceSpots) / sizeof(InstanceSpots[0]);

struct Instances {
    Transform values[InstanceCount] = {Place(InstanceSpots[0], 25.0),
                                       Place(InstanceSpots[1], 0.0, Vec3d(2.0, 1.0, 1.5)),
                                       Place(InstanceSpots[2], 40.0, Vec3d(-1.0, 1.0, 1.0))};
};

bool HasNav(AttachFixture& fixture, const Vec3d& point) noexcept {
    return HasFloorAt(fixture.Navigation(), Vec3d(point.x, point.y, 0.0));
}

// 인스턴스 번호 index의 월드 자리다.
Vec3d SpotOf(AttachFixture& fixture, ObjectHandle component, int32 index) noexcept {
    auto spot = fixture.world->With<InstancedStaticMeshComponent>(
        component, [&](InstancedStaticMeshComponent& value) noexcept {
            auto at = value.GetInstanceTransform(index, true);
            CHECK(at);
            return at ? at.Value().translation : Vec3d::Zero();
        });
    return spot ? spot.Value() : Vec3d::Zero();
}

template <class Fn>
bool EditInstances(AttachFixture& fixture, ObjectHandle component, Fn&& edit) noexcept {
    return fixture.world
        ->With<InstancedStaticMeshComponent>(
            component, [&](InstancedStaticMeshComponent& value) noexcept { edit(value); })
        .IsOk();
}

} // namespace

TEST(NavInstancedMesh_MatchesOrdinaryMeshes) {
    // 떨어진 인스턴스 셋의 navmesh가 같은 자리에 놓은 일반 메시 셋과 byte까지 같다. 컴포넌트
    // 원점에는 인스턴스가 없으므로 그 자리는 걸을 수 있다.
    const Transform placements[] = {Transform::Identity(), Place(Vec3d(150.0, -80.0, 0.0), 30.0)};
    const Instances instances;
    for (const Transform& at : placements) {
        AttachFixture instanced;
        REQUIRE(instanced.ready);
        const CubeMesh mesh(instanced);
        REQUIRE(mesh.ready && instanced.AddWideFloor());
        const ObjectHandle component = AddInstanced(instanced, &mesh, at, instances.values);
        REQUIRE(!component.IsNull());

        AttachFixture ordinary;
        REQUIRE(ordinary.ready);
        const CubeMesh ordinaryMesh(ordinary);
        REQUIRE(ordinaryMesh.ready && ordinary.AddWideFloor());
        for (int32 index = 0; index < static_cast<int32>(InstanceCount); ++index) {
            Transform world;
            REQUIRE(EditInstances(instanced, component,
                                  [&](InstancedStaticMeshComponent& value) noexcept {
                                      auto read = value.GetInstanceTransform(index, true);
                                      CHECK(read);
                                      world = read ? read.Value() : Transform::Identity();
                                  }));
            REQUIRE(!AddMesh(ordinary, ordinaryMesh, world).IsNull());
        }

        REQUIRE(instanced.world->BeginPlay());
        REQUIRE(ordinary.world->BeginPlay());
        for (int32 index = 0; index < static_cast<int32>(InstanceCount); ++index) {
            CHECK(!HasNav(instanced, SpotOf(instanced, component, index)));
        }

        CHECK(HasNav(instanced, at.translation));
        CHECK(SameBytes(TileBytes(instanced.Navigation().AgentNavMesh(0)),
                        TileBytes(ordinary.Navigation().AgentNavMesh(0))));
    }
}

} // namespace rocks::test::nav_instanced_mesh_tests_file
