// 저장한 표면에서 tile을 다시 짓는 시험이다(Docs/Design/Navigation 14.7절).
#include "NavInstancedMeshTestSupport.h"
#include "../Private/NavMeshState.h"
#include "NavStreamedLevelFixture.h"
#include "../Private/NavTileSurface.h"

#include <Base/InitializerList.h>
#include <Navigation/NavInvokerSettings.h>

namespace rocks::test::nav_surface_rebuild_tests_file {

using namespace nav_instanced_mesh;
using namespace nav_streamed_level_fixture;

namespace {

// 위 레벨의 바닥만 덮는 구멍이다(높이 ±50 cm). 아래 레벨의 바닥은 200 cm 위에 있다.
const Vec3d FlatHole(33.0, 33.0, 0.5);
constexpr double RaisedFloor = 200.0;
const Vec3d RaisedPoint(0.0, 0.0, RaisedFloor);

// height에 윗면이 있는 넓은 바닥과 경계 volume이다.
bool AddFloorAt(AttachFixture& fixture, double height) noexcept {
    return fixture.AddBox(Vec3d(0.0, 0.0, height - SlabHalfZ),
                          Vec3d(WideFloorHalf, WideFloorHalf, SlabHalfZ)) &&
           fixture.world
               ->SpawnActor<NavMeshBoundsVolume>(
                   SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), WideVolumeScale)))
               .IsOk();
}

Array<uint8> FloorData(double height, StringView layer = {}) noexcept {
    return LevelData(
        WideBox, [height](AttachFixture& f) noexcept { return AddFloorAt(f, height); }, layer);
}

// 바닥 데이터에서 모든 표면의 byte를 못 쓰게 만든 것이다.
Array<uint8> DamagedFloorData() noexcept {
    Array<uint8> none(NavigationAllocator());
    AttachFixture source({}, WorldKind::Game, nullptr, StringView(SavingLayer));
    if (!source.ready || !AddFloorAt(source, 0.0) || !source.world->BeginPlay()) {
        return none;
    }

    // World가 쥔 navmesh를 시험이 고친다. 그 World는 더 쓰지 않는다.
    auto& navMesh = const_cast<NavMesh&>(source.Navigation().AgentNavMesh(0));
    NavMesh::State* state = NavMeshInternal::MutableStateOf(navMesh);
    if (state == nullptr || state->surfaces.IsEmpty()) {
        return none;
    }

    bool made = true;
    for (auto [key, surface] : state->surfaces) {
        auto damaged = SharedPtr<navigation::NavTileSurface>::TryMake(NavigationAllocator());
        made = made && damaged && damaged.Value()->packed.TryPushBack(uint8{0x5a}).IsOk();
        if (!made) {
            return none;
        }

        damaged.Value()->minHeight = surface->minHeight;
        damaged.Value()->maxHeight = surface->maxHeight;
        surface = Move(damaged.Value());
    }

    NavLevelDataWriter writer;
    const Box<double> boxes[] = {WideBox};
    if (!made || !writer.AddAgent(navMesh, {}, boxes, source.world->Objects().Names(), true)) {
        return none;
    }

    Result<Array<uint8>> bytes = writer.Finish();
    return bytes ? Move(bytes.Value()) : Move(none);
}

template <class Fn>
bool EditPrimitive(AttachFixture& fixture, ObjectHandle component, Fn&& edit) noexcept {
    return fixture.world
        ->With<StaticMeshComponent>(component,
                                    [&](StaticMeshComponent& value) noexcept { edit(value); })
        .IsOk();
}

// 레벨을 형상 없이 편입한다. 다시 지은 바닥은 데이터에서만 온다.
ObjectHandle AdoptBare(AttachFixture& fixture, const Array<uint8>& data) noexcept {
    const ObjectHandle level = fixture.AdoptLevel(data.View());
    if (!level.IsNull()) {
        fixture.FinishAdoption(level);
    }

    return level;
}

} // namespace

TEST(NavSurfaceRebuild_RemovedModifierRestoresBytes) {
    // 구멍을 놓았다 치우면 저장한 tile과 byte까지 같다. 레벨의 형상은 World에 없다.
    const Array<uint8> data = FloorData(0.0);
    REQUIRE(!data.IsEmpty());
    AttachFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.ready && !AdoptBare(fixture, data).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    const Array<uint8> saved = TileBytes(fixture.Navigation().AgentNavMesh(0));
    const ObjectHandle hole = fixture.AddHole(Vec3d::Zero());
    REQUIRE(!hole.IsNull() && SettleTiles(fixture));
    CHECK(!HasNav(fixture, Vec3d::Zero()));
    CHECK(!SameBytes(TileBytes(fixture.Navigation().AgentNavMesh(0)), saved));
    REQUIRE(fixture.world->DestroyActor(hole));
    REQUIRE(fixture.TickAfterDestroy() && SettleTiles(fixture));
    CHECK(SameBytes(TileBytes(fixture.Navigation().AgentNavMesh(0)), saved));
}

TEST(NavSurfaceRebuild_LowerLevelShowsThroughEmptiedUpper) {
    // 위 레벨의 바닥만 막으면 아래 레벨의 바닥이 보이고, 치우면 위 레벨이 돌아온다.
    const Array<uint8> lower = FloorData(RaisedFloor);
    const Array<uint8> upper = FloorData(0.0);
    REQUIRE(!lower.IsEmpty() && !upper.IsEmpty());
    AttachFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.ready && !AdoptBare(fixture, lower).IsNull());
    const ObjectHandle top = AdoptBare(fixture, upper);
    REQUIRE(!top.IsNull() && fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const Array<uint8> saved = TileBytes(navigation.AgentNavMesh(0));
    CHECK(HasFloorAt(navigation, Vec3d::Zero()) && !HasFloorAt(navigation, RaisedPoint));

    const ObjectHandle hole = fixture.AddHole(Vec3d::Zero(), {}, FlatHole);
    REQUIRE(!hole.IsNull() && SettleTiles(fixture));
    CHECK(!HasFloorAt(navigation, Vec3d::Zero()) && HasFloorAt(navigation, RaisedPoint));
    REQUIRE(fixture.world->DestroyActor(hole));
    REQUIRE(fixture.TickAfterDestroy() && SettleTiles(fixture));
    CHECK(HasFloorAt(navigation, Vec3d::Zero()) && !HasFloorAt(navigation, RaisedPoint));
    CHECK(SameBytes(TileBytes(navigation.AgentNavMesh(0)), saved));

    REQUIRE(fixture.world->DestroyLevel(top));
    REQUIRE(SettleTiles(fixture));
    CHECK(!HasFloorAt(navigation, Vec3d::Zero()) && HasFloorAt(navigation, RaisedPoint));
}

TEST(NavSurfaceRebuild_DataWithoutSurfacesKeepsTiles) {
    // 표면을 담지 않은 데이터는 붙지만 modifier를 따르지 않는다. 레벨마다 한 번 알린다.
    const Array<uint8> data =
        FloorData(0.0, R"({ "Navigation": { "runtimeGeneration": "Static" } })");
    REQUIRE(!data.IsEmpty());
    AttachFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.ready);
    CapturedWarnings warnings("has no tile surfaces");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    REQUIRE(!AdoptBare(fixture, data).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const Array<uint8> saved = TileBytes(navigation.AgentNavMesh(0));
    REQUIRE(!fixture.AddHole(Vec3d::Zero()).IsNull() && SettleTiles(fixture));
    CHECK(warnings.Count() == 1u);
    CHECK(navigation.TileRebuildCount() == 0u);
    CHECK(SameBytes(TileBytes(navigation.AgentNavMesh(0)), saved));
}

TEST(NavSurfaceRebuild_StoredLowerTileComesBack) {
    // 아래 레벨에 표면이 없어도, 위 레벨이 비는 동안 그 저장한 tile이 보이고 잃지 않는다.
    const Array<uint8> lower =
        FloorData(RaisedFloor, R"({ "Navigation": { "runtimeGeneration": "Static" } })");
    const Array<uint8> upper = FloorData(0.0);
    REQUIRE(!lower.IsEmpty() && !upper.IsEmpty());
    AttachFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.ready && !AdoptBare(fixture, lower).IsNull());
    REQUIRE(!AdoptBare(fixture, upper).IsNull() && fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    for (int round = 0; round < 2; ++round) {
        const ObjectHandle hole = fixture.AddHole(Vec3d::Zero(), {}, FlatHole);
        REQUIRE(!hole.IsNull() && SettleTiles(fixture));
        CHECK(!HasFloorAt(navigation, Vec3d::Zero()) && HasFloorAt(navigation, RaisedPoint));
        REQUIRE(fixture.world->DestroyActor(hole));
        REQUIRE(fixture.TickAfterDestroy() && SettleTiles(fixture));
        CHECK(HasFloorAt(navigation, Vec3d::Zero()) && !HasFloorAt(navigation, RaisedPoint));
    }
}

TEST(NavSurfaceRebuild_DamagedSurfaceKeepsTile) {
    // 손상된 표면은 저장한 tile을 그대로 두고 레벨마다 한 번 알린다.
    const Array<uint8> data = DamagedFloorData();
    REQUIRE(!data.IsEmpty());
    AttachFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.ready && !AdoptBare(fixture, data).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const Array<uint8> saved = TileBytes(navigation.AgentNavMesh(0));
    CapturedWarnings warnings("has a damaged surface");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    REQUIRE(!fixture.AddHole(Vec3d::Zero(), {}, FlatHole).IsNull() && SettleTiles(fixture));
    CHECK(warnings.Count() == 1u);
    CHECK(SameBytes(TileBytes(navigation.AgentNavMesh(0)), saved));
}

TEST(NavSurfaceRebuild_ActiveTilesTakeLateGeometry) {
    // 활성 tile 모드는 켜진 좌표에 메시가 늦게 들어오면 담고, 들어온 메시를 옮기는 것은 따르지
    // 않는다.
    AttachFixture fixture{StringView(InvokerModifiersOnlyLayer)};
    REQUIRE(fixture.ready);
    const CubeMesh mesh(fixture);
    REQUIRE(mesh.ready && fixture.AddWideFloor());
    const Vec3d spot(300.0, 300.0, 0.0);
    const Vec3d beside(300.0, -400.0, 0.0);
    const ObjectHandle component = AddUnloadedMesh(fixture, Place(spot));
    REQUIRE(!component.IsNull());
    REQUIRE(EditPrimitive(fixture, component, [](StaticMeshComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Movable);
    }));
    auto invoker = fixture.world->SpawnActor<NavModifierVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d(0.0, 0.0, 5000.0), Vec3d::One())));
    REQUIRE(invoker);
    REQUIRE(fixture.Navigation().RegisterNavigationInvoker(invoker.Value(), NavInvokerSettings{}));
    REQUIRE(fixture.world->BeginPlay() && fixture.Tick() && SettleTiles(fixture));
    REQUIRE(HasNav(fixture, spot) && HasNav(fixture, beside));

    REQUIRE(LoadMesh(fixture, component, mesh) && SettleTiles(fixture));
    CHECK(!HasNav(fixture, spot));
    REQUIRE(EditPrimitive(fixture, component, [&](StaticMeshComponent& value) noexcept {
        CHECK(value.SetRelativeLocation(beside));
    }));
    REQUIRE(SettleTiles(fixture));
    CHECK(!HasNav(fixture, spot) && HasNav(fixture, beside));
    // modifier로 다시 지어도 처음 켜진 때의 형상이다.
    REQUIRE(!fixture.AddHole(spot + Vec3d(0.0, 500.0, 0.0), {}, Vec3d(0.5, 0.5, 3.0)).IsNull());
    REQUIRE(SettleTiles(fixture));
    CHECK(!HasNav(fixture, spot) && HasNav(fixture, beside));
}

} // namespace rocks::test::nav_surface_rebuild_tests_file
