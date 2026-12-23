// 셀로 나눈 맵의 DynamicModifiersOnly 갱신 규칙 시험이다(Docs/Design/Navigation 8.7·8.10절 NV9c):
// 저장한 그대로인 tile과 빈 좌표를 다시 짓지 않기, 옆 셀 형상, 실행 중 바뀜이 셀 재로드 뒤에도
// 남기, 옮긴 modifier, 나중에 붙은 tile의 modifier와 링크, job이 도는 동안의 옆 셀, 저장할 때 빈
// 좌표 지우기, 저장한 navmesh에 들지 않은 셀, 시작 전 편입, 전체 다시 짓기 요청, 새 주 데이터와 앞
// 맵의 통지, 셀로 나누지 않은 데이터를 쓰는 agent.
//
// 셀의 형상과 modifier는 편입 창 안에서 놓고 FinishAdoption으로 창을 닫는다. 로더의 배치 펼침과
// 같은 차례다.
#include "NavLevelAttachFixture.h"
#include "NavStreamedLevelFixture.h"
#include "NavTestGeometry.h"
#include "NavTileJobGate.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavTileCoord.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <World/World.h>

namespace rocks::test::nav_streamed_modifiers_tests_file {

using namespace nav_streamed_level_fixture;
using nav_tile_job_gate::GateOpener;
using nav_tile_job_gate::TestGate;
using nav_tile_job_gate::TileJobHooksScope;
using nav_tile_job_gate::TileWorkers;

namespace {

// 서쪽 바닥과 동쪽 바닥이 만나는 X(cm)다. tile 경계(0·988)가 아니므로, 그 tile은 두 셀의 바닥을
// 모두 담는다.
constexpr double SeamX = 500.0;
constexpr double WestHalfX = (SeamX + WideFloorHalf) / 2.0;
constexpr double EastHalfX = (WideFloorHalf - SeamX) / 2.0;
// 동쪽 셀의 tile 하나 안에 있는 점(cm)들이다. SeamPoint는 서쪽 바닥 위, EastHole은 동쪽 바닥
// 위이고, EastHole에 기본 배율의 구멍을 놓아도 SeamPoint에 닿지 않는다.
const Vec3d SeamPoint(250.0, -1500.0, 0.0);
const Vec3d EastHole(750.0, -1500.0, 0.0);
// 서쪽 셀의 점(cm)이다.
const Vec3d WestHole(-1500.0, -1500.0, 0.0);
// SeamPoint의 바닥을 덮는 벽의 반 크기(cm)다. EastHole까지 닿지 않는다.
const Vec3d WallHalf(100.0, 100.0, 100.0);
// HoledFloor가 저장할 때 비운 자리의 점(cm)이다. 하나는 서쪽 바닥 위, 하나는 동쪽 바닥 위이고
// tile이 다르다.
const Vec3d CenterWest(-500.0, 500.0, 0.0);
const Vec3d CenterEast(1500.0, 500.0, 0.0);
// 저장할 때 비운 자리 밖이고 동쪽 셀에 있는 점(cm)이다.
const Vec3d RingSouthEast(2500.0, -2500.0, 0.0);
// 다리 옆 틈을 건너는 링크의 끝점이다(cm).
constexpr double BridgeLinkEndX = 250.0;
constexpr double BridgeLinkY = 200.0;
constexpr double BridgeLinkZ = 10.0;
// 같은 셀을 올리고 내리는 횟수다.
constexpr int ReloadRounds = 3;
// WalkerRunnerLayer의 Runner만 짓는 설정과, 두 agent를 modifier만 따르게 하는 설정이다.
constexpr const char* RunnerLayer = R"({
  "Navigation": { "supportedAgents": [ { "name": "Runner", "agent": { "radius": 60 } } ] }
})";
constexpr const char* ModifiersOnlyPairLayer = R"({
  "Navigation": { "runtimeGeneration": "DynamicModifiersOnly",
                  "supportedAgents": [ { "name": "Walker" },
                                       { "name": "Runner", "agent": { "radius": 60 } } ] }
})";

// 동쪽 셀의 EastHole에 구멍이 든 넓은 바닥이다.
SplitLevel FloorWithEastHole() noexcept {
    return Split(LevelData(WideBox,
                           [](AttachFixture& f) noexcept {
                               return f.AddWideFloor() && !f.AddHole(EastHole).IsNull();
                           }),
                 QuadrantChunk);
}

bool AddWestFloor(AttachFixture& fixture, ObjectHandle level) noexcept {
    return fixture.AddBox(Vec3d(SeamX - WestHalfX, 0.0, -SlabHalfZ),
                          Vec3d(WestHalfX, WideFloorHalf, SlabHalfZ), level);
}

bool AddEastFloor(AttachFixture& fixture, ObjectHandle level) noexcept {
    return fixture.AddBox(Vec3d(SeamX + EastHalfX, 0.0, -SlabHalfZ),
                          Vec3d(EastHalfX, WideFloorHalf, SlabHalfZ), level);
}

// 바닥 위 at을 막는 벽이다.
bool AddWall(AttachFixture& fixture, const Vec3d& at, ObjectHandle level) noexcept {
    return fixture.AddBox(at + Vec3d(0.0, 0.0, WallHalf.z), WallHalf, level);
}

// point가 든 셀을 편입하고, 편입 창 안에서 place(level)로 내용을 놓은 뒤 창을 닫는다(실패면 빈
// handle).
template <class Place>
ObjectHandle LoadCell(AttachFixture& fixture, const SplitLevel& split, const Vec3d& point,
                      Place&& place) noexcept {
    const ObjectHandle level = AdoptCellOf(fixture, split, split.CellAt(point));
    if (level.IsNull() || !place(level)) {
        return {};
    }

    fixture.FinishAdoption(level);
    return level;
}

ObjectHandle LoadWestCell(AttachFixture& fixture, const SplitLevel& split) noexcept {
    return LoadCell(fixture, split, SouthWest,
                    [&](ObjectHandle level) noexcept { return AddWestFloor(fixture, level); });
}

ObjectHandle LoadEastCell(AttachFixture& fixture, const SplitLevel& split) noexcept {
    return LoadCell(fixture, split, SouthEast,
                    [&](ObjectHandle level) noexcept { return AddEastFloor(fixture, level); });
}

// ModifiersOnly World에 split의 주 데이터를 편입한다. 영구 Level과 주 Level에는 형상이 없다.
struct StreamedWorld {
    explicit StreamedWorld(const SplitLevel& split, WorkerScheduler* scheduler) noexcept
        : fixture(StringView(ModifiersOnlyLayer), WorldKind::Game, scheduler) {
        if (!fixture.ready || !split.ready) {
            return;
        }

        main = fixture.AdoptMain(split.main.View());
        if (main.IsNull()) {
            return;
        }

        fixture.FinishAdoption(main);
        ready = true;
    }

    NavigationWorldSubsystem& Navigation() noexcept {
        return fixture.Navigation();
    }

    // 파괴의 해제 통지(다음 Tick이 처리)까지 지나 대기가 끝날 때까지 Tick한다.
    bool Settle() noexcept {
        return fixture.TickAfterDestroy() && SettleTiles(fixture);
    }

    bool Unload(ObjectHandle level) noexcept {
        return fixture.world->DestroyLevel(level).IsOk() && Settle();
    }

    AttachFixture fixture;
    ObjectHandle main;
    bool ready = false;
};

// 구멍 volume의 상자다(실패면 빈 handle).
ObjectHandle BoxOfHole(AttachFixture& fixture, ObjectHandle hole) noexcept {
    auto box = fixture.world->With<NavModifierVolume>(
        hole, [](NavModifierVolume& volume) noexcept { return volume.VolumeComponentHandle(); });
    return box ? box.Value() : ObjectHandle{};
}

// volume 상자는 Static이므로 Movable로 바꾼 뒤 옮긴다.
bool MoveHole(AttachFixture& fixture, ObjectHandle hole, const Vec3d& to) noexcept {
    auto moved = fixture.world->With<BoxComponent>(BoxOfHole(fixture, hole),
                                                   [&](BoxComponent& box) noexcept {
                                                       box.SetMobility(ComponentMobility::Movable);
                                                       return box.SetRelativeLocation(to).IsOk();
                                                   });
    return moved && moved.Value();
}

bool TurnOffHole(AttachFixture& fixture, ObjectHandle hole) noexcept {
    // modifier volume은 관여 표지를 보지 않는다. 기본 area를 칠하면 구멍이 아니다.
    Result<Name> area = fixture.settings.names.TryIntern(StringView(NavAreaDefaultName));
    return area &&
           fixture.world
               ->With<NavModifierVolume>(
                   hole, [&](NavModifierVolume& volume) noexcept { volume.SetArea(area.Value()); })
               .IsOk();
}

// at에 기본 링크 하나가 든 link proxy를 놓는다(실패면 빈 handle).
ObjectHandle SpawnDefaultLink(AttachFixture& fixture, const Vec3d& at,
                              ObjectHandle level) noexcept {
    auto proxy = fixture.world->SpawnActor<NavLinkProxy>(
        SpawnParams::At(Transform(Quatd::Identity(), at, Vec3d(1.0, 1.0, 1.0)), level));
    return proxy ? proxy.Value() : ObjectHandle{};
}

// proxy의 링크를 links로 바꾼다.
bool SetProxyLinks(AttachFixture& fixture, ObjectHandle proxy, Span<const NavLink> links) noexcept {
    auto component = fixture.world->With<NavLinkProxy>(
        proxy, [](NavLinkProxy& value) noexcept { return value.LinkComponentHandle(); });
    if (!component) {
        return false;
    }

    auto set = fixture.world->With<NavLinkComponent>(
        component.Value(),
        [&](NavLinkComponent& value) noexcept { return value.SetLinks(links).IsOk(); });
    return set && set.Value();
}

// 좁은 다리 옆 틈을 건너는 링크를 영구 Level에 놓는다.
bool AddBridgeLink(AttachFixture& fixture) noexcept {
    NavLink link;
    link.left = Vec3d(-BridgeLinkEndX, BridgeLinkY, BridgeLinkZ);
    link.right = Vec3d(BridgeLinkEndX, BridgeLinkY, BridgeLinkZ);
    link.maxFallDownLength = 0.0;
    auto proxy = fixture.world->SpawnActor<NavLinkProxy>();
    return proxy && SetProxyLinks(fixture, proxy.Value(), Span<const NavLink>(&link, 1));
}

// 저장한 구멍이 실행 중 바뀌는 방법이다.
enum class HoleChange : uint8 {
    Destroyed,
    Moved,
    TurnedOff,
};

constexpr HoleChange HoleChanges[] = {HoleChange::Destroyed, HoleChange::Moved,
                                      HoleChange::TurnedOff};

bool ChangeHole(AttachFixture& fixture, ObjectHandle hole, HoleChange change) noexcept {
    switch (change) {
    case HoleChange::Destroyed:
        return fixture.world->DestroyActor(hole).IsOk();
    case HoleChange::Moved:
        return MoveHole(fixture, hole, WestHole);
    case HoleChange::TurnedOff:
        return TurnOffHole(fixture, hole);
    }

    return false;
}

// 저장한 navmesh가 담은 요소 하나를 바꾸는 방법이다. 통지가 쌓이는 길이 저마다 다르다: 구멍은 바뀐
// 상자를 바로 쌓고, nav 관여 컴포넌트와 링크는 다음 Tick까지 대기에 있다.
enum class StoredChange : uint8 {
    HoleDestroyed,
    HoleMoved,
    RelevantMoved,
    LinksRemoved,
};

constexpr StoredChange StoredChanges[] = {StoredChange::HoleDestroyed, StoredChange::HoleMoved,
                                          StoredChange::RelevantMoved, StoredChange::LinksRemoved};

// change가 바꿀 요소를 WestHole에 놓는다(실패면 빈 handle).
ObjectHandle AddStoredElement(AttachFixture& fixture, StoredChange change,
                              ObjectHandle level) noexcept {
    switch (change) {
    case StoredChange::HoleDestroyed:
    case StoredChange::HoleMoved:
        return fixture.AddHole(WestHole, level);
    case StoredChange::RelevantMoved:
        return SpawnRelevantHole(fixture, WestHole, level);
    case StoredChange::LinksRemoved:
        return SpawnDefaultLink(fixture, WestHole, level);
    }

    return {};
}

// element를 바꾼다. 옮기는 것은 to로 옮긴다.
bool ApplyStoredChange(AttachFixture& fixture, StoredChange change, ObjectHandle element,
                       const Vec3d& to) noexcept {
    switch (change) {
    case StoredChange::HoleDestroyed:
        return fixture.world->DestroyActor(element).IsOk();
    case StoredChange::HoleMoved:
        return MoveHole(fixture, element, to);
    case StoredChange::RelevantMoved:
        return MoveRelevantHole(fixture, element, to);
    case StoredChange::LinksRemoved:
        return SetProxyLinks(fixture, element, {});
    }

    return false;
}

// WestHole에 구멍이 든 넓은 바닥이다. 링크는 구멍이 아니므로 바닥이 그대로다.
SplitLevel FloorWithStoredElement(StoredChange change) noexcept {
    return Split(LevelData(WideBox,
                           [change](AttachFixture& f) noexcept {
                               return f.AddWideFloor() && !AddStoredElement(f, change, {}).IsNull();
                           }),
                 QuadrantChunk);
}

// ReplaceMain이 편입할 다음 주 Level을 만들어 둔다. 앞 주 Level의 WorldSettings와 Entity Guid가
// 겹치지 않게 새로 만든다. 만들면서 미룬 파괴를 끝내므로 바꾸는 프레임이 아니라 시작 전에 부른다.
bool PrepareNextMain(AttachFixture& fixture) noexcept {
    fixture.mainGraph.Clear();
    return fixture.MakeMainGraph();
}

// 주 Level을 내리고 같은 프레임에 같은 맵을 다시 올린다. 앞 맵의 Actor는 아직 World에 있다.
bool ReplaceMain(StreamedWorld& streamed, const SplitLevel& split) noexcept {
    AttachFixture& fixture = streamed.fixture;
    if (!fixture.world->DestroyLevel(streamed.main)) {
        return false;
    }

    streamed.main = fixture.AdoptMain(split.main.View());
    if (streamed.main.IsNull()) {
        return false;
    }

    fixture.FinishAdoption(streamed.main);
    return true;
}

} // namespace

// 시험 자리가 뜻대로 놓였다: SeamPoint와 EastHole은 동쪽 셀의 같은 tile, WestHole은 서쪽 셀이다.
TEST(NavStreamedModifiers_ScenePlacement) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    StreamedWorld streamed(split, nullptr);
    REQUIRE(streamed.ready);
    const NavMesh& navMesh = streamed.Navigation().AgentNavMesh(0);
    CHECK(TileAt(navMesh, SeamPoint, DefaultTileWidth) ==
          TileAt(navMesh, EastHole, DefaultTileWidth));
    CHECK(split.CellAt(SeamPoint) == split.CellAt(SouthEast));
    CHECK(split.CellAt(WestHole) == split.CellAt(SouthWest));
    CHECK(split.CellAt(SouthEast) != split.CellAt(SouthWest));
    CHECK(!(TileAt(navMesh, CenterWest, DefaultTileWidth) ==
            TileAt(navMesh, CenterEast, DefaultTileWidth)));
}

// 규칙 2: 저장 셀의 modifier·링크·nav 관여 컴포넌트가 오르내려도 저장한 그대로인 tile과 저장할 때
// 비어 있던 좌표를 다시 짓지 않는다. 시작 전에 올라온 셀과 시작 뒤에 올라온 셀이 같다(규칙 9).
TEST(NavStreamedModifiers_StoredCellsKeepTheirTiles) {
    const SplitLevel split = HoledFloor();
    REQUIRE(split.ready);
    StreamedWorld streamed(split, nullptr);
    REQUIRE(streamed.ready);
    AttachFixture& fixture = streamed.fixture;
    NavigationWorldSubsystem& navigation = streamed.Navigation();
    for (int round = 0; round < ReloadRounds; ++round) {
        const ObjectHandle west =
            LoadCell(fixture, split, SouthWest, [&](ObjectHandle level) noexcept {
                return AddWestFloor(fixture, level) &&
                       !fixture.AddHole(Vec3d::Zero(), level, CenterHoleScale).IsNull() &&
                       !SpawnRelevantHole(fixture, RingSouthEast, level).IsNull() &&
                       !SpawnDefaultLink(fixture, RingSouthEast, level).IsNull();
            });
        const ObjectHandle east = LoadEastCell(fixture, split);
        REQUIRE(!west.IsNull());
        REQUIRE(!east.IsNull());
        if (round == 0) {
            REQUIRE(fixture.world->BeginPlay());
        }

        REQUIRE(streamed.Settle());
        CHECK(navigation.TileRebuildCount() == 0u);
        CHECK(!HasFloorAt(navigation, CenterEast));
        CHECK(HasFloorAt(navigation, RingSouthEast));
        // 요소를 든 셀이 먼저 내려가도 옆 셀의 tile은 그대로다.
        REQUIRE(streamed.Unload(west));
        CHECK(navigation.TileRebuildCount() == 0u);
        CHECK(HasFloorAt(navigation, RingSouthEast));
        REQUIRE(streamed.Unload(east));
        CHECK(navigation.TileRebuildCount() == 0u);
        CHECK(navigation.AgentNavMesh(0).TileCount() == 0u);
    }
}

// 규칙 6: 옆 셀의 바닥 없이 다시 지은 tile은 그 셀이 오르면 고쳐진다. 그 tile만 다시 짓는다.
TEST(NavStreamedModifiers_NeighborFloorRepairsRebuiltTiles) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    StreamedWorld streamed(split, nullptr);
    REQUIRE(streamed.ready);
    AttachFixture& fixture = streamed.fixture;
    NavigationWorldSubsystem& navigation = streamed.Navigation();
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(!LoadEastCell(fixture, split).IsNull());
    REQUIRE(streamed.Settle());
    CHECK(HasFloorAt(navigation, SeamPoint));
    CHECK(navigation.TileRebuildCount() == 0u);

    REQUIRE(!fixture.AddHole(EastHole).IsNull());
    REQUIRE(streamed.Settle());
    const uint64 changed = navigation.TileRebuildCount();
    REQUIRE(changed > 0u);
    CHECK(!HasFloorAt(navigation, EastHole));
    CHECK(!HasFloorAt(navigation, SeamPoint));

    const ObjectHandle west = LoadWestCell(fixture, split);
    REQUIRE(!west.IsNull());
    REQUIRE(streamed.Settle());
    CHECK(navigation.TileRebuildCount() == 2u * changed);
    CHECK(HasFloorAt(navigation, SeamPoint));
    CHECK(!HasFloorAt(navigation, EastHole));
    CHECK(HasFloorAt(navigation, WestHole));

    // 서쪽 셀이 내려가도 목록에 있는 tile은 그대로 둔다. 다시 지으면 바닥에 구멍이 난다.
    REQUIRE(streamed.Unload(west));
    CHECK(navigation.TileRebuildCount() == 2u * changed);
    CHECK(HasFloorAt(navigation, SeamPoint));
    CHECK(navigation.BuildCount() == 0u);
}

// 규칙 6: 형상을 고정한 뒤 올라온 저장 셀은 자기 tile이 없어도 형상을 고정 형상에 더한다.
TEST(NavStreamedModifiers_CellWithoutTilesAddsItsFloor) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    StreamedWorld streamed(split, nullptr);
    REQUIRE(streamed.ready);
    AttachFixture& fixture = streamed.fixture;
    NavigationWorldSubsystem& navigation = streamed.Navigation();
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(!LoadEastCell(fixture, split).IsNull());
    REQUIRE(!fixture.AddHole(EastHole).IsNull());
    REQUIRE(streamed.Settle());
    REQUIRE(!HasFloorAt(navigation, SeamPoint));

    const ObjectHandle empty = fixture.AdoptCell({}, static_cast<int32>(split.cells.Size()));
    REQUIRE(!empty.IsNull());
    REQUIRE(AddWestFloor(fixture, empty));
    fixture.FinishAdoption(empty);
    REQUIRE(streamed.Settle());
    CHECK(HasFloorAt(navigation, SeamPoint));
    CHECK(!HasFloorAt(navigation, EastHole));
}

// 규칙 1·4·5: 저장한 구멍을 끄기·옮기기·파괴한 뒤 그 tile이 든 셀만 내렸다 올려도 바뀐 결과가
// 남는다. tile이 내려가 있는 동안 바꿔도 같다.
TEST(NavStreamedModifiers_RuntimeChangesSurviveReload) {
    const SplitLevel split = FloorWithEastHole();
    REQUIRE(split.ready);
    for (const HoleChange change : HoleChanges) {
        for (const bool whileUnloaded : {false, true}) {
            StreamedWorld streamed(split, nullptr);
            REQUIRE(streamed.ready);
            AttachFixture& fixture = streamed.fixture;
            NavigationWorldSubsystem& navigation = streamed.Navigation();
            REQUIRE(fixture.world->BeginPlay());
            // 동쪽 tile에 닿는 구멍을 서쪽 셀이 가진다.
            ObjectHandle hole;
            const ObjectHandle west =
                LoadCell(fixture, split, SouthWest, [&](ObjectHandle level) noexcept {
                    hole = fixture.AddHole(EastHole, level);
                    return !hole.IsNull() && AddWestFloor(fixture, level);
                });
            REQUIRE(!west.IsNull());
            ObjectHandle east = LoadEastCell(fixture, split);
            REQUIRE(!east.IsNull());
            REQUIRE(streamed.Settle());
            CHECK(!HasFloorAt(navigation, EastHole));
            CHECK(navigation.TileRebuildCount() == 0u);

            if (whileUnloaded) {
                REQUIRE(streamed.Unload(east));
            }

            REQUIRE(ChangeHole(fixture, hole, change));
            REQUIRE(streamed.Settle());
            if (!whileUnloaded) {
                CHECK(HasFloorAt(navigation, EastHole));
                REQUIRE(streamed.Unload(east));
            }

            for (int round = 0; round < ReloadRounds; ++round) {
                east = LoadEastCell(fixture, split);
                REQUIRE(!east.IsNull());
                // 다시 짓기 전에는 저장한 tile이 보인다.
                CHECK(!HasFloorAt(navigation, EastHole));
                REQUIRE(streamed.Settle());
                CHECK(HasFloorAt(navigation, EastHole));
                CHECK(HasFloorAt(navigation, SeamPoint));
                CHECK(HasFloorAt(navigation, WestHole) == (change != HoleChange::Moved));
                REQUIRE(streamed.Unload(east));
            }

            CHECK(navigation.BuildCount() == 0u);
        }
    }
}

// 옮긴 저장 구멍의 셀이 내려가면 옮겨 간 자리가 풀린다(내려가는 셀의 해제는 바뀐 좌표만 쌓는다).
TEST(NavStreamedModifiers_MovedHoleLeavesWithItsCell) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    StreamedWorld streamed(split, nullptr);
    REQUIRE(streamed.ready);
    AttachFixture& fixture = streamed.fixture;
    NavigationWorldSubsystem& navigation = streamed.Navigation();
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(!LoadEastCell(fixture, split).IsNull());
    ObjectHandle hole;
    const ObjectHandle west = LoadCell(fixture, split, SouthWest, [&](ObjectHandle level) noexcept {
        hole = fixture.AddHole(WestHole, level);
        return !hole.IsNull() && AddWestFloor(fixture, level);
    });
    REQUIRE(!west.IsNull());
    REQUIRE(streamed.Settle());
    REQUIRE(MoveHole(fixture, hole, SouthEast));
    REQUIRE(streamed.Settle());
    CHECK(!HasFloorAt(navigation, SouthEast));

    REQUIRE(streamed.Unload(west));
    CHECK(HasFloorAt(navigation, SouthEast));
}

// 같은 프레임에 파괴한 구멍과 내려간 셀: 게임이 파괴한 구멍은 실행 중 바뀜이라 옆 tile이 풀리고,
// 셀과 함께 내려간 구멍은 저장한 그대로 남는다.
TEST(NavStreamedModifiers_DestroyBeforeUnloadIsARuntimeChange) {
    const SplitLevel split = FloorWithEastHole();
    REQUIRE(split.ready);
    for (const bool destroysHole : {false, true}) {
        StreamedWorld streamed(split, nullptr);
        REQUIRE(streamed.ready);
        AttachFixture& fixture = streamed.fixture;
        NavigationWorldSubsystem& navigation = streamed.Navigation();
        REQUIRE(fixture.world->BeginPlay());
        REQUIRE(!LoadEastCell(fixture, split).IsNull());
        ObjectHandle hole;
        const ObjectHandle west =
            LoadCell(fixture, split, SouthWest, [&](ObjectHandle level) noexcept {
                hole = fixture.AddHole(EastHole, level);
                return !hole.IsNull() && AddWestFloor(fixture, level);
            });
        REQUIRE(!west.IsNull());
        REQUIRE(streamed.Settle());
        if (destroysHole) {
            REQUIRE(fixture.world->DestroyActor(hole));
        }

        REQUIRE(streamed.Unload(west));
        CHECK(HasFloorAt(navigation, EastHole) == destroysHole);
        CHECK((navigation.TileRebuildCount() > 0u) == destroysHole);
    }
}

// 규칙 1·4·9: 실행 중 만든 구멍은 나중에 붙은 tile에도 반영된다. 시작 전에 영구 Level에 놓은 것도
// 저장한 navmesh에 없으므로 같다.
TEST(NavStreamedModifiers_RuntimeHoleReachesLaterCells) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    for (const bool beforePlay : {false, true}) {
        StreamedWorld streamed(split, nullptr);
        REQUIRE(streamed.ready);
        AttachFixture& fixture = streamed.fixture;
        NavigationWorldSubsystem& navigation = streamed.Navigation();
        if (beforePlay) {
            REQUIRE(!fixture.AddHole(EastHole).IsNull());
            REQUIRE(!SpawnRelevantHole(fixture, SouthEast, {}).IsNull());
            REQUIRE(fixture.world->BeginPlay());
        } else {
            REQUIRE(fixture.world->BeginPlay());
            REQUIRE(!fixture.AddHole(EastHole).IsNull());
            REQUIRE(!SpawnRelevantHole(fixture, SouthEast, {}).IsNull());
        }

        REQUIRE(streamed.Settle());
        CHECK(navigation.TileRebuildCount() == 0u);
        REQUIRE(!LoadEastCell(fixture, split).IsNull());
        CHECK(HasFloorAt(navigation, EastHole));
        REQUIRE(streamed.Settle());
        CHECK(!HasFloorAt(navigation, EastHole));
        CHECK(!HasFloorAt(navigation, SouthEast));
    }
}

// 규칙 1·4: 실행 중 만든 링크도 나중에 붙은 tile에 든다(좁은 다리라 링크로만 건넌다).
TEST(NavStreamedModifiers_RuntimeLinkReachesLaterCells) {
    const SplitLevel split = Split(BridgeData(NarrowBridge), QuadrantChunk);
    REQUIRE(split.ready);
    StreamedWorld streamed(split, nullptr);
    REQUIRE(streamed.ready);
    AttachFixture& fixture = streamed.fixture;
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(AddBridgeLink(fixture));
    REQUIRE(streamed.Settle());
    for (usize cell = 0; cell < split.cells.Size(); ++cell) {
        const ObjectHandle level = AdoptCellOf(fixture, split, cell);
        REQUIRE(!level.IsNull());
        // 바닥은 첫 셀이 모두 가진다.
        if (cell == 0) {
            REQUIRE(fixture.AddFloors(NarrowBridge, Vec3d::Zero(), level));
        }

        fixture.FinishAdoption(level);
    }

    CHECK(!Crosses(*fixture.world->GetNavigationSystem()));
    REQUIRE(streamed.Settle());
    CHECK(Crosses(*fixture.world->GetNavigationSystem()));
}

// 규칙 7: job이 도는 동안 옆 셀이 올라오면, 앞 job이 끝난 뒤 그 바닥을 넣어 한 번 더 짓는다.
TEST(NavStreamedModifiers_NeighborArrivesDuringJob) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    TileWorkers workers(1);
    REQUIRE(workers.started);
    TestGate gate;
    TileJobHooksScope hooks(gate);
    StreamedWorld streamed(split, &workers.scheduler);
    GateOpener opener(gate);
    REQUIRE(streamed.ready);
    AttachFixture& fixture = streamed.fixture;
    NavigationWorldSubsystem& navigation = streamed.Navigation();
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(!LoadEastCell(fixture, split).IsNull());
    REQUIRE(!fixture.AddHole(EastHole).IsNull());
    REQUIRE(fixture.Tick());
    REQUIRE(navigation.RunningTileJobCount() > 0u);
    REQUIRE(gate.WaitEntered());

    REQUIRE(!LoadWestCell(fixture, split).IsNull());
    gate.Open();
    REQUIRE(streamed.Settle());
    CHECK(HasFloorAt(navigation, SeamPoint));
    CHECK(!HasFloorAt(navigation, EastHole));
}

// 규칙 3: 한 Tick에 온 실행 중 바뀜과 스트리밍 통지는 어느 쪽이 먼저 와도 결과가 같다. 결과만
// 본다. 실행 중 바뀜이 닿은 좌표는 어느 차례로 처리해도 쌓이기 때문이다.
TEST(NavStreamedModifiers_NoticeOrderDoesNotMatter) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    Array<uint8> results[2] = {Array<uint8>(NavigationAllocator()),
                               Array<uint8>(NavigationAllocator())};
    for (const bool cellFirst : {false, true}) {
        StreamedWorld streamed(split, nullptr);
        REQUIRE(streamed.ready);
        AttachFixture& fixture = streamed.fixture;
        REQUIRE(fixture.world->BeginPlay());
        REQUIRE(!LoadEastCell(fixture, split).IsNull());
        REQUIRE(streamed.Settle());
        // 서쪽 셀은 동쪽 tile의 SeamPoint에 저장한 구멍을 더 가진다. 바뀐 좌표가 아니면 무시한다.
        auto loadWest = [&]() noexcept {
            return !LoadCell(fixture, split, SouthWest, [&](ObjectHandle level) noexcept {
                        return AddWestFloor(fixture, level) &&
                               !fixture.AddHole(SeamPoint, level).IsNull();
                    }).IsNull();
        };
        if (cellFirst) {
            REQUIRE(loadWest());
            REQUIRE(!fixture.AddHole(EastHole).IsNull());
        } else {
            REQUIRE(!fixture.AddHole(EastHole).IsNull());
            REQUIRE(loadWest());
        }

        REQUIRE(streamed.Settle());
        CHECK(!HasFloorAt(streamed.Navigation(), EastHole));
        CHECK(!HasFloorAt(streamed.Navigation(), SeamPoint));
        results[cellFirst ? 1 : 0] = TileBytes(streamed.Navigation().AgentNavMesh(0));
    }

    CHECK(SameBytes(results[0], results[1]));
}

// 규칙 6: 저장할 때 비어 있던 자리에 실행 중 지은 tile은, 그 바닥의 셀이 내려가면 지워지고 셀이
// 다시 오르면 돌아온다. 떼어 줄 셀이 없는 tile이다.
TEST(NavStreamedModifiers_BuiltTilesLeaveWithTheirFloor) {
    const SplitLevel split = HoledFloor();
    REQUIRE(split.ready);
    StreamedWorld streamed(split, nullptr);
    REQUIRE(streamed.ready);
    AttachFixture& fixture = streamed.fixture;
    NavigationWorldSubsystem& navigation = streamed.Navigation();
    // 저장한 구멍은 주 Level이 가진다. 시작 전에 올라왔으므로 저장한 그대로로 본다(규칙 9).
    const ObjectHandle hole = fixture.AddHole(Vec3d::Zero(), streamed.main, CenterHoleScale);
    REQUIRE(!hole.IsNull());
    REQUIRE(!LoadEastCell(fixture, split).IsNull());
    ObjectHandle west = LoadWestCell(fixture, split);
    REQUIRE(!west.IsNull());
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(streamed.Settle());
    CHECK(navigation.TileRebuildCount() == 0u);
    CHECK(!HasFloorAt(navigation, CenterWest));

    REQUIRE(fixture.world->DestroyActor(hole));
    REQUIRE(streamed.Settle());
    CHECK(HasFloorAt(navigation, CenterWest));
    CHECK(HasFloorAt(navigation, CenterEast));

    for (int round = 0; round < ReloadRounds; ++round) {
        REQUIRE(streamed.Unload(west));
        CHECK(!HasFloorAt(navigation, CenterWest));
        CHECK(HasFloorAt(navigation, CenterEast));
        west = LoadWestCell(fixture, split);
        REQUIRE(!west.IsNull());
        REQUIRE(streamed.Settle());
        CHECK(HasFloorAt(navigation, CenterWest));
    }
}

// 저장한 navmesh에 들지 않은 셀(층)의 구멍은 오르내릴 때마다 반영되고, 형상은 들어가지 않는다.
// 형상을 고정하기 전에 올라와 있어도 같다(규칙 6 — Static의 결과와 같다).
TEST(NavStreamedModifiers_LayeredCellAppliesOnlyModifiers) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    for (const bool beforePlay : {false, true}) {
        StreamedWorld streamed(split, nullptr);
        REQUIRE(streamed.ready);
        AttachFixture& fixture = streamed.fixture;
        NavigationWorldSubsystem& navigation = streamed.Navigation();
        const int32 layered = static_cast<int32>(split.cells.Size());
        auto loadLayered = [&]() noexcept -> ObjectHandle {
            const ObjectHandle level = fixture.AdoptLayeredCell(layered);
            if (level.IsNull() || !AddWall(fixture, SeamPoint, level) ||
                fixture.AddHole(EastHole, level).IsNull()) {
                return {};
            }

            fixture.FinishAdoption(level);
            return level;
        };
        REQUIRE(!LoadWestCell(fixture, split).IsNull());
        REQUIRE(!LoadEastCell(fixture, split).IsNull());
        ObjectHandle level;
        if (beforePlay) {
            level = loadLayered();
            REQUIRE(!level.IsNull());
        }

        REQUIRE(fixture.world->BeginPlay());
        for (int round = 0; round < ReloadRounds; ++round) {
            if (level.IsNull()) {
                level = loadLayered();
                REQUIRE(!level.IsNull());
            }

            REQUIRE(streamed.Settle());
            CHECK(!HasFloorAt(navigation, EastHole));
            CHECK(HasFloorAt(navigation, SeamPoint));
            REQUIRE(streamed.Unload(level));
            level = ObjectHandle{};
            CHECK(HasFloorAt(navigation, EastHole));
            CHECK(HasFloorAt(navigation, SeamPoint));
        }
    }
}

// 규칙 9: 시작 전에 따로 편입한 레벨 인스턴스의 구멍은 저장한 navmesh에 없으므로 반영한다.
TEST(NavStreamedModifiers_InstanceBeforePlayIsNotStored) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    StreamedWorld streamed(split, nullptr);
    REQUIRE(streamed.ready);
    AttachFixture& fixture = streamed.fixture;
    NavigationWorldSubsystem& navigation = streamed.Navigation();
    REQUIRE(!LoadWestCell(fixture, split).IsNull());
    REQUIRE(!LoadEastCell(fixture, split).IsNull());
    const ObjectHandle instance = fixture.AdoptLevel({});
    REQUIRE(!instance.IsNull());
    REQUIRE(!fixture.AddHole(EastHole, instance).IsNull());
    fixture.FinishAdoption(instance);
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(streamed.Settle());
    CHECK(!HasFloorAt(navigation, EastHole));
    CHECK(HasFloorAt(navigation, SeamPoint));
    REQUIRE(streamed.Unload(instance));
    CHECK(HasFloorAt(navigation, EastHole));
}

// 규칙 8: 전체 다시 짓기 요청은 붙어 있는 좌표만 쌓는다. 아직 처리하지 않은 실행 중 바뀜은 올라오지
// 않은 좌표에도 적혀, 그 셀이 오르면 반영된다. 바뀐 요소는 주 Level의 것이라 다시 채우기가 실행 중
// 바뀜으로 쌓아 주지 않는다. 옛 자리를 잃으면 저장한 구멍이 되살아난다.
TEST(NavStreamedModifiers_FullRebuildKeepsPendingChanges) {
    for (const StoredChange change : StoredChanges) {
        const SplitLevel split = FloorWithStoredElement(change);
        REQUIRE(split.ready);
        TestGate gate;
        TileJobHooksScope hooks(gate);
        StreamedWorld streamed(split, nullptr);
        REQUIRE(streamed.ready);
        AttachFixture& fixture = streamed.fixture;
        NavigationWorldSubsystem& navigation = streamed.Navigation();
        const ObjectHandle element = AddStoredElement(fixture, change, streamed.main);
        REQUIRE(!element.IsNull());
        REQUIRE(fixture.world->BeginPlay());
        REQUIRE(!LoadEastCell(fixture, split).IsNull());
        REQUIRE(streamed.Settle());
        REQUIRE(navigation.TileRebuildCount() == 0u);
        const usize attached = split.chunks[split.CellAt(SouthEast)].tiles.Size();

        // 파괴의 해제 통지는 Tick 끝에 온다. 요청이 난 Tick에 파괴해야 다음 처리 앞에 쌓인다.
        const bool noticedAtTickEnd = change == StoredChange::HoleDestroyed;
        hooks.FailCommit(ErrorCode::OutOfMemory);
        REQUIRE(!fixture.AddHole(EastHole).IsNull());
        if (noticedAtTickEnd) {
            REQUIRE(ApplyStoredChange(fixture, change, element, SouthEast));
        }

        REQUIRE(fixture.Tick());
        hooks.FailCommit(ErrorCode::None);
        if (!noticedAtTickEnd) {
            REQUIRE(ApplyStoredChange(fixture, change, element, SouthEast));
        }

        REQUIRE(streamed.Settle());
        CHECK(navigation.BuildCount() == 0u);
        CHECK(navigation.TileRebuildCount() >= attached);
        CHECK(navigation.TileRebuildCount() < split.TileCount());
        CHECK(!HasFloorAt(navigation, EastHole));
        CHECK(UnloadedCount(navigation, split) == split.TileCount() - attached);

        if (change == StoredChange::LinksRemoved) {
            // 링크는 바닥을 바꾸지 않는다. 바닥 없는 셀을 올려 다시 지은 것을 센다.
            const uint64 before = navigation.TileRebuildCount();
            REQUIRE(!LoadCell(fixture, split, SouthWest, [](ObjectHandle) noexcept {
                         return true;
                     }).IsNull());
            CHECK(HasFloorAt(navigation, WestHole));
            REQUIRE(streamed.Settle());
            CHECK(navigation.TileRebuildCount() > before);
            CHECK(!HasFloorAt(navigation, WestHole));
            CHECK(HasFloorAt(navigation, SouthWest));
            continue;
        }

        REQUIRE(!LoadWestCell(fixture, split).IsNull());
        CHECK(!HasFloorAt(navigation, WestHole));
        REQUIRE(streamed.Settle());
        CHECK(HasFloorAt(navigation, WestHole));
        CHECK(HasFloorAt(navigation, SouthWest));
    }
}

// 규칙 5: 새 주 데이터가 붙으면 바뀐 좌표를 비운다. 앞 맵에서 바뀐 자리를 새 맵에서 다시 짓지
// 않는다.
TEST(NavStreamedModifiers_NewMainDataForgetsChanges) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    StreamedWorld streamed(split, nullptr);
    REQUIRE(streamed.ready);
    AttachFixture& fixture = streamed.fixture;
    NavigationWorldSubsystem& navigation = streamed.Navigation();
    REQUIRE(fixture.world->BeginPlay());
    ObjectHandle east = LoadEastCell(fixture, split);
    REQUIRE(!east.IsNull());
    const ObjectHandle hole = fixture.AddHole(EastHole);
    REQUIRE(!hole.IsNull());
    REQUIRE(streamed.Settle());
    REQUIRE(fixture.world->DestroyActor(hole));
    REQUIRE(streamed.Settle());
    const uint64 rebuilt = navigation.TileRebuildCount();
    REQUIRE(rebuilt > 0u);

    // 같은 맵에서는 바뀐 좌표가 남아 다시 짓는다.
    REQUIRE(streamed.Unload(east));
    east = LoadEastCell(fixture, split);
    REQUIRE(!east.IsNull());
    REQUIRE(streamed.Settle());
    const uint64 reloaded = navigation.TileRebuildCount();
    CHECK(reloaded > rebuilt);

    REQUIRE(streamed.Unload(east));
    REQUIRE(streamed.Unload(streamed.main));
    streamed.main = fixture.AdoptMain(split.main.View());
    REQUIRE(!streamed.main.IsNull());
    fixture.FinishAdoption(streamed.main);
    REQUIRE(!LoadEastCell(fixture, split).IsNull());
    REQUIRE(streamed.Settle());
    CHECK(navigation.TileRebuildCount() == reloaded);
    CHECK(HasFloorAt(navigation, EastHole));
}

// 규칙 5: 앞 맵의 요소가 바뀐 것은 새 맵의 바뀜이 아니다. 같은 프레임에 맵을 바꾸면 통지가 새 주
// 데이터 앞에 쌓여 있거나 뒤에 온다. 어느 쪽도 새 맵의 tile을 다시 짓지 않는다.
TEST(NavStreamedModifiers_NewMainDataIgnoresTheOldMap) {
    for (const StoredChange change : StoredChanges) {
        for (const bool noticedFirst : {false, true}) {
            const SplitLevel split = FloorWithStoredElement(change);
            REQUIRE(split.ready);
            StreamedWorld streamed(split, nullptr);
            REQUIRE(streamed.ready);
            AttachFixture& fixture = streamed.fixture;
            NavigationWorldSubsystem& navigation = streamed.Navigation();
            REQUIRE(PrepareNextMain(fixture));
            const ObjectHandle element = AddStoredElement(fixture, change, streamed.main);
            REQUIRE(!element.IsNull());
            REQUIRE(fixture.world->BeginPlay());
            const ObjectHandle east = LoadEastCell(fixture, split);
            REQUIRE(!east.IsNull());
            REQUIRE(streamed.Settle());
            REQUIRE(navigation.TileRebuildCount() == 0u);

            REQUIRE(ApplyStoredChange(fixture, change, element, SouthWest));
            if (noticedFirst) {
                // 파괴를 끝낸다. navigation Tick은 돌지 않는다.
                REQUIRE(fixture.world->Settle());
            }

            REQUIRE(fixture.world->DestroyLevel(east));
            REQUIRE(ReplaceMain(streamed, split));
            REQUIRE(!LoadWestCell(fixture, split).IsNull());
            REQUIRE(!LoadEastCell(fixture, split).IsNull());
            REQUIRE(streamed.Settle());
            CHECK(navigation.TileRebuildCount() == 0u);
            CHECK(HasFloorAt(navigation, SouthWest));
            CHECK(HasFloorAt(navigation, WestHole) == (change == StoredChange::LinksRemoved));
        }
    }
}

// 규칙 9: 맵을 바꿀 때 남아 있던 영구 Level의 요소는 새 맵이 저장한 navmesh에 없으므로 반영한다.
// 바꾸기 직전에 옮긴 것도 지금 자리로 반영한다.
TEST(NavStreamedModifiers_NewMainDataSeesOtherLevels) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    for (const bool movedLast : {false, true}) {
        StreamedWorld streamed(split, nullptr);
        REQUIRE(streamed.ready);
        AttachFixture& fixture = streamed.fixture;
        NavigationWorldSubsystem& navigation = streamed.Navigation();
        REQUIRE(PrepareNextMain(fixture));
        REQUIRE(fixture.world->BeginPlay());
        REQUIRE(!fixture.AddHole(EastHole).IsNull());
        const ObjectHandle relevant = SpawnRelevantHole(fixture, WestHole, {});
        REQUIRE(!relevant.IsNull());
        REQUIRE(streamed.Settle());

        if (movedLast) {
            REQUIRE(MoveRelevantHole(fixture, relevant, SouthEast));
        }

        REQUIRE(ReplaceMain(streamed, split));
        REQUIRE(!LoadWestCell(fixture, split).IsNull());
        REQUIRE(!LoadEastCell(fixture, split).IsNull());
        REQUIRE(streamed.Settle());
        CHECK(!HasFloorAt(navigation, EastHole));
        CHECK(HasFloorAt(navigation, SeamPoint));
        CHECK(HasFloorAt(navigation, WestHole) == movedLast);
        CHECK(HasFloorAt(navigation, SouthEast) == !movedLast);
    }
}

// 규칙 9는 주 데이터를 가진 agent만 따른다. 나누지 않은 데이터를 쓰는 agent는 시작 전에 놓은 구멍을
// 저장한 그대로로 본다(5.5절).
TEST(NavStreamedModifiers_UnstoredElementsSkipOtherAgents) {
    const SplitLevel split = Split(WideFloorData(StringView(WalkerLayer), "Walker"), QuadrantChunk);
    REQUIRE(split.ready);
    const Array<uint8> runner = WideFloorData(StringView(RunnerLayer), "Runner");
    REQUIRE(!runner.IsEmpty());
    AttachFixture fixture{StringView(ModifiersOnlyPairLayer)};
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const ObjectHandle main = fixture.AdoptMain(split.main.View());
    REQUIRE(!main.IsNull());
    fixture.FinishAdoption(main);
    const ObjectHandle instance = fixture.AdoptLevel(runner.View());
    REQUIRE(!instance.IsNull());
    REQUIRE(fixture.AddWideFloor(instance));
    fixture.FinishAdoption(instance);
    REQUIRE(!fixture.AddHole(EastHole).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(SettleTiles(fixture));
    CHECK(navigation.TileRebuildCount() == 0u);
    CHECK(navigation.AgentNavMesh(1).ProjectPoint(EastHole, PointExtent).IsOk());

    // 주 데이터를 가진 agent에는 반영한다.
    REQUIRE(!LoadEastCell(fixture, split).IsNull());
    REQUIRE(SettleTiles(fixture));
    CHECK(!HasFloorAt(navigation, EastHole));
    CHECK(HasFloorAt(navigation, SouthEast));
    CHECK(navigation.AgentNavMesh(1).ProjectPoint(EastHole, PointExtent).IsOk());
}

} // namespace rocks::test::nav_streamed_modifiers_tests_file
