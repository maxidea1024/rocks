// 저장 navmesh에서 Actor를 빼는 내보내기 시험이다(Docs/Design/Navigation 8.8·8.10절 NV9d): 벽·구멍·
// nav 관여 Component·링크를 뺀 byte가 그것 없이 지은 World의 byte와 같음, 층에 든 바닥의 빈 좌표,
// agent 둘, 빈 목록, 레벨 상자 밖 Actor, 없는 handle, 받지 않는 World, 짓는 중인 tile 세기.
#include "NavLevelAttachFixture.h"
#include "NavTestGeometry.h"
#include "NavTileJobGate.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavTileCoord.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <World/World.h>

namespace rocks::test::nav_layered_export_tests_file {

using namespace nav_level_attach_fixture;
using nav_test_geometry::BlockProfileName;
using nav_tile_job_gate::GateOpener;
using nav_tile_job_gate::TestGate;
using nav_tile_job_gate::TileJobHooksScope;
using nav_tile_job_gate::TileWorkers;

namespace {

// 서로 다른 tile에 있고 입력 범위도 겹치지 않는 점(cm)들이다.
const Vec3d SouthWest(-2500.0, -2500.0, 0.0);
const Vec3d Middle(500.0, 500.0, 0.0);
const Vec3d NorthEast(2500.0, 2500.0, 0.0);
const Vec3d BlockHalf(100.0, 100.0, 100.0); // cm
const Vec3d IslandHalf(400.0, 400.0, SlabHalfZ);
// 섬 바닥 윗면을 z = 0에 맞춘다.
const Vec3d IslandSink(0.0, 0.0, -SlabHalfZ);
// 평평한 바닥 위 링크의 끝점(proxy 기준 cm)이다.
constexpr double FlatLinkHalf = 200.0;
constexpr double FlatLinkZ = 10.0;
// 떨어지는 링크의 끝점 높이와, 그 아래 받침의 반 크기(cm)다.
constexpr double FallStartZ = 150.0;
const Vec3d LedgeHalf(100.0, 100.0, 50.0);
// 옆 레벨의 위치(cm)다. 첫 레벨 상자와 tile이 겹치지 않는다.
const Vec3d OtherLevelOffset(8.0 * DefaultTileWidth, 0.0, 0.0);
// worker가 둘일 때 하나만 tile job에 쓰는 설정이다(나머지 하나는 내보내기의 빌드가 쓴다).
constexpr const char* OneJobLayer = R"({ "Navigation": { "maxSimultaneousTileJobs": 1 } })";
constexpr uint32 GateWorkers = 2;

// at에 상자 하나가 든 Actor를 놓는다(level이 비면 영구 Level, 실패면 빈 handle). 값을 넣은 뒤
// 등록하므로 다른 자리의 tile을 건드리지 않는다. prepare는 등록 전에 상자를 더 고친다.
template <class Prepare>
ObjectHandle SpawnPreparedBlock(AttachFixture& fixture, const Vec3d& at, const Vec3d& half,
                                ObjectHandle level, Prepare&& prepare) noexcept {
    SpawnParams params;
    params.level = level;
    auto actor = fixture.world->SpawnActor<Actor>(params);
    if (!actor) {
        return {};
    }

    auto box = fixture.world->AddComponentDeferred<BoxComponent>(actor.Value());
    if (!box) {
        return {};
    }

    auto placed = fixture.world->With<BoxComponent>(box.Value(), [&](BoxComponent& value) noexcept {
        return value.SetRelativeLocation(at).IsOk() && value.SetBoxExtent(half).IsOk() &&
               prepare(value);
    });
    return placed && placed.Value() && fixture.world->FinishAddingComponent(box.Value())
               ? actor.Value()
               : ObjectHandle{};
}

ObjectHandle SpawnBlock(AttachFixture& fixture, const Vec3d& at, const Vec3d& half,
                        ObjectHandle level) noexcept {
    return SpawnPreparedBlock(fixture, at, half, level,
                              [](BoxComponent&) noexcept { return true; });
}

// 링크의 떨어짐 trace를 막는 상자를 영구 Level에 놓는다(실패면 빈 handle).
ObjectHandle SpawnSolid(AttachFixture& fixture, const Vec3d& at, const Vec3d& half,
                        bool affectsNavigation) noexcept {
    return SpawnPreparedBlock(fixture, at, half, {}, [&](BoxComponent& box) noexcept {
        box.SetCanEverAffectNavigation(affectsNavigation);
        return box.SetCollisionProfileName(StringView(BlockProfileName)).IsOk();
    });
}

// at의 바닥에서 시작하고 끝점이 받침보다 높은 곳에서 떨어지는 link proxy를 놓는다(실패면 빈
// handle).
ObjectHandle SpawnFallingLink(AttachFixture& fixture, const Vec3d& at) noexcept {
    NavLink link;
    link.left = Vec3d(-FlatLinkHalf, 0.0, FlatLinkZ);
    link.right = Vec3d(FlatLinkHalf, 0.0, FallStartZ);
    link.maxFallDownLength = 2.0 * FallStartZ;
    auto proxy = fixture.world->SpawnActor<NavLinkProxy>(
        SpawnParams::At(Transform(Quatd::Identity(), at, Vec3d::One()), ObjectHandle{}));
    return proxy && SetProxyLinks(fixture, proxy.Value(), Span<const NavLink>(&link, 1))
               ? proxy.Value()
               : ObjectHandle{};
}

// at의 바닥 두 점을 잇는 link proxy를 놓는다(실패면 빈 handle).
ObjectHandle SpawnFlatLink(AttachFixture& fixture, const Vec3d& at) noexcept {
    NavLink link;
    link.left = Vec3d(-FlatLinkHalf, 0.0, FlatLinkZ);
    link.right = Vec3d(FlatLinkHalf, 0.0, FlatLinkZ);
    link.maxFallDownLength = 0.0;
    auto proxy = fixture.world->SpawnActor<NavLinkProxy>(
        SpawnParams::At(Transform(Quatd::Identity(), at, Vec3d::One()), ObjectHandle{}));
    return proxy && SetProxyLinks(fixture, proxy.Value(), Span<const NavLink>(&link, 1))
               ? proxy.Value()
               : ObjectHandle{};
}

// 뺄 Actor의 종류다.
enum class LayeredKind : uint8 {
    Wall,
    Hole,
    Relevant,
    Link,
    SmartLink,
};

// kind의 Actor를 바닥 위에 놓는다(실패면 빈 handle).
ObjectHandle SpawnLayered(AttachFixture& fixture, LayeredKind kind) noexcept {
    switch (kind) {
    case LayeredKind::Wall:
        return SpawnBlock(fixture, SouthWest, BlockHalf, {});
    case LayeredKind::Hole:
        return fixture.AddHole(SouthWest);
    case LayeredKind::Relevant:
        return SpawnRelevantHole(fixture, SouthWest, {});
    case LayeredKind::Link:
        return SpawnFlatLink(fixture, SouthWest);
    case LayeredKind::SmartLink: {
        auto owner = fixture.world->With<NavLinkCustomComponent>(
            SpawnSmartLevelLink(fixture, true),
            [](const NavLinkCustomComponent& link) noexcept { return link.GetOwner(); });
        return owner ? owner.Value() : ObjectHandle{};
    }
    }

    return {};
}

// excluded를 빼고 level을 내보낸 byte다(실패면 빈 배열).
Array<uint8> ExportedLevel(AttachFixture& fixture, ObjectHandle level,
                           Span<const ObjectHandle> excluded) noexcept {
    Array<uint8> bytes(NavigationAllocator());
    if (!fixture.Navigation().ExportLevelData(level, excluded, bytes)) {
        bytes.Clear();
    }

    return bytes;
}

// 영구 Level을 내보낸 byte다.
Array<uint8> Exported(AttachFixture& fixture, Span<const ObjectHandle> excluded) noexcept {
    return ExportedLevel(fixture, fixture.world->PersistentLevel(), excluded);
}

// build가 놓은 장면을 fixture의 편집 World에서 짓고 내보낸 영구 Level byte다(실패면 빈 배열).
template <class Build>
Array<uint8> BuiltLevelBytes(AttachFixture& fixture, Build&& build) noexcept {
    if (!fixture.ready || !build(fixture) || !fixture.Navigation().Rebuild()) {
        return Array<uint8>(NavigationAllocator());
    }

    return Exported(fixture, {});
}

template <class Build>
Array<uint8> EditorLevelBytes(Build&& build, StringView layer) noexcept {
    AttachFixture fixture(layer, WorldKind::Editor);
    return BuiltLevelBytes(fixture, Forward<Build>(build));
}

Array<uint8> BareFloorBytes(StringView layer) noexcept {
    return EditorLevelBytes([](AttachFixture& f) noexcept { return f.AddWideFloor(); }, layer);
}

// data의 agent 0이 coord의 tile을 담는지다.
bool HasTile(const Array<uint8>& data, NavTileCoord coord) noexcept {
    Result<NavLevelData> opened = NavLevelData::Open(data.View());
    if (!opened || opened.Value().Agents().IsEmpty()) {
        return false;
    }

    for (const NavLevelTile& tile : opened.Value().Agents()[0].tiles) {
        if (tile.coord == coord) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(NavLayeredExport_MatchesAWorldWithoutTheActor) {
    // 편집 World의 navmesh는 뺄 Actor를 담은 그대로이고, 저장하는 byte만 그것 없이 지은 것과 같다.
    const Array<uint8> bare = BareFloorBytes({});
    REQUIRE(!bare.IsEmpty());
    for (const LayeredKind kind : {LayeredKind::Wall, LayeredKind::Hole, LayeredKind::Relevant,
                                   LayeredKind::Link, LayeredKind::SmartLink}) {
        AttachFixture fixture({}, WorldKind::Editor);
        REQUIRE(fixture.ready);
        REQUIRE(fixture.AddWideFloor());
        const ObjectHandle layered[] = {SpawnLayered(fixture, kind)};
        REQUIRE(!layered[0].IsNull());
        NavigationWorldSubsystem& navigation = fixture.Navigation();
        REQUIRE(navigation.Rebuild());
        const Array<uint8> edited = TileBytes(navigation.AgentNavMesh(0));
        const uint64 version = navigation.AgentNavMesh(0).Version();

        const Array<uint8> whole = Exported(fixture, {});
        REQUIRE(!whole.IsEmpty());
        CHECK(!SameBytes(whole, bare));
        CHECK(SameBytes(Exported(fixture, layered), bare));

        CHECK(SameBytes(TileBytes(navigation.AgentNavMesh(0)), edited));
        CHECK(navigation.AgentNavMesh(0).Version() == version);
        CHECK(navigation.BuildCount() == 1u);
        // 다시 내보내도 같다.
        CHECK(SameBytes(Exported(fixture, {}), whole));
        CHECK(SameBytes(Exported(fixture, layered), bare));
    }
}

TEST(NavLayeredExport_LeavesOutSeveralAtOnce) {
    // 떨어진 세 곳에 있는 것을 함께 빼고, 같은 tile에 있는 빼지 않는 벽은 남긴다.
    const Vec3d keptAt = SouthWest + Vec3d(300.0, 300.0, 0.0);
    const Array<uint8> expected = EditorLevelBytes(
        [&](AttachFixture& f) noexcept {
            return f.AddWideFloor() && !SpawnBlock(f, keptAt, BlockHalf, {}).IsNull();
        },
        {});
    REQUIRE(!expected.IsEmpty());

    AttachFixture fixture({}, WorldKind::Editor);
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddWideFloor());
    // 빼지 않는 벽의 앞뒤에 놓아 handle이 사이에 끼게 한다.
    const ObjectHandle wall = SpawnBlock(fixture, SouthWest, BlockHalf, {});
    REQUIRE(!SpawnBlock(fixture, keptAt, BlockHalf, {}).IsNull());
    const ObjectHandle hole = fixture.AddHole(NorthEast);
    const ObjectHandle link = SpawnFlatLink(fixture, Middle);
    REQUIRE(!wall.IsNull());
    REQUIRE(!hole.IsNull());
    REQUIRE(!link.IsNull());
    REQUIRE(fixture.Navigation().Rebuild());

    // 목록의 차례와 겹침은 결과를 바꾸지 않는다.
    const ObjectHandle listed[] = {wall, hole, link};
    const ObjectHandle shuffled[] = {link, wall, hole, wall};
    CHECK(SameBytes(Exported(fixture, listed), expected));
    CHECK(SameBytes(Exported(fixture, shuffled), expected));
    // 하나라도 덜 빼면 다르다.
    const ObjectHandle some[] = {wall, hole};
    const Array<uint8> partial = Exported(fixture, some);
    REQUIRE(!partial.IsEmpty());
    CHECK(!SameBytes(partial, expected));
}

TEST(NavLayeredExport_KeptLinksFallPastTheActor) {
    // 남는 링크의 끝점이 뺄 받침 위에 있었으면, 저장하는 링크는 받침 없는 바닥에 닿는다. 받침이
    // navigation 형상이 아니어도 같다(링크의 tile만 다시 짓는다).
    const auto addFloor = [](AttachFixture& f) noexcept {
        const Vec3d half(WideFloorHalf, WideFloorHalf, SlabHalfZ);
        return !SpawnSolid(f, Vec3d(0.0, 0.0, -SlabHalfZ), half, true).IsNull() &&
               f.world
                   ->SpawnActor<NavMeshBoundsVolume>(SpawnParams::At(
                       Transform(Quatd::Identity(), Vec3d::Zero(), WideVolumeScale), {}))
                   .IsOk();
    };
    const auto addLinks = [](AttachFixture& f) noexcept {
        return !SpawnFallingLink(f, SouthWest).IsNull() && !SpawnFallingLink(f, NorthEast).IsNull();
    };
    AttachFixture bare{PhysicsEditorWorld{}};
    const Array<uint8> expected = BuiltLevelBytes(
        bare, [&](AttachFixture& f) noexcept { return addFloor(f) && addLinks(f); });
    REQUIRE(!expected.IsEmpty());
    for (const bool affects : {true, false}) {
        AttachFixture fixture{PhysicsEditorWorld{}};
        REQUIRE(fixture.ready);
        REQUIRE(addFloor(fixture));
        const Vec3d ledgeAt = SouthWest + Vec3d(FlatLinkHalf, 0.0, LedgeHalf.z);
        const ObjectHandle ledge[] = {SpawnSolid(fixture, ledgeAt, LedgeHalf, affects)};
        REQUIRE(!ledge[0].IsNull());
        REQUIRE(addLinks(fixture));
        NavigationWorldSubsystem& navigation = fixture.Navigation();
        REQUIRE(navigation.Rebuild());
        REQUIRE(navigation.NavLinkCount() == 2u);
        const Array<uint8> edited = TileBytes(navigation.AgentNavMesh(0));

        const Array<uint8> whole = Exported(fixture, {});
        REQUIRE(!whole.IsEmpty());
        CHECK(!SameBytes(whole, expected));
        CHECK(SameBytes(Exported(fixture, ledge), expected));

        // 편집 World의 navmesh와 링크는 받침 위 그대로다.
        CHECK(SameBytes(TileBytes(navigation.AgentNavMesh(0)), edited));
        CHECK(SameBytes(Exported(fixture, {}), whole));
        CHECK(navigation.PendingNavLinkCount() == 0u);
    }
}

TEST(NavLayeredExport_LayeredFloorLeavesNoTile) {
    // 층에 든 바닥만 있던 좌표에는 tile이 없다. 경계 volume 상자는 그대로다.
    const auto addWest = [](AttachFixture& f) noexcept {
        return !SpawnBlock(f, SouthWest + IslandSink, IslandHalf, {}).IsNull() &&
               f.world
                   ->SpawnActor<NavMeshBoundsVolume>(SpawnParams::At(
                       Transform(Quatd::Identity(), Vec3d::Zero(), WideVolumeScale), {}))
                   .IsOk();
    };
    const Array<uint8> expected = EditorLevelBytes(addWest, {});
    REQUIRE(!expected.IsEmpty());

    AttachFixture fixture({}, WorldKind::Editor);
    REQUIRE(fixture.ready);
    REQUIRE(addWest(fixture));
    const ObjectHandle island[] = {SpawnBlock(fixture, NorthEast + IslandSink, IslandHalf, {})};
    REQUIRE(!island[0].IsNull());
    REQUIRE(fixture.Navigation().Rebuild());

    const NavMesh& navMesh = fixture.Navigation().AgentNavMesh(0);
    const NavTileCoord west = TileAt(navMesh, SouthWest, DefaultTileWidth);
    const NavTileCoord east = TileAt(navMesh, NorthEast, DefaultTileWidth);
    const Array<uint8> whole = Exported(fixture, {});
    CHECK(HasTile(whole, west));
    CHECK(HasTile(whole, east));
    const Array<uint8> without = Exported(fixture, island);
    CHECK(SameBytes(without, expected));
    CHECK(HasTile(without, west));
    CHECK(!HasTile(without, east));
}

TEST(NavLayeredExport_EveryAgentLeavesOutTheActor) {
    const StringView layer(WalkerRunnerLayer);
    const Array<uint8> bare = BareFloorBytes(layer);
    REQUIRE(!bare.IsEmpty());
    AttachFixture fixture(layer, WorldKind::Editor);
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddWideFloor());
    const ObjectHandle walls[] = {SpawnBlock(fixture, SouthWest, BlockHalf, {}),
                                  SpawnBlock(fixture, NorthEast, BlockHalf, {})};
    REQUIRE(!walls[0].IsNull());
    REQUIRE(!walls[1].IsNull());
    REQUIRE(fixture.Navigation().Rebuild());
    const Array<uint8> without = Exported(fixture, walls);
    CHECK(SameBytes(without, bare));
    Result<NavLevelData> opened = NavLevelData::Open(without.View());
    REQUIRE(opened);
    CHECK(opened.Value().Agents().Size() == 2u);
}

TEST(NavLayeredExport_WorkersBuildTheSameBytes) {
    const Array<uint8> bare = BareFloorBytes({});
    REQUIRE(!bare.IsEmpty());
    TileWorkers workers(GateWorkers);
    REQUIRE(workers.started);
    AttachFixture fixture({}, WorldKind::Editor, &workers.scheduler);
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddWideFloor());
    const ObjectHandle layered[] = {SpawnBlock(fixture, SouthWest, BlockHalf, {}),
                                    fixture.AddHole(Middle), fixture.AddHole(NorthEast)};
    for (const ObjectHandle actor : layered) {
        REQUIRE(!actor.IsNull());
    }

    REQUIRE(fixture.Navigation().Rebuild());
    CHECK(SameBytes(Exported(fixture, layered), bare));
}

TEST(NavLayeredExport_ActorsWithoutNavigationChangeNothing) {
    // 경계 volume, navigation에 관여하지 않는 상자, Component 없는 Actor, 이미 없는 Actor, 빈
    // handle은 목록에 있어도 byte를 바꾸지 않는다.
    AttachFixture fixture({}, WorldKind::Editor);
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddWideFloor());
    auto volume = fixture.world->SpawnActor<NavMeshBoundsVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), WideVolumeScale), {}));
    REQUIRE(volume);
    auto plain = fixture.world->SpawnActor<Actor>();
    REQUIRE(plain);
    const ObjectHandle silent = SpawnBlock(fixture, Middle, BlockHalf, {});
    REQUIRE(!silent.IsNull());
    ObjectHandle components[1];
    auto count = fixture.world->GetComponents(silent, Span<ObjectHandle>(components));
    REQUIRE(count);
    REQUIRE(count.Value() == 1u);
    REQUIRE(fixture.world->With<BoxComponent>(
        components[0], [](BoxComponent& box) noexcept { box.SetCanEverAffectNavigation(false); }));
    const ObjectHandle gone = SpawnBlock(fixture, NorthEast, BlockHalf, {});
    REQUIRE(!gone.IsNull());
    REQUIRE(fixture.world->DestroyActor(gone));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Navigation().Rebuild());

    const Array<uint8> whole = Exported(fixture, {});
    REQUIRE(!whole.IsEmpty());
    const ObjectHandle listed[] = {volume.Value(), plain.Value(), silent, gone, ObjectHandle{}};
    CHECK(SameBytes(Exported(fixture, listed), whole));
}

TEST(NavLayeredExport_EmptyListWritesTheEditedTiles) {
    // 목록이 비면 지금 navmesh의 tile을 그대로 쓴다.
    AttachFixture fixture({}, WorldKind::Editor);
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddWideFloor());
    REQUIRE(!SpawnBlock(fixture, SouthWest, BlockHalf, {}).IsNull());
    REQUIRE(fixture.Navigation().Rebuild());
    NavLevelDataWriter writer;
    const Box<double> boxes[] = {WideBox};
    REQUIRE(writer.AddAgent(fixture.Navigation().AgentNavMesh(0), {}, boxes,
                            fixture.world->Objects().Names()));
    Result<Array<uint8>> written = writer.Finish();
    REQUIRE(written);
    CHECK(SameBytes(Exported(fixture, {}), written.Value()));
}

TEST(NavLayeredExport_OnlyTheLevelsTilesChange) {
    // 옆 레벨 상자 안에만 닿는 Actor를 빼도 이 레벨의 byte는 그대로이고, 옆 레벨의 byte만 바뀐다.
    const auto addLevels = [](AttachFixture& f, ObjectHandle& other) noexcept {
        auto created = f.world->CreateLevel("NavOtherLevel");
        if (!created) {
            return false;
        }

        other = created.Value();
        return f.AddFloors(WideBridge) && f.AddFloors(WideBridge, OtherLevelOffset, other);
    };
    AttachFixture bare({}, WorldKind::Editor);
    REQUIRE(bare.ready);
    ObjectHandle bareOther;
    REQUIRE(addLevels(bare, bareOther));
    REQUIRE(bare.Navigation().Rebuild());

    AttachFixture fixture({}, WorldKind::Editor);
    REQUIRE(fixture.ready);
    ObjectHandle other;
    REQUIRE(addLevels(fixture, other));
    // 벽은 영구 Level의 Actor지만 옆 레벨의 다리 위에 있다.
    const ObjectHandle wall[] = {SpawnBlock(fixture, OtherLevelOffset, BlockHalf, {})};
    REQUIRE(!wall[0].IsNull());
    REQUIRE(fixture.Navigation().Rebuild());

    const Array<uint8> here = Exported(fixture, {});
    CHECK(SameBytes(here, Exported(bare, {})));
    CHECK(SameBytes(Exported(fixture, wall), here));
    const Array<uint8> there = ExportedLevel(fixture, other, {});
    const Array<uint8> bareThere = ExportedLevel(bare, bareOther, {});
    REQUIRE(!there.IsEmpty());
    REQUIRE(!bareThere.IsEmpty());
    CHECK(!SameBytes(there, bareThere));
    CHECK(SameBytes(ExportedLevel(fixture, other, wall), bareThere));
}

TEST(NavLayeredExport_NeedsAWorldThatTracksEverything) {
    // 형상을 따라가는 Dynamic World만 목록을 받는다. 빈 목록은 어느 World나 받는다.
    for (const char* layer : {"", ModifiersOnlyLayer, DynamicLayer}) {
        const StringView text(layer);
        AttachFixture fixture(text);
        REQUIRE(fixture.ready);
        REQUIRE(fixture.AddWideFloor());
        const ObjectHandle wall[] = {SpawnBlock(fixture, SouthWest, BlockHalf, {})};
        REQUIRE(!wall[0].IsNull());
        NavigationWorldSubsystem& navigation = fixture.Navigation();
        const ObjectHandle level = fixture.world->PersistentLevel();
        Array<uint8> bytes(NavigationAllocator());
        // 짓기 전에는 목록과 무관하게 NotReady다.
        Result<uint32> early = navigation.ExportLevelData(level, wall, bytes);
        REQUIRE(!early);
        CHECK(early.Error() == ErrorCode::NotReady);

        REQUIRE(fixture.world->BeginPlay());
        CHECK(navigation.ExportLevelData(level, {}, bytes));
        CHECK(!bytes.IsEmpty());
        Result<uint32> without = navigation.ExportLevelData(level, wall, bytes);
        if (layer == DynamicLayer) {
            CHECK(without);
            CHECK(!bytes.IsEmpty());
            continue;
        }

        REQUIRE(!without);
        CHECK(without.Error() == ErrorCode::Unsupported);
        // 실패하면 앞서 쓴 byte를 남기지 않는다.
        CHECK(bytes.IsEmpty());
    }
}

TEST(NavLayeredExport_RebuiltTilesAreNotUnfinished) {
    // 빼고 새로 지은 좌표는 편집 navmesh가 짓는 중이어도 끝난 것으로 센다.
    const Array<uint8> bare = BareFloorBytes({});
    REQUIRE(!bare.IsEmpty());
    TileWorkers workers(GateWorkers);
    REQUIRE(workers.started);
    TestGate gate;
    TileJobHooksScope hooks(gate);
    AttachFixture fixture(StringView(OneJobLayer), WorldKind::Editor, &workers.scheduler);
    GateOpener opener(gate);
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddWideFloor());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(navigation.Rebuild());

    const ObjectHandle walls[] = {SpawnBlock(fixture, SouthWest, BlockHalf, {}),
                                  SpawnBlock(fixture, NorthEast, BlockHalf, {})};
    REQUIRE(!walls[0].IsNull());
    REQUIRE(!walls[1].IsNull());
    // 두 벽의 tile이 job 안이나 대기열에 있다.
    REQUIRE(fixture.Tick());
    const ObjectHandle level = fixture.world->PersistentLevel();
    Array<uint8> bytes(NavigationAllocator());
    Result<uint32> both = navigation.ExportLevelData(level, {}, bytes);
    REQUIRE(both);
    Result<uint32> one =
        navigation.ExportLevelData(level, Span<const ObjectHandle>(walls, 1), bytes);
    REQUIRE(one);
    CHECK(one.Value() > 0u);
    CHECK(one.Value() < both.Value());
    Result<uint32> none = navigation.ExportLevelData(level, walls, bytes);
    REQUIRE(none);
    CHECK(none.Value() == 0u);
    CHECK(SameBytes(bytes, bare));
}

} // namespace rocks::test::nav_layered_export_tests_file
