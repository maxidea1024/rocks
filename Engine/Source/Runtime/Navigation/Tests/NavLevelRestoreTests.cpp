// 실행 중에 modifier가 통째로 비운 좌표에 레벨을 얹었다 내리는 시험이다(Docs/Design/Navigation
// 5.5절 떼기). 얹혀 있는 동안 modifier를 치우면, 내린 뒤 아래 바닥이 다시 나와야 한다.
#include "NavStreamedLevelFixture.h"

#include <Base/InitializerList.h>
#include <Navigation/NavLevelData.h>

namespace rocks::test::nav_level_restore_tests_file {

using namespace nav_level_attach_fixture;
using namespace nav_streamed_level_fixture;

namespace {

// 넓은 바닥을 모두 덮는 구멍이다(반 3300 cm).
const Vec3d WholeHole(33.0, 33.0, 3.0);

Array<uint8> WideData() noexcept {
    return LevelData(WideBox, [](AttachFixture& f) noexcept { return f.AddWideFloor(); });
}

NavTileCoord CenterTile(AttachFixture& fixture) noexcept {
    return TileAt(fixture.Navigation().AgentNavMesh(0), Vec3d::Zero(), DefaultTileWidth);
}

// 바닥을 모두 비우고, data를 얹은 채 구멍을 치운 뒤, 얹은 레벨을 내린다. 아래 바닥이 돌아와야 한다.
void CheckRestoredAfterCover(AttachFixture& fixture, Span<const uint8> data) noexcept {
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(HasFloorAt(navigation, Vec3d::Zero()));
    const ObjectHandle hole = fixture.AddHole(Vec3d::Zero(), {}, WholeHole);
    REQUIRE(!hole.IsNull());
    REQUIRE(SettleTiles(fixture));
    REQUIRE(navigation.AgentNavMesh(0).TileCount() == 0u);

    const ObjectHandle upper = fixture.AdoptLevel(data);
    REQUIRE(!upper.IsNull());
    fixture.FinishAdoption(upper);
    REQUIRE(fixture.world->DestroyActor(hole));
    REQUIRE(fixture.TickAfterDestroy());
    REQUIRE(SettleTiles(fixture));
    CHECK(HasFloorAt(navigation, Vec3d::Zero()));

    CapturedWarnings warnings("built for another navmesh");
    REQUIRE(warnings.ready);
    REQUIRE(fixture.world->DestroyLevel(upper));
    CHECK(warnings.Count() == 0u);
    CHECK(!navigation.IsTileUnloaded(0, CenterTile(fixture)));
    REQUIRE(SettleTiles(fixture));
    CHECK(HasFloorAt(navigation, Vec3d::Zero()));
}

} // namespace

TEST(NavLevelRestore_EmptiedLevelTile) {
    // 아래가 레벨 데이터의 tile이다.
    const Array<uint8> data = WideData();
    REQUIRE(!data.IsEmpty());
    AttachFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.ready);
    const ObjectHandle home = fixture.AdoptLevel(data.View());
    REQUIRE(!home.IsNull() && fixture.AddWideFloor(home));
    fixture.FinishAdoption(home);
    REQUIRE(fixture.world->BeginPlay());
    CheckRestoredAfterCover(fixture, data.View());
}

TEST(NavLevelRestore_EmptiedGeometryTile) {
    // 아래가 형상으로 지은 tile이다. 비운 좌표에는 쌓기 항목이 없었다.
    const Array<uint8> data = WideData();
    REQUIRE(!data.IsEmpty());
    AttachFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddWideFloor());
    REQUIRE(fixture.world->BeginPlay());
    CheckRestoredAfterCover(fixture, data.View());
}

TEST(NavLevelRestore_TileEmptyWhenSaved) {
    // 아래 레벨은 저장할 때 구멍이 덮어 tile이 없었다. 위 레벨을 내리면 지금 World로 다시 짓는다.
    const Array<uint8> holed = LevelData(WideBox, [](AttachFixture& f) noexcept {
        return f.AddWideFloor() && !f.AddHole(Vec3d::Zero(), {}, WholeHole).IsNull();
    });
    const Array<uint8> data = WideData();
    REQUIRE(!holed.IsEmpty() && !data.IsEmpty());
    AttachFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.ready);
    const ObjectHandle home = fixture.AdoptLevel(holed.View());
    REQUIRE(!home.IsNull() && fixture.AddWideFloor(home));
    fixture.FinishAdoption(home);
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(!HasFloorAt(navigation, Vec3d::Zero()));

    const ObjectHandle upper = fixture.AdoptLevel(data.View());
    REQUIRE(!upper.IsNull());
    fixture.FinishAdoption(upper);
    REQUIRE(HasFloorAt(navigation, Vec3d::Zero()));
    REQUIRE(fixture.world->DestroyLevel(upper));
    REQUIRE(SettleTiles(fixture));
    CHECK(HasFloorAt(navigation, Vec3d::Zero()));
    CHECK(!navigation.IsTileUnloaded(0, CenterTile(fixture)));

    // 마지막 레벨까지 내리면 지을 좌표가 없다.
    const NavTileCoord center = CenterTile(fixture);
    REQUIRE(fixture.world->DestroyLevel(home));
    REQUIRE(SettleTiles(fixture));
    CHECK(navigation.AgentNavMesh(0).TileCount() == 0u);
    CHECK(navigation.IsTileUnloaded(0, center));
}

// 위 레벨이 저장할 때 비운 좌표(표면만 있다)는 아래 레벨의 바닥을 가리지 않는다(ND118). 올리고
// 내리는 차례와 상관없다.
TEST(NavLevelRestore_SurfaceOnlyTileHidesNothing) {
    const Array<uint8> holed = LevelData(
        WideBox,
        [](AttachFixture& f) noexcept {
            return f.AddWideFloor() && !f.AddHole(Vec3d::Zero(), {}, WholeHole).IsNull();
        },
        StringView(ModifiersOnlyLayer));
    const Array<uint8> data = WideData();
    REQUIRE(!holed.IsEmpty() && !data.IsEmpty());
    Result<NavLevelData> opened = NavLevelData::Open(holed.View());
    REQUIRE(opened);
    REQUIRE(!opened.Value().Agents()[0].tiles.IsEmpty());
    CHECK(opened.Value().Agents()[0].tiles[0].bytes.IsEmpty());

    for (const bool holedFirst : {false, true}) {
        for (const bool dropHoled : {false, true}) {
            AttachFixture fixture;
            REQUIRE(fixture.ready);
            const ObjectHandle first = fixture.AdoptLevel(holedFirst ? holed.View() : data.View());
            REQUIRE(!first.IsNull());
            fixture.FinishAdoption(first);
            REQUIRE(fixture.world->BeginPlay());
            NavigationWorldSubsystem& navigation = fixture.Navigation();
            CHECK(HasFloorAt(navigation, Vec3d::Zero()) != holedFirst);
            CHECK(!navigation.IsTileUnloaded(0, CenterTile(fixture)));

            const ObjectHandle second = fixture.AdoptLevel(holedFirst ? data.View() : holed.View());
            REQUIRE(!second.IsNull());
            fixture.FinishAdoption(second);
            CHECK(HasFloorAt(navigation, Vec3d::Zero()));

            const NavTileCoord center = CenterTile(fixture);
            REQUIRE(fixture.world->DestroyLevel(holedFirst == dropHoled ? first : second));
            CHECK(HasFloorAt(navigation, Vec3d::Zero()) == dropHoled);
            CHECK(!navigation.IsTileUnloaded(0, center));
            REQUIRE(fixture.world->DestroyLevel(holedFirst == dropHoled ? second : first));
            CHECK(navigation.AgentNavMesh(0).TileCount() == 0u);
            CHECK(navigation.IsTileUnloaded(0, center));
        }
    }
}

} // namespace rocks::test::nav_level_restore_tests_file
