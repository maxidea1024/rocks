// 인스턴스 정적 메시의 navmesh 시험이다(Docs/Design/Navigation 13.7절 NV13a): 같은 자리의 일반
// 메시와 같은 navmesh, 컴포넌트 이동·회전·거울, 빠지는 인스턴스와 컴포넌트, 레벨 navigation 데이터,
// DynamicModifiersOnly의 고정과 거두기, 형상 내보내기 값(NV13c).
#include "NavInstancedMeshTestSupport.h"
#include "NavStreamedLevelFixture.h"

#include <Config/CVarAccess.h>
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

TEST(NavInstancedMesh_FollowsComponentTransform) {
    // 컴포넌트를 옮기고, 돌리고, 거울로 뒤집어도 인스턴스 자리에만 구멍이 난다.
    AttachFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.ready);
    const CubeMesh mesh(fixture);
    REQUIRE(mesh.ready && fixture.AddWideFloor());
    const Instances instances;
    const ObjectHandle component =
        AddInstanced(fixture, &mesh, Transform::Identity(), instances.values);
    REQUIRE(!component.IsNull());
    REQUIRE(EditInstances(fixture, component, [](InstancedStaticMeshComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Movable);
    }));
    REQUIRE(fixture.world->BeginPlay());

    const Transform placements[] = {Place(Vec3d(300.0, 200.0, 0.0)),
                                    Place(Vec3d(300.0, 200.0, 0.0), 75.0),
                                    Place(Vec3d(-200.0, 100.0, 0.0), 0.0, Vec3d(1.0, -1.0, 1.0))};
    for (const Transform& at : placements) {
        Vec3d before[InstanceCount];
        for (usize index = 0; index < InstanceCount; ++index) {
            before[index] = SpotOf(fixture, component, static_cast<int32>(index));
        }

        REQUIRE(
            EditInstances(fixture, component, [&](InstancedStaticMeshComponent& value) noexcept {
                CHECK(value.SetRelativeTransform(at));
            }));
        REQUIRE(SettleTiles(fixture));
        for (usize index = 0; index < InstanceCount; ++index) {
            CHECK(HasNav(fixture, before[index]));
            CHECK(!HasNav(fixture, SpotOf(fixture, component, static_cast<int32>(index))));
        }

        CHECK(HasNav(fixture, at.translation));

        // 바뀐 tile만 지은 것이 새로 지은 World와 같다. full의 설정 문맥이 이 스레드의 CVar 묶음을
        // 가져가면 다음 차례에 fixture를 Tick할 수 없다.
        const cvar::ContextLaneBinding lane{fixture.settings.Context()};
        AttachFixture full;
        REQUIRE(full.ready);
        const CubeMesh fullMesh(full);
        REQUIRE(fullMesh.ready && full.AddWideFloor());
        REQUIRE(!AddInstanced(full, &fullMesh, at, instances.values).IsNull());
        REQUIRE(full.world->BeginPlay());
        CHECK(SameBytes(TileBytes(fixture.Navigation().AgentNavMesh(0)),
                        TileBytes(full.Navigation().AgentNavMesh(0))));
    }
}

TEST(NavInstancedMesh_LeavesOutWhatHasNoBody) {
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    const CubeMesh mesh(fixture);
    REQUIRE(mesh.ready);
    const auto surfaces = [&](NavGeometry& geometry) noexcept {
        CHECK(CollectNavGeometry(*fixture.world, PhysicsSettings{}, NavAreaTable(), geometry));
        CHECK(geometry.TriangleCount() == 0u);
        return geometry.instancedSurfaces.Size();
    };

    // 인스턴스가 없거나 메시를 읽기 전이면 형상이 없다.
    const Instances instances;
    const ObjectHandle empty = AddInstanced(fixture, &mesh, Transform::Identity(), {});
    const ObjectHandle waiting =
        AddInstanced(fixture, nullptr, Transform::Identity(), instances.values);
    REQUIRE(!empty.IsNull() && !waiting.IsNull());
    REQUIRE(EditInstances(fixture, empty, [](InstancedStaticMeshComponent& value) noexcept {
        CHECK(!value.IsNavigationRelevant());
    }));
    {
        NavGeometry geometry;
        CHECK(surfaces(geometry) == 0u);
    }

    // scale이 0에 가까운 자리와 float로 옮길 수 없게 먼 자리만 빠진다. 월드 scale로 본다.
    const Transform mixed[] = {Place(InstanceSpots[0]),
                               Place(InstanceSpots[1], 0.0, Vec3d(1.0e-5, 1.0e-5, 1.0e-5)),
                               Place(Vec3d(1.0e32, 0.0, 0.0)), Place(InstanceSpots[2])};
    const ObjectHandle partial = AddInstanced(fixture, &mesh, Transform::Identity(), mixed);
    REQUIRE(!partial.IsNull());
    {
        NavGeometry geometry;
        REQUIRE(surfaces(geometry) == 1u);
        const NavInstancedSurface& surface = *geometry.instancedSurfaces[0];
        REQUIRE(surface.transforms.Size() == 2u);
        CHECK(surface.transforms[0].translation == InstanceSpots[0]);
        CHECK(surface.transforms[1].translation == InstanceSpots[2]);
    }

    // disableCollision이면 관여가 아니다.
    REQUIRE(EditInstances(fixture, partial, [](InstancedStaticMeshComponent& value) noexcept {
        CHECK(value.IsNavigationRelevant());
        CHECK(value.SetDisableCollision(true));
        CHECK(!value.IsNavigationRelevant());
    }));
    NavGeometry geometry;
    CHECK(surfaces(geometry) == 0u);
}

TEST(NavInstancedMesh_GeometryExportValues) {
    // Always는 충돌을 끈 메시와 disableCollision인 인스턴스도 navmesh에서 뺀다. Never는 충돌이
    // 있어도 빼지 않는다. 실행 중에 바꾸면 tile을 다시 짓는다.
    AttachFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.ready);
    const CubeMesh mesh(fixture);
    REQUIRE(mesh.ready && fixture.AddWideFloor());
    const Transform instances[] = {Place(InstanceSpots[0]), Place(InstanceSpots[1])};
    const ObjectHandle instanced = AddInstanced(fixture, &mesh, Transform::Identity(), instances);
    const ObjectHandle ordinary = AddMesh(fixture, mesh, Place(InstanceSpots[2]));
    REQUIRE(!instanced.IsNull() && !ordinary.IsNull());
    REQUIRE(fixture.world->BeginPlay());
    const auto exportBoth = [&](NavigationGeometryExport value) noexcept {
        const auto set = [value](StaticMeshComponent& component) noexcept {
            CHECK(component.SetNavigationGeometryExport(value));
        };
        CHECK(fixture.world->With<StaticMeshComponent>(instanced, set));
        CHECK(fixture.world->With<StaticMeshComponent>(ordinary, set));
        CHECK(SettleTiles(fixture));
    };
    const auto blocks = [&](bool blocked) noexcept {
        for (const Vec3d& spot : InstanceSpots) {
            CHECK(HasNav(fixture, spot) == !blocked);
        }
    };

    blocks(true);
    exportBoth(NavigationGeometryExport::Never);
    blocks(false);
    exportBoth(NavigationGeometryExport::WhenCollidable);
    blocks(true);

    REQUIRE(EditInstances(fixture, instanced, [](InstancedStaticMeshComponent& value) noexcept {
        CHECK(value.SetDisableCollision(true));
    }));
    REQUIRE(
        fixture.world->With<StaticMeshComponent>(ordinary, [](StaticMeshComponent& value) noexcept {
            CHECK(value.SetCollisionEnabled(CollisionEnabled::NoCollision));
        }));
    REQUIRE(SettleTiles(fixture));
    blocks(false);
    exportBoth(NavigationGeometryExport::Always);
    blocks(true);
    exportBoth(NavigationGeometryExport::Never);
    blocks(false);

    // 인스턴스 메시도 컴포넌트 충돌을 끈 채 Always면 넣는다.
    REQUIRE(EditInstances(fixture, instanced, [](InstancedStaticMeshComponent& value) noexcept {
        CHECK(value.SetDisableCollision(false));
        CHECK(value.SetCollisionEnabled(CollisionEnabled::NoCollision));
    }));
    exportBoth(NavigationGeometryExport::Always);
    blocks(true);
    CHECK(fixture.Navigation().BuildCount() == 1u);
}

TEST(NavInstancedMesh_LevelDataMatchesBuild) {
    // 저장한 레벨 데이터를 붙인 navmesh가 형상으로 바로 지은 것과 같다.
    const Instances instances;
    const auto place = [&](AttachFixture& fixture) noexcept {
        const CubeMesh mesh(fixture);
        return mesh.ready && fixture.AddWideFloor() &&
               !AddInstanced(fixture, &mesh, Transform::Identity(), instances.values).IsNull();
    };
    const Array<uint8> data = LevelData(WideBox, place);
    REQUIRE(!data.IsEmpty());
    AttachFixture built;
    REQUIRE(built.ready && place(built) && built.world->BeginPlay());
    AttachFixture attached;
    REQUIRE(attached.ready);
    REQUIRE(!attached.AdoptLevel(data.View()).IsNull());
    REQUIRE(attached.world->BeginPlay());
    CHECK(attached.Navigation().BuildCount() == 0u);
    CHECK(SameBytes(TileBytes(built.Navigation().AgentNavMesh(0)),
                    TileBytes(attached.Navigation().AgentNavMesh(0))));
    for (const Vec3d& spot : InstanceSpots) {
        CHECK(!HasNav(attached, spot));
    }
}

TEST(NavInstancedMesh_ModifiersOnlyFreezes) {
    // 시작할 때 고정한 인스턴스 형상은 옮겨도 그대로이고, 구멍을 놓아 tile을 다시 지을 때 남는다.
    AttachFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.ready);
    const CubeMesh mesh(fixture);
    REQUIRE(mesh.ready && fixture.AddWideFloor());
    const Instances instances;
    const ObjectHandle component =
        AddInstanced(fixture, &mesh, Transform::Identity(), instances.values);
    REQUIRE(!component.IsNull());
    REQUIRE(EditInstances(fixture, component, [](InstancedStaticMeshComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Movable);
    }));
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    CHECK(navigation.FrozenInstancedCount() == 1u);
    REQUIRE(EditInstances(fixture, component, [](InstancedStaticMeshComponent& value) noexcept {
        CHECK(value.SetRelativeLocation(Vec3d(0.0, 600.0, 0.0)));
    }));
    REQUIRE(SettleTiles(fixture));
    CHECK(navigation.TileRebuildCount() == 0u);

    const Vec3d hole = InstanceSpots[0] + Vec3d(400.0, 0.0, 0.0);
    REQUIRE(HasNav(fixture, hole));
    REQUIRE(!fixture.AddHole(hole).IsNull());
    REQUIRE(SettleTiles(fixture));
    CHECK(navigation.TileRebuildCount() > 0u);
    CHECK(!HasNav(fixture, hole));
    CHECK(!HasNav(fixture, InstanceSpots[0]));
    CHECK(HasNav(fixture, InstanceSpots[0] + Vec3d(0.0, 600.0, 0.0)));
    CHECK(navigation.FrozenInstancedCount() == 1u);
}

TEST(NavInstancedMesh_LeavesOutPendingDestroy) {
    // 파괴를 요청한 메시는 등록이 풀리기 전이라도 그 Tick에 짓는 tile에 들지 않는다(일반 메시와
    // 같다). scheduler가 없어 tile은 그 Tick에 짓는다.
    AttachFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.ready);
    const CubeMesh mesh(fixture);
    REQUIRE(mesh.ready && fixture.AddWideFloor());
    const Instances instances;
    const ObjectHandle component =
        AddInstanced(fixture, &mesh, Transform::Identity(), instances.values);
    REQUIRE(!component.IsNull());
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(!HasNav(fixture, InstanceSpots[0]));

    ObjectHandle owner;
    REQUIRE(EditInstances(fixture, component, [&](InstancedStaticMeshComponent& value) noexcept {
        owner = value.GetOwner();
    }));
    // tile 경계가 어디든 둘 가운데 하나는 인스턴스가 놓인 tile에 든다.
    const Vec3d holes[] = {InstanceSpots[0] - Vec3d(400.0, 0.0, 0.0),
                           InstanceSpots[0] + Vec3d(400.0, 0.0, 0.0)};
    for (const Vec3d& hole : holes) {
        REQUIRE(!fixture.AddHole(hole).IsNull());
    }

    REQUIRE(fixture.world->DestroyActor(owner));
    REQUIRE(fixture.Tick());
    CHECK(!HasNav(fixture, holes[0]) && !HasNav(fixture, holes[1]));
    CHECK(HasNav(fixture, InstanceSpots[0]));
}

TEST(NavInstancedMesh_UnloadedCellDropsFrozen) {
    // 셀이 고정한 인스턴스 형상은 셀을 내리면 거둬진다. 여러 번 되풀이해도 쌓이지 않는다. 처음에는
    // 구멍이 tile을 다시 짓게 해 World 전체를 고정하고, 그 뒤에는 편입한 셀만 고정한다.
    const Instances instances;
    const SplitLevel split = Split(
        LevelData(
            WideBox,
            [&](AttachFixture& f) noexcept {
                const CubeMesh mesh(f);
                return mesh.ready && f.AddWideFloor() &&
                       !AddInstanced(f, &mesh, Transform::Identity(), instances.values).IsNull();
            }),
        QuadrantChunk);
    REQUIRE(split.ready);
    AttachFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.ready);
    const CubeMesh mesh(fixture);
    REQUIRE(mesh.ready);
    const ObjectHandle main = fixture.AdoptMain(split.main.View());
    REQUIRE(!main.IsNull());
    fixture.FinishAdoption(main);
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const Vec3d hole = InstanceSpots[0] + Vec3d(400.0, 0.0, 0.0);
    constexpr int Rounds = 4;
    for (int round = 0; round < Rounds; ++round) {
        const ObjectHandle cell = AdoptCellOf(fixture, split, split.CellAt(SouthWest));
        REQUIRE(!cell.IsNull());
        REQUIRE(fixture.AddBox(Vec3d(0.0, 0.0, -SlabHalfZ),
                               Vec3d(WideFloorHalf, WideFloorHalf, SlabHalfZ), cell));
        REQUIRE(
            !AddInstanced(fixture, &mesh, Transform::Identity(), instances.values, cell).IsNull());
        fixture.FinishAdoption(cell);
        if (round == 0) {
            REQUIRE(!fixture.AddHole(hole).IsNull());
        }

        REQUIRE(SettleTiles(fixture));
        REQUIRE(navigation.GeometryFreezeCount() == 1u);
        CHECK(navigation.FrozenInstancedCount() == 1u);
        CHECK(!HasNav(fixture, hole));
        CHECK(!HasNav(fixture, InstanceSpots[0]));
        REQUIRE(fixture.world->DestroyLevel(cell));
        REQUIRE(fixture.TickAfterDestroy() && SettleTiles(fixture));
        CHECK(navigation.FrozenInstancedCount() == 0u);
    }
}

} // namespace rocks::test::nav_instanced_mesh_tests_file
