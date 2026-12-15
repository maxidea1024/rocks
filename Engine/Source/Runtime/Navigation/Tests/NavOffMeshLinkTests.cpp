// off-mesh link 빌드 시험이다(Docs/Design/Navigation 6.3.1절 NV6a1): 두 층 사이 link로 경로가
// 이어짐과 경로 점 표지, 한 방향, agent 마스크, 이웃 tile 끝점과 한쪽 tile만 다시 짓기, link area
// 비용, 저장되지 않은 link 보고(높은 시작점·빈 tile·경계 밖), 정규형(이웃 유무와 관계없는 tile
// byte·레벨 데이터), 레벨 데이터 왕복·재배치, off-mesh 칸 손상.
#include <Navigation/NavLevelData.h>
#include <Navigation/NavMeshTileBytes.h>
#include "NavTestGeometry.h"

#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Navigation/NavAgentSettings.h>
#include <Navigation/NavMeshGenerationSettings.h>
#include <Task/WorkerScheduler.h>
#include <World/Navigation/NavPathPoint.h>
#include <math.h>
#include <string.h>

namespace rocks::test::nav_off_mesh_link_tests_file {

using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;
using nav_test_geometry::PathQuery;
using nav_test_geometry::Succeeded;

namespace {

// 장면: 원점 (0, 0) — tile 폭 988이라 아래층 A는 tile (−1, −1), 위층 B는 tile (−1, 0)이다.
constexpr double FloorMinX = 100.0;
constexpr double FloorMaxX = 900.0;
constexpr double LowerMinY = 200.0;
constexpr double LowerMaxY = 900.0;
constexpr double UpperMinY = -900.0;
constexpr double UpperMaxY = -200.0;
constexpr double UpperHeight = 200.0;
const NavTileCoord LowerTile{-1, -1};
const NavTileCoord UpperTile{-1, 0};
const Box<double> SceneBounds[] = {Bounds(-1000.0, -1000.0, -100.0, 1000.0, 1000.0, 400.0)};
// 아래층 tile만 담는 레벨 상자다.
const Box<double> LowerBox[] = {Bounds(FloorMinX, LowerMinY, -100.0, FloorMaxX, LowerMaxY, 400.0)};
const Vec3d LinkStart(500.0, 800.0, 0.0);
const Vec3d LinkEnd(500.0, -300.0, UpperHeight);
const Vec3d LowerPoint(500.0, 400.0, 0.0);
const Vec3d UpperPoint(500.0, -700.0, UpperHeight);
// 시험 link 표지다.
constexpr uint32 LinkOwner = 7;
// 시작점이 바닥보다 높아(maxStepHeight 35 넘게) Detour가 담지 않는 높이다.
constexpr double HighStart = 300.0;
// 느린 project area 비용이다.
constexpr float SlowAreaCost = 50.0f;
// Detour tile header 4 byte 칸 번호다(dtMeshHeader 배치).
constexpr usize HeaderPolyCountField = 6;
constexpr usize HeaderVertCountField = 7;
constexpr usize HeaderMaxLinkCountField = 8;
constexpr usize HeaderDetailMeshCountField = 9;
constexpr usize HeaderDetailVertCountField = 10;
constexpr usize HeaderDetailTriCountField = 11;
constexpr usize HeaderBvNodeCountField = 12;
constexpr usize HeaderOffMeshConCountField = 13;
constexpr usize HeaderOffMeshBaseField = 14;
// Detour 구조 크기(byte — DT_POLYREF64 배치)다.
constexpr usize DetourHeaderBytes = 100;
constexpr usize DetourVertBytes = 12;
constexpr usize DetourPolyBytes = 32;
constexpr usize DetourLinkBytes = 16;
constexpr usize DetourDetailBytes = 12;
constexpr usize DetourDetailTriBytes = 4;
constexpr usize DetourBvNodeBytes = 16;
// dtOffMeshConnection 안 칸 자리다(pos 6 float, rad, poly, flags, side, userId).
constexpr usize ConRadOffset = 24;
constexpr usize ConPolyOffset = 28;
constexpr usize ConFlagsOffset = 30;
constexpr usize ConSideOffset = 31;
// dtPoly 안 칸 자리다(정점 수, area·종류 — 종류는 위 2 bit).
constexpr usize PolyVertsOffset = 4;
constexpr usize PolyNeisOffset = 16;
constexpr usize PolyVertCountOffset = 30;
constexpr usize PolyAreaAndTypeOffset = 31;
constexpr uint8 PolyAreaMask = 0x3f;
// side·flags에 없는 값이다.
constexpr uint8 BadSide = 9;
constexpr uint8 BadConFlags = 2;

NavGeometry SceneGeometry(bool upperFloor, bool link, const NavOffMeshLink& shape) noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, FloorMinX, LowerMinY, FloorMaxX, LowerMaxY, 0.0);
    if (upperFloor) {
        (void)AddFloor(geometry, FloorMinX, UpperMinY, FloorMaxX, UpperMaxY, UpperHeight);
    }

    if (link) {
        (void)geometry.AddLink(shape);
    }

    return geometry;
}

NavOffMeshLink SceneLink() noexcept {
    NavOffMeshLink link;
    link.start = LinkStart;
    link.end = LinkEnd;
    link.owner = LinkOwner;
    return link;
}

Result<NavMesh> BuildScene(const NavGeometry& geometry, uint32 agentIndex = 0,
                           const NavAreaTable& areas = NavAreaTable()) noexcept {
    return NavMeshBuilder::Build(geometry, SceneBounds, NavAgentSettings{},
                                 NavMeshGenerationSettings{}, areas, nullptr, agentIndex);
}

// 끝점까지 닿는 경로인지다(부분 경로가 아님).
bool Reaches(NavMesh& navMesh, const Vec3d& from, const Vec3d& to) noexcept {
    const NavPathResult path = navMesh.FindPath(PathQuery(from, to));
    return Succeeded(path) && !path.partial;
}

bool HasLinkPoint(const NavPathResult& path) noexcept {
    for (const NavPathPoint& point : path.path.points) {
        if ((point.flags & NavPathPointOffMeshLink) != 0) {
            return true;
        }
    }

    return false;
}

// 경로의 첫 off-mesh link 점 다각형이다(없으면 InvalidNavPolyRef).
NavPolyRef LinkPointPoly(const NavPathResult& path) noexcept {
    for (const NavPathPoint& point : path.path.points) {
        if ((point.flags & NavPathPointOffMeshLink) != 0) {
            return point.polyRef;
        }
    }

    return InvalidNavPolyRef;
}

bool Rebuild(NavMesh& navMesh, NavTileCoord coord, const NavGeometry& geometry) noexcept {
    Result<NavTileData> tile = NavMeshBuilder::BuildTile(navMesh, coord, geometry);
    if (!tile) {
        return false;
    }

    NavTileData tiles[] = {Move(tile.Value())};
    return NavMeshBuilder::CommitTiles(navMesh, tiles).IsOk();
}

bool SameTileBytes(const NavMesh& left, const NavMesh& right) noexcept {
    SystemAllocator allocator;
    Array<uint8> a(allocator);
    Array<uint8> b(allocator);
    if (!navigation::AppendTileBytes(left, a) || !navigation::AppendTileBytes(right, b) ||
        a.IsEmpty() || a.Size() != b.Size()) {
        return false;
    }

    return memcmp(a.Data(), b.Data(), a.Size()) == 0;
}

Result<Array<uint8>> Write(const NavMesh& navMesh, Span<const Box<double>> boxes) noexcept {
    nav_test_geometry::AreaNames names;
    NavLevelDataWriter writer;
    if (Result<void> added = writer.AddAgent(navMesh, StringView(), boxes, &names.pool); !added) {
        return Result<Array<uint8>>::Failure(added.Error());
    }

    return writer.Finish();
}

bool SameBytes(const Array<uint8>& a, const Array<uint8>& b) noexcept {
    return a.Size() == b.Size() && memcmp(a.Data(), b.Data(), a.Size()) == 0;
}

// 시작점이 x tile 경계(X = 0 — Recast x 0)에 놓인 장면이다(두 tile에 걸친 바닥).
constexpr double WideMinX = -900.0;
// 아래층 tile(−1, −1)에서 tile 둘 떨어진 tile(−1, 1)의 바닥과 그것을 담는 경계다(원점 그대로).
constexpr double FarFloorMinY = -1900.0;
constexpr double FarFloorMaxY = -1100.0;
const Vec3d FarFloorPoint(500.0, -1500.0, UpperHeight);
const Box<double> FarBounds[] = {Bounds(-1000.0, -2000.0, -100.0, 1000.0, 2000.0, 400.0)};
const NavTileCoord FarTile{-1, 1};
// 빌드 높이 범위(z −100..400) 훨씬 위다.
constexpr double FarAboveHeight = 2000.0;
// 손상 데이터 질의의 난수 seed다.
constexpr uint64 CorruptionSeed = 17;
// 손상 데이터 임의 점 질의 반경이다.
constexpr double CorruptionRadius = 500.0;

// 데이터 agent 항목의 tile을 모두 navMesh에 붙인다.
bool AttachTiles(NavMesh& navMesh, const NavLevelAgent& agent) noexcept {
    for (usize i = 0; i < agent.tiles.Size(); ++i) {
        Result<NavTileData> tile = NavMeshBuilder::LevelTile(navMesh, agent, i);
        if (!tile) {
            return false;
        }

        NavTileData tiles[] = {Move(tile.Value())};
        if (!NavMeshBuilder::CommitTiles(navMesh, tiles)) {
            return false;
        }
    }

    return true;
}

Result<NavMesh> Attach(const NavLevelAgent& agent) noexcept {
    Result<NavMesh> made = NavMeshBuilder::CreateForLevelData(
        agent, NavAgentSettings{}, NavMeshGenerationSettings{}, NavAreaTable(), 16);
    if (made && !AttachTiles(made.Value(), agent)) {
        return Result<NavMesh>::Failure(ErrorCode::InvalidArgument);
    }

    return made;
}

uint32 ReadU32(const uint8* at) noexcept {
    uint32 value = 0;
    memcpy(&value, at, sizeof(value));
    return value;
}

// 첫 tile의 off-mesh 다각형·연결 byte 자리다(dtNavMesh::addTile 순서).
struct OffMeshOffsets {
    usize poly = 0;
    usize con = 0;
    uint32 offMeshBase = 0;
};

OffMeshOffsets OffMeshOffsetsOf(Span<const uint8> bytes) noexcept {
    OffMeshOffsets at;
    Result<NavLevelData> opened = NavLevelData::Open(bytes);
    if (!opened || opened.Value().Agents().IsEmpty() ||
        opened.Value().Agents()[0].tiles.IsEmpty()) {
        return at;
    }

    const usize tile =
        static_cast<usize>(opened.Value().Agents()[0].tiles[0].bytes.Data() - bytes.Data());
    auto field = [&](usize index) noexcept { return ReadU32(bytes.Data() + tile + index * 4); };
    if (field(HeaderOffMeshConCountField) == 0) {
        return at;
    }

    at.offMeshBase = field(HeaderOffMeshBaseField);
    const usize polys = tile + DetourHeaderBytes + field(HeaderVertCountField) * DetourVertBytes;
    const usize links = polys + field(HeaderPolyCountField) * DetourPolyBytes;
    const usize detailMeshes = links + field(HeaderMaxLinkCountField) * DetourLinkBytes;
    const usize detailVerts = detailMeshes + field(HeaderDetailMeshCountField) * DetourDetailBytes;
    const usize detailTris = detailVerts + field(HeaderDetailVertCountField) * DetourVertBytes;
    const usize bvTree = detailTris + field(HeaderDetailTriCountField) * DetourDetailTriBytes;
    at.poly = polys + at.offMeshBase * DetourPolyBytes;
    at.con = bvTree + field(HeaderBvNodeCountField) * DetourBvNodeBytes;
    return at;
}

bool OpensAsCorrupt(Span<const uint8> bytes) noexcept {
    Result<NavLevelData> data = NavLevelData::Open(bytes);
    return !data && data.Error() == ErrorCode::CorruptData;
}

} // namespace

TEST(NavOffMeshLink_PathCrossesLink) {
    Result<NavMesh> without = BuildScene(SceneGeometry(true, false, SceneLink()));
    REQUIRE(without);
    CHECK(!Reaches(without.Value(), LowerPoint, UpperPoint));

    Result<NavMesh> with = BuildScene(SceneGeometry(true, true, SceneLink()));
    REQUIRE(with);
    CHECK(with.Value().DroppedLinks().IsEmpty());
    const NavPathResult up = with.Value().FindPath(PathQuery(LowerPoint, UpperPoint));
    CHECK(Succeeded(up));
    CHECK(!up.partial);
    CHECK(HasLinkPoint(up));
    // 양방향 link는 거꾸로도 지난다.
    CHECK(Reaches(with.Value(), UpperPoint, LowerPoint));
}

TEST(NavOffMeshLink_OneWay) {
    NavOffMeshLink link = SceneLink();
    link.bidirectional = false;
    Result<NavMesh> built = BuildScene(SceneGeometry(true, true, link));
    REQUIRE(built);
    CHECK(Reaches(built.Value(), LowerPoint, UpperPoint));
    CHECK(!Reaches(built.Value(), UpperPoint, LowerPoint));
}

TEST(NavOffMeshLink_AgentMask) {
    NavOffMeshLink link = SceneLink();
    link.agentMask = 1u << 1;
    const NavGeometry geometry = SceneGeometry(true, true, link);
    Result<NavMesh> first = BuildScene(geometry, 0);
    REQUIRE(first);
    CHECK(first.Value().AgentIndex() == 0u);
    CHECK(!Reaches(first.Value(), LowerPoint, UpperPoint));

    Result<NavMesh> second = BuildScene(geometry, 1);
    REQUIRE(second);
    CHECK(second.Value().AgentIndex() == 1u);
    CHECK(Reaches(second.Value(), LowerPoint, UpperPoint));
    // tile 다시 짓기도 navmesh의 agent 번호를 쓴다.
    REQUIRE(Rebuild(second.Value(), LowerTile, geometry));
    CHECK(Reaches(second.Value(), LowerPoint, UpperPoint));
}

TEST(NavOffMeshLink_NeighbourTileRebuilds) {
    const NavGeometry geometry = SceneGeometry(true, true, SceneLink());
    Result<NavMesh> built = BuildScene(geometry);
    REQUIRE(built);
    NavMesh& navMesh = built.Value();
    REQUIRE(Reaches(navMesh, LowerPoint, UpperPoint));

    // 끝 tile만, 시작 tile만 다시 지어도 이어진다.
    REQUIRE(Rebuild(navMesh, UpperTile, geometry));
    CHECK(Reaches(navMesh, LowerPoint, UpperPoint));
    // 양방향 link가 끝 tile만 다시 지은 뒤에도 돌아온다(끝 tile의 link 자리 예약).
    CHECK(Reaches(navMesh, UpperPoint, LowerPoint));
    REQUIRE(Rebuild(navMesh, LowerTile, geometry));
    CHECK(Reaches(navMesh, LowerPoint, UpperPoint));

    // 끝 tile을 지우면 끊기고 다시 지으면 이어진다.
    REQUIRE(NavMeshBuilder::RemoveTile(navMesh, UpperTile));
    CHECK(!Reaches(navMesh, LowerPoint, LinkEnd));
    REQUIRE(Rebuild(navMesh, UpperTile, geometry));
    CHECK(Reaches(navMesh, LowerPoint, UpperPoint));
}

TEST(NavOffMeshLink_AreaCost) {
    nav_test_geometry::AreaNames names;
    const NavAreaDefinition project[] = {names.Area("Slow", SlowAreaCost)};
    REQUIRE(names.ready);
    Result<NavAreaTable> table = NavAreaTable::Create(&names.pool, project);
    REQUIRE(table);

    Result<NavMesh> plain = BuildScene(SceneGeometry(true, true, SceneLink()), 0, table.Value());
    REQUIRE(plain);
    NavOffMeshLink slowLink = SceneLink();
    slowLink.area = NavFirstProjectArea;
    Result<NavMesh> slow = BuildScene(SceneGeometry(true, true, slowLink), 0, table.Value());
    REQUIRE(slow);

    const NavPathResult a = plain.Value().FindPath(PathQuery(LowerPoint, UpperPoint));
    const NavPathResult b = slow.Value().FindPath(PathQuery(LowerPoint, UpperPoint));
    REQUIRE(Succeeded(a));
    REQUIRE(Succeeded(b));
    CHECK(b.path.cost > a.path.cost);

    // area 표에 없는 area는 빌드 거부다.
    NavOffMeshLink unknown = SceneLink();
    unknown.area = NavFirstProjectArea + 1;
    Result<NavMesh> rejected = BuildScene(SceneGeometry(true, true, unknown), 0, table.Value());
    CHECK(!rejected);
    if (!rejected) {
        CHECK(rejected.Error() == ErrorCode::InvalidArgument);
    }
}

TEST(NavOffMeshLink_AddLinkRejectsBadValues) {
    NavGeometry geometry;
    NavOffMeshLink link = SceneLink();
    link.radius = -1.0;
    CHECK(!geometry.AddLink(link));
    link.radius = 10.0;
    link.end.z = NAN;
    CHECK(!geometry.AddLink(link));
    CHECK(geometry.links.IsEmpty());
}

TEST(NavOffMeshLink_ReportsDroppedLinks) {
    // 시작점이 바닥보다 높은 link, 다각형 없는 tile에서 시작하는 link, 경계 밖에서 시작하는 link.
    NavOffMeshLink high = SceneLink();
    high.start.z = HighStart;
    NavOffMeshLink empty = SceneLink();
    empty.start = Vec3d(-500.0, 500.0, 0.0);
    empty.owner = LinkOwner + 1;
    NavOffMeshLink outside = SceneLink();
    outside.start = Vec3d(500.0, 3000.0, 0.0);
    outside.owner = LinkOwner + 2;
    NavGeometry geometry = SceneGeometry(true, true, high);
    REQUIRE(geometry.AddLink(empty));
    REQUIRE(geometry.AddLink(outside));
    REQUIRE(geometry.AddLink(SceneLink()));

    Result<NavMesh> built = BuildScene(geometry);
    REQUIRE(built);
    const Span<const NavDroppedLink> dropped = built.Value().DroppedLinks();
    REQUIRE(dropped.Size() == 3u);
    usize found = 0;
    for (const NavDroppedLink& link : dropped) {
        if (link.owner == LinkOwner) {
            CHECK(link.tile == LowerTile);
            ++found;
        } else if (link.owner == LinkOwner + 1) {
            CHECK(link.tile == (NavTileCoord{0, -1}));
            ++found;
        } else if (link.owner == LinkOwner + 2) {
            CHECK(link.tile.y == -4);
            ++found;
        }
    }

    CHECK(found == 3u);
    // 함께 넣은 바른 link는 담겨 경로가 이어진다.
    CHECK(Reaches(built.Value(), LowerPoint, UpperPoint));

    // tile 다시 짓기도 그 tile에서 시작하는 것만 알린다.
    Result<NavTileData> tile = NavMeshBuilder::BuildTile(built.Value(), LowerTile, geometry);
    REQUIRE(tile);
    REQUIRE(tile.Value().DroppedLinks().Size() == 1u);
    CHECK(tile.Value().DroppedLinks()[0].owner == LinkOwner);
    Result<NavTileData> blank = NavMeshBuilder::BuildTile(built.Value(), {0, -1}, geometry);
    REQUIRE(blank);
    CHECK(blank.Value().IsEmpty());
    REQUIRE(blank.Value().DroppedLinks().Size() == 1u);
    CHECK(blank.Value().DroppedLinks()[0].owner == LinkOwner + 1);
}

TEST(NavOffMeshLink_ReportsBoundaryAndSharedStarts) {
    // 시작점이 tile 경계에 정확히 놓여도 담은 tile을 표시하므로 보고가 맞다: 높은 link만 보고된다.
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, WideMinX, LowerMinY, FloorMaxX, LowerMaxY, 0.0));
    REQUIRE(AddFloor(geometry, WideMinX, UpperMinY, FloorMaxX, UpperMaxY, UpperHeight));
    NavOffMeshLink edge = SceneLink();
    edge.start.x = 0.0;
    edge.end.x = 0.0;
    NavOffMeshLink high = edge;
    high.start.z = HighStart;
    high.owner = LinkOwner + 1;
    // 시작점이 같은 link 둘(다른 agent 마스크)은 이 agent에서 하나만 짓는다.
    NavOffMeshLink other = edge;
    other.agentMask = 1u << 1;
    other.owner = LinkOwner + 2;
    REQUIRE(geometry.AddLink(edge));
    REQUIRE(geometry.AddLink(other));
    REQUIRE(geometry.AddLink(high));
    Result<NavMesh> built = BuildScene(geometry);
    REQUIRE(built);
    REQUIRE(built.Value().DroppedLinks().Size() == 1u);
    CHECK(built.Value().DroppedLinks()[0].owner == LinkOwner + 1);
    CHECK(Reaches(built.Value(), Vec3d(0.0, 400.0, 0.0), Vec3d(0.0, -700.0, UpperHeight)));

    // scheduler와 함께 지어도 보고가 같다.
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 3;
    REQUIRE(scheduler.Start(config));
    Result<NavMesh> parallel =
        NavMeshBuilder::Build(geometry, SceneBounds, NavAgentSettings{},
                              NavMeshGenerationSettings{}, NavAreaTable(), &scheduler);
    REQUIRE(parallel);
    REQUIRE(parallel.Value().DroppedLinks().Size() == 1u);
    CHECK(parallel.Value().DroppedLinks()[0].owner == LinkOwner + 1);
    CHECK(SameTileBytes(built.Value(), parallel.Value()));
}

TEST(NavOffMeshLink_CanonicalTileBytes) {
    // 끝 tile이 없을 때 지은 시작 tile과, 끝 tile에 붙었다가(Detour가 정점을 고쳐 씀) 끝 tile을
    // 지운 시작 tile의 byte가 같다.
    Result<NavMesh> alone = BuildScene(SceneGeometry(false, true, SceneLink()));
    REQUIRE(alone);
    Result<NavMesh> joined = BuildScene(SceneGeometry(true, true, SceneLink()));
    REQUIRE(joined);

    Result<Array<uint8>> aloneData = Write(alone.Value(), LowerBox);
    Result<Array<uint8>> joinedData = Write(joined.Value(), LowerBox);
    REQUIRE(aloneData);
    REQUIRE(joinedData);
    CHECK(SameBytes(aloneData.Value(), joinedData.Value()));

    REQUIRE(NavMeshBuilder::RemoveTile(joined.Value(), UpperTile));
    CHECK(SameTileBytes(alone.Value(), joined.Value()));
}

TEST(NavOffMeshLink_LevelDataRoundTrip) {
    Result<NavMesh> built = BuildScene(SceneGeometry(true, true, SceneLink()));
    REQUIRE(built);
    Result<Array<uint8>> bytes = Write(built.Value(), SceneBounds);
    REQUIRE(bytes);
    Result<NavLevelData> opened = NavLevelData::Open(bytes.Value().View());
    REQUIRE(opened);
    const NavLevelAgent& level = opened.Value().Agents()[0];
    Result<NavMesh> attached = Attach(level);
    REQUIRE(attached);
    CHECK(SameTileBytes(built.Value(), attached.Value()));
    CHECK(Reaches(attached.Value(), LowerPoint, UpperPoint));

    // 다른 원점의 데이터만 있는 navmesh에 옮겨 붙여도 link가 이어진다.
    const Box<double> far[] = {Bounds(-30000.0, 20000.0, 900.0, -26000.0, 24000.0, 1500.0)};
    Result<NavMesh> other = NavMeshBuilder::Build(NavGeometry(), far, NavAgentSettings{},
                                                  NavMeshGenerationSettings{}, NavAreaTable());
    REQUIRE(other);
    Result<Array<uint8>> otherBytes = Write(other.Value(), far);
    REQUIRE(otherBytes);
    Result<NavLevelData> otherOpened = NavLevelData::Open(otherBytes.Value().View());
    REQUIRE(otherOpened);
    const NavLevelAgent& host = otherOpened.Value().Agents()[0];
    Result<NavMesh> made = NavMeshBuilder::CreateForLevelData(
        host, NavAgentSettings{}, NavMeshGenerationSettings{}, NavAreaTable(), 64);
    REQUIRE(made);
    REQUIRE(NavMeshBuilder::CheckLevelOrigin(made.Value(), level));
    const float shift = static_cast<float>(level.origin.z - host.origin.z);
    Array<Box<double>> boxes(NavigationAllocator());
    REQUIRE(boxes.TryAppend(host.boxes.View()));
    REQUIRE(boxes.TryAppend(level.boxes.View()));
    REQUIRE(NavMeshBuilder::SetLevelBounds(made.Value(), boxes.View(),
                                           math::Min(host.minHeight, level.minHeight + shift),
                                           math::Max(host.maxHeight, level.maxHeight + shift)));
    REQUIRE(AttachTiles(made.Value(), level));
    const NavPathResult path = made.Value().FindPath(PathQuery(LowerPoint, UpperPoint));
    CHECK(Succeeded(path));
    CHECK(!path.partial);
    CHECK(HasLinkPoint(path));
}

TEST(NavOffMeshLink_RejectsOffMeshCorruption) {
    Result<NavMesh> built = BuildScene(SceneGeometry(true, true, SceneLink()));
    REQUIRE(built);
    // 두 tile을 써서 붙일 때 이웃 tile 연결(connectExtOffMeshLinks)도 지난다.
    Result<Array<uint8>> bytes = Write(built.Value(), SceneBounds);
    REQUIRE(bytes);
    const Array<uint8>& good = bytes.Value();
    const OffMeshOffsets at = OffMeshOffsetsOf(good.View());
    REQUIRE(at.con != 0u);
    SystemAllocator allocator;
    Array<uint8> bad(allocator);
    REQUIRE(bad.TryAppend(good.View()));

    auto expectCorrupt = [&](usize offset, const void* value, usize size) noexcept {
        memcpy(bad.Data() + offset, value, size);
        CHECK(OpensAsCorrupt(bad.View()));
        memcpy(bad.Data() + offset, good.Data() + offset, size);
    };

    const uint16 wrongPoly = static_cast<uint16>(at.offMeshBase + 1);
    expectCorrupt(at.con + ConPolyOffset, &wrongPoly, sizeof(wrongPoly));
    expectCorrupt(at.con + ConSideOffset, &BadSide, sizeof(BadSide));
    expectCorrupt(at.con + ConFlagsOffset, &BadConFlags, sizeof(BadConFlags));
    const float negative = -1.0f;
    expectCorrupt(at.con + ConRadOffset, &negative, sizeof(negative));
    const float nan = NAN;
    expectCorrupt(at.con, &nan, sizeof(nan));
    const uint8 threeVerts = 3;
    expectCorrupt(at.poly + PolyVertCountOffset, &threeVerts, sizeof(threeVerts));
    const uint8 ground = static_cast<uint8>(good[at.poly + PolyAreaAndTypeOffset] & PolyAreaMask);
    expectCorrupt(at.poly + PolyAreaAndTypeOffset, &ground, sizeof(ground));
    // off-mesh 정점이 지면 정점을 가리키거나 off-mesh 다각형에 이웃이 있다.
    const uint16 groundVertex = 0;
    expectCorrupt(at.poly + PolyVertsOffset, &groundVertex, sizeof(groundVertex));
    const uint16 neighbour = 1;
    expectCorrupt(at.poly + PolyNeisOffset, &neighbour, sizeof(neighbour));

    // 모든 byte 변이: 열린 데이터는 붙이고 질의해도 안전하다.
    usize opened = 0;
    for (usize i = 0; i < good.Size(); ++i) {
        bad[i] = static_cast<uint8>(good[i] ^ 0xa5u);
        Result<NavLevelData> data = NavLevelData::Open(bad.View());
        if (data) {
            ++opened;
            Result<NavMesh> attached = Attach(data.Value().Agents()[0]);
            if (attached) {
                (void)attached.Value().FindPath(PathQuery(LowerPoint, LinkStart));
                (void)attached.Value().ProjectPoint(LinkStart);
                (void)attached.Value().Raycast(LowerPoint, LinkStart);
                (void)attached.Value().FindPath(PathQuery(UpperPoint, LowerPoint));
                RandomStream random(CorruptionSeed);
                (void)attached.Value().RandomReachablePointInRadius(LinkStart, CorruptionRadius,
                                                                    random);
            }
        } else {
            CHECK(
                (data.Error() == ErrorCode::CorruptData || data.Error() == ErrorCode::Unsupported));
        }

        bad[i] = good[i];
    }

    CHECK(opened < good.Size());
}

TEST(NavOffMeshLink_ReportsReasons) {
    // 6.3.1절 개정 54: 높은 시작점은 StartOffNavmesh, tile 둘 넘게 건너는 link는 SpansTiles(어느
    // tile에도 넣지 않는다), 시작점이 바닥 밖(snap 반경 밖)이면 담기지만 NoPolygonAtStart다.
    NavOffMeshLink high = SceneLink();
    high.start.z = HighStart;
    NavOffMeshLink spans = SceneLink();
    spans.end = Vec3d(500.0, -2500.0, UpperHeight);
    spans.owner = LinkOwner + 1;
    NavOffMeshLink loose = SceneLink();
    loose.start = Vec3d(500.0, LowerMinY - 50.0, 0.0);
    loose.owner = LinkOwner + 2;
    NavGeometry geometry = SceneGeometry(true, false, high);
    REQUIRE(geometry.AddLink(high));
    REQUIRE(geometry.AddLink(spans));
    REQUIRE(geometry.AddLink(loose));

    auto reasonOf = [](Span<const NavDroppedLink> dropped, uint32 owner,
                       NavDroppedLinkReason& out) {
        usize count = 0;
        for (const NavDroppedLink& link : dropped) {
            if (link.owner == owner) {
                out = link.reason;
                ++count;
            }
        }

        return count;
    };

    Result<NavMesh> built = BuildScene(geometry);
    REQUIRE(built);
    NavMesh& navMesh = built.Value();
    CHECK(navMesh.DroppedLinks().Size() == 3u);
    NavDroppedLinkReason reason = NavDroppedLinkReason::StartOffNavmesh;
    CHECK(reasonOf(navMesh.DroppedLinks(), LinkOwner, reason) == 1u);
    CHECK(reason == NavDroppedLinkReason::StartOffNavmesh);
    CHECK(reasonOf(navMesh.DroppedLinks(), LinkOwner + 1, reason) == 1u);
    CHECK(reason == NavDroppedLinkReason::SpansTiles);
    CHECK(reasonOf(navMesh.DroppedLinks(), LinkOwner + 2, reason) == 1u);
    CHECK(reason == NavDroppedLinkReason::NoPolygonAtStart);
    CHECK(!Reaches(navMesh, LowerPoint, UpperPoint));

    // tile 다시 짓기: 짓기는 담지 않은 것만, commit이 이어지지 않은 시작점을 더한다.
    Result<NavTileData> tile = NavMeshBuilder::BuildTile(navMesh, LowerTile, geometry);
    REQUIRE(tile);
    CHECK(tile.Value().DroppedLinks().Size() == 2u);
    CHECK(reasonOf(tile.Value().DroppedLinks(), LinkOwner + 2, reason) == 0u);
    REQUIRE(NavMeshBuilder::CommitTiles(navMesh, Span<NavTileData>(&tile.Value(), 1)));
    CHECK(tile.Value().DroppedLinks().Size() == 3u);
    CHECK(reasonOf(tile.Value().DroppedLinks(), LinkOwner + 2, reason) == 1u);
    CHECK(reason == NavDroppedLinkReason::NoPolygonAtStart);

    // 끝 tile만 다시 지으면 시작 tile 보고는 없다(끝 tile에서 시작하는 link가 없다).
    Result<NavTileData> upper = NavMeshBuilder::BuildTile(navMesh, UpperTile, geometry);
    REQUIRE(upper);
    REQUIRE(NavMeshBuilder::CommitTiles(navMesh, Span<NavTileData>(&upper.Value(), 1)));
    CHECK(upper.Value().DroppedLinks().IsEmpty());
}

TEST(NavOffMeshLink_SkippedLinksReserveNothing) {
    // 6.3.1절 개정 55: tile을 넘는 link와 시작점이 빌드 높이 범위 훨씬 위인 link는 끝 tile에도
    // 자리를 잡지 않는다(그 link가 없는 빌드와 tile byte가 같다). 둘 다 보고된다.
    NavGeometry plain = SceneGeometry(true, false, SceneLink());
    REQUIRE(AddFloor(plain, FloorMinX, FarFloorMinY, FloorMaxX, FarFloorMaxY, UpperHeight));
    NavGeometry linked = SceneGeometry(true, false, SceneLink());
    REQUIRE(AddFloor(linked, FloorMinX, FarFloorMinY, FloorMaxX, FarFloorMaxY, UpperHeight));
    NavOffMeshLink spans = SceneLink();
    spans.end = FarFloorPoint;
    NavOffMeshLink above = SceneLink();
    above.start.z = FarAboveHeight;
    above.end.z = FarAboveHeight;
    above.owner = LinkOwner + 1;
    REQUIRE(linked.AddLink(spans));
    REQUIRE(linked.AddLink(above));

    auto buildFar = [](const NavGeometry& geometry) {
        return NavMeshBuilder::Build(geometry, FarBounds, NavAgentSettings{},
                                     NavMeshGenerationSettings{}, NavAreaTable(), nullptr, 0);
    };
    Result<NavMesh> withoutLinks = buildFar(plain);
    Result<NavMesh> withLinks = buildFar(linked);
    REQUIRE(withoutLinks);
    REQUIRE(withLinks);
    CHECK(SameTileBytes(withLinks.Value(), withoutLinks.Value()));
    Span<const NavDroppedLink> dropped = withLinks.Value().DroppedLinks();
    REQUIRE(dropped.Size() == 2u);
    for (const NavDroppedLink& link : dropped) {
        CHECK(link.reason == (link.owner == LinkOwner ? NavDroppedLinkReason::SpansTiles
                                                      : NavDroppedLinkReason::StartOffNavmesh));
    }

    // 끝 tile만 다시 지어도 자리를 잡지 않는다.
    REQUIRE(Rebuild(withLinks.Value(), UpperTile, linked));
    REQUIRE(Rebuild(withLinks.Value(), FarTile, linked));
    CHECK(SameTileBytes(withLinks.Value(), withoutLinks.Value()));
}

// Navigation 3.2절 개정 91: string pulling을 생략한 경로도 통로에 off-mesh link 다각형이 남고(crowd
// 조각 나누기·link 무효화가 통로를 본다) 점은 시작·끝 둘이다(link 표지 점 없음).
TEST(NavOffMeshLink_SkipStringPullingKeepsLinkPoly) {
    Result<NavMesh> built = BuildScene(SceneGeometry(true, true, SceneLink()));
    REQUIRE(built);
    NavMesh& navMesh = built.Value();
    NavPathQuery query = PathQuery(LowerPoint, UpperPoint);
    const NavPathResult pulled = navMesh.FindPath(query);
    REQUIRE(Succeeded(pulled) && !pulled.partial);
    const NavPolyRef linkPoly = LinkPointPoly(pulled);
    REQUIRE(linkPoly != InvalidNavPolyRef);

    query.skipStringPulling = true;
    const NavPathResult skipped = navMesh.FindPath(query);
    REQUIRE(Succeeded(skipped) && !skipped.partial);
    REQUIRE(skipped.path.points.Size() == 2u);
    CHECK(!HasLinkPoint(skipped));
    REQUIRE(skipped.path.corridor.Size() == pulled.path.corridor.Size());
    bool linkInCorridor = false;
    for (usize index = 0; index < skipped.path.corridor.Size(); ++index) {
        CHECK(skipped.path.corridor[index] == pulled.path.corridor[index]);
        linkInCorridor = linkInCorridor || skipped.path.corridor[index] == linkPoly;
    }

    CHECK(linkInCorridor);
}

} // namespace rocks::test::nav_off_mesh_link_tests_file
