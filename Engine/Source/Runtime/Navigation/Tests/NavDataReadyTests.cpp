// navigation 자료가 준비되었는지 보는 시험이다(Docs/Design/Navigation 10.3.3·10.7절 NV10a).
#include "NavLevelAttachFixture.h"
#include "NavStreamedLevelFixture.h"
#include "NavTileJobGate.h"

#include <Core/Memory/SystemAllocator.h>
#include <Navigation/NavInvokerSettings.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Platform/PlatformMath.h>
#include <World/World.h>

namespace rocks::test::nav_data_ready_tests_file {

using namespace nav_streamed_level_fixture;
using nav_tile_job_gate::GateOpener;
using nav_tile_job_gate::TestGate;
using nav_tile_job_gate::TileJobHooksScope;
using nav_tile_job_gate::TileWorkers;

namespace {

constexpr double Near = 50.0; // cm
// 넓은 바닥 밖이지만 지은 경계(±3500) 안인 점이다. tile에 바닥이 없다.
const Vec3d BareCorner(3400.0, 3400.0, 0.0);
constexpr const char* InvokerLayer = R"({
  "Navigation": { "runtimeGeneration": "Dynamic", "generateOnlyAroundInvokers": true,
                  "activeTilesUpdateInterval": 0 }
})";

bool ReadyAt(AttachFixture& fixture, const Vec3d& point, double radius = Near) noexcept {
    return fixture.Navigation().IsDataReadyAround(point, point, radius);
}

NavTileCoord CoordAt(AttachFixture& fixture, const Vec3d& point) noexcept {
    return TileAt(fixture.Navigation().AgentNavMesh(0), point, DefaultTileWidth);
}

} // namespace

TEST(NavDataReady_BuiltFloor) {
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    CHECK(!ReadyAt(fixture, Vec3d::Zero()));
    REQUIRE(fixture.AddWideFloor());
    REQUIRE(fixture.world->BeginPlay());
    CHECK(ReadyAt(fixture, Vec3d::Zero()));
    CHECK(ReadyAt(fixture, Vec3d::Zero(), 0.0));
    CHECK(ReadyAt(fixture, Vec3d::Zero(), 3000.0));
    CHECK(fixture.Navigation().IsDataReadyAround(SouthWest, NorthEast, 500.0));

    // 지었더니 비어 있는 tile도 준비된 것이다.
    const NavTileCoord bare = CoordAt(fixture, BareCorner);
    REQUIRE(!HasFloorAt(fixture.Navigation(), BareCorner));
    CHECK(fixture.Navigation().IsTileReady(0, bare));
    CHECK(ReadyAt(fixture, BareCorner));
    CHECK(!fixture.Navigation().IsTileReady(1, bare));

    // 지은 경계의 tile 밖에 닿으면 준비되지 않았다. 아주 큰 반경도 바로 답한다.
    CHECK(!ReadyAt(fixture, BareCorner, 1000.0));
    CHECK(!ReadyAt(fixture, Vec3d(9000.0, 0.0, 0.0)));
    CHECK(!ReadyAt(fixture, Vec3d::Zero(), 1.0e12));
    CHECK(!fixture.Navigation().IsTileReady(0, NavTileCoord{100, 100}));
}

TEST(NavDataReady_BadInput) {
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddWideFloor());
    REQUIRE(fixture.world->BeginPlay());
    const double nan = platform::PlatformMath::QuietNaN<double>();
    CHECK(!ReadyAt(fixture, Vec3d::Zero(), -1.0));
    CHECK(!ReadyAt(fixture, Vec3d::Zero(), nan));
    CHECK(!ReadyAt(fixture, Vec3d::Zero(), platform::PlatformMath::Infinity<double>()));
    CHECK(!ReadyAt(fixture, Vec3d(nan, 0.0, 0.0)));
    CHECK(!fixture.Navigation().IsDataReadyAround(Vec3d::Zero(), Vec3d(0.0, nan, 0.0), Near));
}

// 붙은 tile은 다시 짓는 동안에도 준비된 것이다. 새 tile은 다 지어야 준비된다.
TEST(NavDataReady_TilesBeingBuilt) {
    TileWorkers workers(1);
    REQUIRE(workers.started);
    TestGate gate;
    TileJobHooksScope hooks(gate);
    AttachFixture fixture(StringView(DynamicLayer), WorldKind::Game, &workers.scheduler);
    GateOpener opener(gate);
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddWideFloor());
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(!fixture.AddHole(Vec3d(500.0, 500.0, 0.0)).IsNull());
    REQUIRE(fixture.AddBox(BareCorner, Vec3d(400.0, 400.0, SlabHalfZ)));
    REQUIRE(fixture.Tick());
    REQUIRE(navigation.RunningTileJobCount() > 0u);
    REQUIRE(gate.WaitEntered());

    const NavTileCoord hole = CoordAt(fixture, Vec3d(500.0, 500.0, 0.0));
    CHECK((navigation.IsTilePending(0, hole) || navigation.IsTileBuilding(0, hole)));
    CHECK(ReadyAt(fixture, Vec3d(500.0, 500.0, 0.0)));
    const NavTileCoord bare = CoordAt(fixture, BareCorner);
    CHECK((navigation.IsTilePending(0, bare) || navigation.IsTileBuilding(0, bare)));
    CHECK(!navigation.IsTileReady(0, bare));
    CHECK(!ReadyAt(fixture, BareCorner));

    gate.Open();
    REQUIRE(SettleTiles(fixture));
    CHECK(ReadyAt(fixture, BareCorner));
    CHECK(HasFloorAt(navigation, BareCorner));
}

// 내려간 셀의 tile은 준비되지 않았다. 선분은 실제로 닿는 tile만 본다.
TEST(NavDataReady_StreamedCells) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(!fixture.AdoptMain(split.main.View()).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    for (const Vec3d& point : QuadrantPoints) {
        CHECK(!ReadyAt(fixture, point));
    }

    REQUIRE(!AdoptCellOf(fixture, split, split.CellAt(SouthWest)).IsNull());
    const ObjectHandle north = AdoptCellOf(fixture, split, split.CellAt(NorthWest));
    REQUIRE(!north.IsNull());
    REQUIRE(!AdoptCellOf(fixture, split, split.CellAt(NorthEast)).IsNull());
    CHECK(ReadyAt(fixture, SouthWest) && ReadyAt(fixture, NorthWest) &&
          ReadyAt(fixture, NorthEast));
    CHECK(!ReadyAt(fixture, SouthEast));

    // 두 끝의 상자는 내려간 남동 사분면을 덮지만 선분은 그 모서리에서 566 cm 떨어져 지난다.
    const Vec3d from(-2800.0, -2000.0, 0.0);
    const Vec3d to(2000.0, 2800.0, 0.0);
    CHECK(navigation.IsDataReadyAround(from, to, 0.0));
    CHECK(navigation.IsDataReadyAround(from, to, 500.0));
    CHECK(navigation.IsDataReadyAround(to, from, 500.0));
    CHECK(!navigation.IsDataReadyAround(from, to, 600.0));
    CHECK(!navigation.IsDataReadyAround(SouthWest, SouthEast, 0.0));

    REQUIRE(fixture.world->DestroyLevel(north));
    CHECK(!ReadyAt(fixture, NorthWest));
    CHECK(!navigation.IsDataReadyAround(from, to, 0.0));
}

// 활성 tile 모드에서는 활성이 아닌 tile이 비어 있어도 준비된 것이 아니다.
TEST(NavDataReady_ActiveTiles) {
    AttachFixture fixture{StringView(InvokerLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddWideFloor());
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(fixture.Tick());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(navigation.UsesActiveTiles());
    CHECK(!ReadyAt(fixture, SouthWest));
    auto invoker = fixture.world->SpawnActor<Actor>();
    REQUIRE(invoker);
    // 자리가 있어야 둘레의 tile을 짓는다.
    auto root = fixture.world->AddComponent<SceneComponent>(invoker.Value());
    REQUIRE(root);
    auto rooted = fixture.world->With<Actor>(invoker.Value(), [&](Actor& actor) noexcept {
        return actor.SetRootComponent(root.Value());
    });
    REQUIRE(rooted);
    REQUIRE(navigation.RegisterNavigationInvoker(
        invoker.Value(), NavInvokerSettings{.generationRadius = 600.0, .removalRadius = 600.0}));
    REQUIRE(fixture.Tick());
    REQUIRE(SettleTiles(fixture));
    CHECK(ReadyAt(fixture, Vec3d::Zero(), 100.0));
    CHECK(!ReadyAt(fixture, FarPoint));
    CHECK(!ReadyAt(fixture, BareCorner));
}

} // namespace rocks::test::nav_data_ready_tests_file
