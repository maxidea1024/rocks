// 저장한 navmesh를 붙인 레벨의 형상이 편입한 뒤에 오거나 아예 오지 않는 경우의 시험이다
// (Docs/Design/Navigation 14.7절). DynamicModifiersOnly에서 다시 지은 tile에도 저장할 때의 메시가
// 남아야 한다.
#include "NavInstancedMeshTestSupport.h"
#include "NavStreamedLevelFixture.h"

namespace rocks::test::nav_late_geometry_tests_file {

using namespace nav_instanced_mesh;
using namespace nav_streamed_level_fixture;

namespace {

// 메시 자리와, 그 메시와 같은 tile에 들지만 겹치지 않는 구멍 자리다.
const Vec3d MeshSpot(-1400.0, -1400.0, 0.0);
const Vec3d BesideMesh = MeshSpot + Vec3d(0.0, 350.0, 0.0);
// 메시와 다른 tile의 구멍 자리다.
const Vec3d FarSpot(1400.0, 1500.0, 0.0);

// 바닥과 메시 하나를 저장한 레벨 데이터다.
Array<uint8> FloorWithMesh() noexcept {
    return LevelData(WideBox, [](AttachFixture& f) noexcept {
        const CubeMesh mesh(f);
        return mesh.ready && f.AddWideFloor() && !AddMesh(f, mesh, Place(MeshSpot)).IsNull();
    });
}

bool AddFloor(AttachFixture& fixture, ObjectHandle level) noexcept {
    return fixture.AddBox(Vec3d(0.0, 0.0, -SlabHalfZ),
                          Vec3d(WideFloorHalf, WideFloorHalf, SlabHalfZ), level);
}

// 메시와 같은 tile을 다시 짓게 한 뒤, 구멍이 나고 메시 자리는 그대로 막혔는지다.
void CheckRebuiltTile(AttachFixture& fixture) noexcept {
    const uint64 before = fixture.Navigation().TileRebuildCount();
    REQUIRE(HasNav(fixture, BesideMesh));
    REQUIRE(!fixture.AddHole(BesideMesh).IsNull());
    REQUIRE(SettleTiles(fixture));
    CHECK(fixture.Navigation().TileRebuildCount() > before);
    CHECK(!HasNav(fixture, BesideMesh));
    CHECK(!HasNav(fixture, MeshSpot));
}

} // namespace

TEST(NavLateGeometry_MeshLoadsAfterAdoption) {
    // 다른 레벨의 tile을 이미 다시 지은 World에 레벨이 오고, 그 메시는 편입이 끝난 뒤에 읽힌다.
    const Array<uint8> bare = WideFloorData({}, {});
    const Array<uint8> data = FloorWithMesh();
    REQUIRE(!bare.IsEmpty() && !data.IsEmpty());
    AttachFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.ready);
    const CubeMesh mesh(fixture);
    REQUIRE(mesh.ready);
    const ObjectHandle home = fixture.AdoptLevel(bare.View());
    REQUIRE(!home.IsNull() && AddFloor(fixture, home));
    fixture.FinishAdoption(home);
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(!fixture.AddHole(FarSpot).IsNull());
    REQUIRE(SettleTiles(fixture));

    const ObjectHandle level = fixture.AdoptLevel(data.View());
    REQUIRE(!level.IsNull());
    const ObjectHandle component = AddUnloadedMesh(fixture, Place(MeshSpot), level);
    REQUIRE(!component.IsNull());
    fixture.FinishAdoption(level);
    REQUIRE(!HasNav(fixture, MeshSpot));
    REQUIRE(LoadMesh(fixture, component, mesh));
    REQUIRE(SettleTiles(fixture));
    CheckRebuiltTile(fixture);
}

TEST(NavLateGeometry_TileRebuiltBeforeMeshLoads) {
    // 메시를 읽기 전에 tile을 다시 짓는다. 메시가 아직 없어도 저장한 자리는 막혀 있다.
    const Array<uint8> data = FloorWithMesh();
    REQUIRE(!data.IsEmpty());
    AttachFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.ready);
    const CubeMesh mesh(fixture);
    REQUIRE(mesh.ready);
    const ObjectHandle level = fixture.AdoptLevel(data.View());
    REQUIRE(!level.IsNull() && AddFloor(fixture, level));
    const ObjectHandle component = AddUnloadedMesh(fixture, Place(MeshSpot), level);
    REQUIRE(!component.IsNull());
    fixture.FinishAdoption(level);
    REQUIRE(fixture.world->BeginPlay());
    CheckRebuiltTile(fixture);

    REQUIRE(LoadMesh(fixture, component, mesh));
    REQUIRE(SettleTiles(fixture));
    CHECK(!HasNav(fixture, MeshSpot));
    CHECK(!HasNav(fixture, BesideMesh));
}

} // namespace rocks::test::nav_late_geometry_tests_file
