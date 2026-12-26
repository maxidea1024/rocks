// crowd 접점 시험이다(Docs/Design/Navigation 7.6절 NV7b1): Detour navmesh 판(detourMeshSerial —
// 빌드·자리 키우기·실패한 자리 키우기), 자리 키우기가 그대로 두는 tile(8.6.2절 NV9e), 따라가기
// 조회(다각형 중심·off-mesh 연결 끝점·다각형 위 가장 가까운 점과 오류), World 접점
// 기본값(INavCrowdAgent·follower 상수·회피 설정 상수). Recast 상태 헤더를 보므로 BD29 예외
// 파일이다.
#include "NavCrowdTestSupport.h"
#include "NavTestGeometry.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Navigation/NavAgentSettings.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavMeshBuilder.h>
#include <Navigation/NavMeshGenerationSettings.h>
#include <Navigation/NavOffMeshLink.h>
#include <World/Navigation/INavCrowdAgent.h>
#include <World/Navigation/NavCrowdAvoidanceConfig.h>
#include <Platform/PlatformMath.h>
#include <World/Navigation/NavCrowdFollowerDefaults.h>

#include <DetourNavMesh.h>

namespace rocks::test::nav_crowd_query_tests_file {

using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;
using nav_test_geometry::BuildDefault;

namespace {

constexpr double FloorLength = 1200.0;       // cm
constexpr double FloorHalfWidth = 300.0;     // cm
constexpr double ProbeX = 600.0;             // cm
constexpr double ProbeY = -137.3;            // cm(다각형 변 위를 피한다)
constexpr double AboveFloor = 50.0;          // cm
constexpr double FarSideY = 2000.0;          // cm(바닥 밖)
constexpr double PositionTolerance = 1.0e-3; // cm
constexpr double HeightTolerance = 2.0;      // cm(detail mesh 높이)

// off-mesh 장면: 바닥 x 0–1000과 1300–2300을 link가 잇는다.
constexpr double LinkFloorEnd = 1000.0;   // cm
constexpr double LinkFloorStart = 1300.0; // cm
constexpr double LinkInset = 50.0;        // cm
constexpr double LaneY = 13.7;            // cm

// 작은 사각 바닥(한 tile 안 — Recast가 사각형 다각형 하나를 만든다)이다.
constexpr double QuadHalf = 200.0; // cm(바닥 x·y 0–400 — tile 하나 안)
constexpr uint32 LevelTilePoolSize = 16;
// polymesh 정점 높이 허용 오차다(cm — 정점은 span 위라 cell 높이 하나만큼 바닥보다 높을 수 있다).
constexpr double PolyHeightTolerance = DefaultNavCellHeight + HeightTolerance;

Box<double> FloorBounds() noexcept {
    return Bounds(0.0, -FloorHalfWidth, -100.0, FloorLength, FloorHalfWidth, 400.0);
}

NavMesh Floor() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, 0.0, -FloorHalfWidth, FloorLength, FloorHalfWidth, 0.0);
    return BuildDefault(geometry, FloorBounds());
}

NavMesh Quad() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, 0.0, 0.0, 2.0 * QuadHalf, 2.0 * QuadHalf, 0.0);
    return BuildDefault(geometry, Bounds(0.0, 0.0, -100.0, 2.0 * QuadHalf, 2.0 * QuadHalf, 400.0));
}

// navmesh의 유일한 다각형 ref다(다각형이 하나가 아니면 0).
dtPolyRef OnlyPoly(const NavMesh::State& state) noexcept {
    const dtNavMesh& mesh = *state.mesh;
    dtPolyRef only = 0;
    int count = 0;
    for (int t = 0; t < mesh.getMaxTiles(); ++t) {
        const dtMeshTile* tile = mesh.getTile(t);
        if (tile == nullptr || tile->header == nullptr) {
            continue;
        }

        for (int p = 0; p < tile->header->polyCount; ++p) {
            only = mesh.getPolyRefBase(tile) | static_cast<dtPolyRef>(p);
            ++count;
        }
    }

    return count == 1 ? only : 0;
}

NavOffMeshLink SceneLink() noexcept {
    NavOffMeshLink link;
    link.start = Vec3d(LinkFloorEnd - LinkInset, LaneY, 0.0);
    link.end = Vec3d(LinkFloorStart + LinkInset, LaneY, 0.0);
    return link;
}

NavMesh LinkScene() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, 0.0, -100.0, LinkFloorEnd, 100.0, 0.0);
    (void)AddFloor(geometry, LinkFloorStart, -100.0, LinkFloorStart + 1000.0, 100.0, 0.0);
    (void)geometry.AddLink(SceneLink());
    return BuildDefault(geometry,
                        Bounds(-100.0, -100.0, -100.0, LinkFloorStart + 1100.0, 100.0, 400.0));
}

// 첫 off-mesh 연결 다각형 ref다(없으면 0).
dtPolyRef FirstOffMeshPoly(const NavMesh::State& state, const dtPoly** found) noexcept {
    const dtNavMesh& mesh = *state.mesh;
    for (int t = 0; t < mesh.getMaxTiles(); ++t) {
        const dtMeshTile* tile = mesh.getTile(t);
        if (tile == nullptr || tile->header == nullptr) {
            continue;
        }

        for (int p = 0; p < tile->header->polyCount; ++p) {
            if (tile->polys[p].getType() == DT_POLYTYPE_OFFMESH_CONNECTION) {
                *found = &tile->polys[p];
                return mesh.getPolyRefBase(tile) | static_cast<dtPolyRef>(p);
            }
        }
    }

    return 0;
}

// Detour 정점의 Rocks 좌표 평균이다.
Vec3d VertexAverage(const NavMesh::State& state, dtPolyRef ref) noexcept {
    const dtMeshTile* tile = nullptr;
    const dtPoly* poly = nullptr;
    state.mesh->getTileAndPolyByRefUnsafe(ref, &tile, &poly);
    Vec3d sum{};
    for (unsigned int i = 0; i < poly->vertCount; ++i) {
        sum += navigation::FromRecastPoint(&tile->verts[poly->verts[i] * 3], state.origin);
    }

    return sum / static_cast<double>(poly->vertCount);
}

bool Near(const Vec3d& a, const Vec3d& b, double tolerance) noexcept {
    return math::Abs(a.x - b.x) <= tolerance && math::Abs(a.y - b.y) <= tolerance &&
           math::Abs(a.z - b.z) <= tolerance;
}

// 순수 가상만 채운 agent다(나머지는 기본 구현).
class PlainAgent final : public INavCrowdAgent {
public:
    Vec3d CrowdLocation() const noexcept override {
        return Vec3d::Zero();
    }

    Vec3d CrowdVelocity() const noexcept override {
        return Vec3d::Zero();
    }

    void CrowdCollision(float& radius, float& halfHeight) const noexcept override {
        radius = 0.0f;
        halfHeight = 0.0f;
    }

    float CrowdMaxSpeed() const noexcept override {
        return 0.0f;
    }
};

} // namespace

TEST(NavCrowdQuery_DetourMeshSerialFollowsMeshPointer) {
    NavMesh first = Floor();
    NavMesh second = Floor();
    REQUIRE(first.IsValid());
    REQUIRE(second.IsValid());
    NavMesh::State* state = NavMeshInternal::MutableStateOf(first);
    REQUIRE(state != nullptr);
    const uint64 built = state->detourMeshSerial;
    CHECK(built != 0u);
    CHECK(NavMeshInternal::StateOf(second)->detourMeshSerial != built);

    // 자리 키우기는 Detour navmesh를 바꾸지 않으므로 판도 그대로다(8.6.2절).
    const uint64 buildSerial = first.BuildSerial();
    const uint32 pool = first.TilePoolSize();
    const dtNavMesh* before = state->mesh;
    REQUIRE(NavMeshBuilder::ResizeTilePool(first, pool * 2u));
    CHECK(state->mesh == before);
    CHECK(state->detourMeshSerial == built);
    CHECK(first.TilePoolSize() == pool * 2u);
    CHECK(first.BuildSerial() == buildSerial);

    // 실패한 자리 키우기(줄이기)는 navmesh도 판도 그대로다.
    CHECK(NavMeshBuilder::ResizeTilePool(first, pool).Error() == ErrorCode::InvalidArgument);
    CHECK(state->mesh == before);
    CHECK(state->detourMeshSerial == built);
    CHECK(first.TilePoolSize() == pool * 2u);
}

namespace {

// 자리 하나의 상태다.
struct SlotState {
    const dtMeshHeader* header = nullptr;
    const unsigned char* data = nullptr;
    const dtLink* links = nullptr;
    unsigned int linksFreeList = 0;
    unsigned int salt = 0;
    dtTileRef ref = 0;
};

SlotState ReadSlot(const dtNavMesh& mesh, int slot) noexcept {
    const dtMeshTile& tile = *mesh.getTile(slot);
    return SlotState{tile.header,        tile.data, tile.links,
                     tile.linksFreeList, tile.salt, mesh.getTileRef(&tile)};
}

bool SameSlot(const SlotState& a, const SlotState& b) noexcept {
    return a.header == b.header && a.data == b.data && a.links == b.links &&
           a.linksFreeList == b.linksFreeList && a.salt == b.salt && a.ref == b.ref;
}

} // namespace

// 자리를 키워도 옛 자리마다 데이터 자리, link, salt, ref가 그대로다. 좌표로도 찾는다. 빈 자리는 옛
// 자리를 먼저 쓰고 새 자리를 번호 순으로 쓴다.
TEST(NavCrowdQuery_GrownPoolKeepsEveryTile) {
    NavMesh navMesh = Floor();
    REQUIRE(navMesh.IsValid());
    NavMesh::State* state = NavMeshInternal::MutableStateOf(navMesh);
    REQUIRE(state != nullptr);
    dtNavMesh& mesh = *state->mesh;
    const dtNavMesh& view = mesh;
    const int before = view.getMaxTiles();
    REQUIRE(navMesh.TileCount() >= 2u);

    // 자리 하나를 비운다. 그 자리의 salt도 남아야 한다.
    int freed = -1;
    for (int slot = 0; slot < before && freed < 0; ++slot) {
        freed = view.getTile(slot)->header != nullptr ? slot : freed;
    }

    REQUIRE(freed >= 0);
    const NavTileCoord coord{view.getTile(freed)->header->x, view.getTile(freed)->header->y};
    const dtTileRef oldRef = view.getTileRef(view.getTile(freed));
    Result<NavTileData> taken = NavMeshBuilder::TakeTile(navMesh, coord);
    REQUIRE(taken);
    REQUIRE(!taken.Value().IsEmpty());

    Array<SlotState> slots(NavigationAllocator());
    for (int slot = 0; slot < before; ++slot) {
        REQUIRE(slots.TryPushBack(ReadSlot(view, slot)));
    }

    // 줄이기는 거부하고 같은 크기는 그대로다.
    CHECK(dtStatusFailed(mesh.growTiles(before - 1)));
    CHECK(dtStatusSucceed(mesh.growTiles(before)));
    CHECK(view.getMaxTiles() == before);

    const int after = before * 3;
    REQUIRE(NavMeshBuilder::ResizeTilePool(navMesh, static_cast<uint32>(after)));
    REQUIRE(view.getMaxTiles() == after);
    CHECK(view.getParams()->maxTiles == after);
    for (int slot = 0; slot < before; ++slot) {
        const SlotState grown = ReadSlot(view, slot);
        CHECK(SameSlot(grown, slots[static_cast<usize>(slot)]));
        if (grown.header != nullptr) {
            CHECK(view.getTileRefAt(grown.header->x, grown.header->y, 0) == grown.ref);
            CHECK(view.getTileByRef(grown.ref) == view.getTile(slot));
        }
    }

    for (int slot = before; slot < after; ++slot) {
        CHECK(view.getTile(slot)->header == nullptr);
        CHECK(view.getTile(slot)->salt == 1u);
    }

    // 뗀 tile은 옛 빈 자리로 돌아가고 옛 ref는 죽은 채다.
    const uint32 tiles = navMesh.TileCount();
    NavTileData back[] = {Move(taken.Value())};
    REQUIRE(NavMeshBuilder::CommitTiles(navMesh, back));
    CHECK(navMesh.TileCount() == tiles + 1u);
    CHECK(view.getTileAt(coord.x, coord.y, 0) == view.getTile(freed));
    CHECK(view.getTileByRef(oldRef) == nullptr);
}

// 옛 자리가 다 찬 뒤에는 키운 자리를 번호 순으로 쓴다. 한 번 더 키워도 이어진다.
TEST(NavCrowdQuery_GrownSlotsFillInOrder) {
    NavMesh source = Floor();
    REQUIRE(source.IsValid());
    const Box<double> boxes[] = {FloorBounds()};
    nav_test_geometry::AreaNames names;
    REQUIRE(names.ready);
    NavLevelDataWriter writer;
    REQUIRE(writer.AddAgent(source, StringView(), boxes, &names.pool));
    Result<Array<uint8>> bytes = writer.Finish();
    REQUIRE(bytes);
    Result<NavLevelData> opened = NavLevelData::Open(bytes.Value().View());
    REQUIRE(opened);
    const NavLevelAgent& agent = opened.Value().Agents()[0];
    const usize tiles = agent.tiles.Size();
    REQUIRE(tiles >= 3u);
    Result<NavMesh> made = NavMeshBuilder::CreateForLevelData(
        agent, NavAgentSettings{}, NavMeshGenerationSettings{}, NavAreaTable(), 1);
    REQUIRE(made);
    NavMesh& navMesh = made.Value();
    REQUIRE(navMesh.TilePoolSize() == 1u);
    const dtNavMesh& view = *NavMeshInternal::MutableStateOf(navMesh)->mesh;
    for (usize i = 0; i < tiles; ++i) {
        // 자리가 다 찼을 때만 하나나 둘을 더한다.
        if (navMesh.TileCount() == navMesh.TilePoolSize()) {
            const uint32 more = i == 1 ? 1u : 2u;
            REQUIRE(NavMeshBuilder::ResizeTilePool(navMesh, navMesh.TilePoolSize() + more));
        }

        Result<NavTileData> tile = NavMeshBuilder::LevelTile(navMesh, agent, i);
        REQUIRE(tile);
        const NavTileCoord coord = tile.Value().Coord();
        NavTileData one[] = {Move(tile.Value())};
        REQUIRE(NavMeshBuilder::CommitTiles(navMesh, one));
        CHECK(view.getTileAt(coord.x, coord.y, 0) == view.getTile(static_cast<int>(i)));
    }

    CHECK(navMesh.TileCount() == tiles);
}

TEST(NavCrowdQuery_DetourMeshSerialForLevelData) {
    // 레벨 데이터 navmesh(tile 없는 Detour navmesh)도 만들 때마다 새 판이다.
    NavMesh source = Floor();
    REQUIRE(source.IsValid());
    const Box<double> boxes[] = {FloorBounds()};
    nav_test_geometry::AreaNames names;
    REQUIRE(names.ready);
    NavLevelDataWriter writer;
    REQUIRE(writer.AddAgent(source, StringView(), boxes, &names.pool));
    Result<Array<uint8>> bytes = writer.Finish();
    REQUIRE(bytes);
    Result<NavLevelData> opened = NavLevelData::Open(bytes.Value().View());
    REQUIRE(opened);
    const NavLevelAgent& agent = opened.Value().Agents()[0];
    Result<NavMesh> first = NavMeshBuilder::CreateForLevelData(
        agent, NavAgentSettings{}, NavMeshGenerationSettings{}, NavAreaTable(), LevelTilePoolSize);
    Result<NavMesh> second = NavMeshBuilder::CreateForLevelData(
        agent, NavAgentSettings{}, NavMeshGenerationSettings{}, NavAreaTable(), LevelTilePoolSize);
    REQUIRE(first);
    REQUIRE(second);
    const uint64 sourceSerial = NavMeshInternal::StateOf(source)->detourMeshSerial;
    const uint64 firstSerial = NavMeshInternal::StateOf(first.Value())->detourMeshSerial;
    const uint64 secondSerial = NavMeshInternal::StateOf(second.Value())->detourMeshSerial;
    CHECK(firstSerial != 0u);
    CHECK(secondSerial != 0u);
    CHECK(firstSerial != secondSerial);
    CHECK(firstSerial != sourceSerial);
    CHECK(secondSerial != sourceSerial);
}

TEST(NavCrowdQuery_PolyCenterOfKnownQuad) {
    // 사각 바닥 하나는 agent 반경만큼 줄어든 사각형 다각형 하나라 중심이 바닥 가운데다.
    NavMesh navMesh = Quad();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const dtPolyRef poly = OnlyPoly(*state);
    REQUIRE(poly != 0);
    const double cell = DefaultNavCellSize;
    Result<Vec3d> center = navMesh.PolyCenter(poly);
    REQUIRE(center);
    CHECK(math::Abs(center.Value().x - QuadHalf) <= cell);
    CHECK(math::Abs(center.Value().y - QuadHalf) <= cell);
    CHECK(math::Abs(center.Value().z) <= PolyHeightTolerance);

    // 바닥 밖 점(+y 쪽)의 가장 가까운 점은 +y 변 위다: x는 그대로, y는 줄어든 변(바닥 안쪽).
    const double floorEnd = 2.0 * QuadHalf;
    const Vec3d outside(QuadHalf, FarSideY, 0.0);
    Result<Vec3d> edge = navMesh.ClosestPointOnPoly(poly, outside);
    REQUIRE(edge);
    CHECK(math::Abs(edge.Value().x - QuadHalf) <= cell);
    CHECK(edge.Value().y < floorEnd);
    CHECK(edge.Value().y > floorEnd - DefaultNavAgentRadius - 2.0 * cell);
    CHECK(math::Abs(edge.Value().z) <= PolyHeightTolerance);

    // -y 쪽은 바닥 가운데에 대한 거울상이다.
    const Vec3d opposite(QuadHalf, -FarSideY, 0.0);
    Result<Vec3d> otherEdge = navMesh.ClosestPointOnPoly(poly, opposite);
    REQUIRE(otherEdge);
    CHECK(math::Abs(otherEdge.Value().y + edge.Value().y - floorEnd) <= cell);
}

// 둘레의 점은 Detour의 정점이고, 평균이 중심이다. 앞 내용은 버린다.
TEST(NavCrowdQuery_PolyVertices) {
    SystemAllocator allocator;
    Array<Vec3d> vertices(allocator);
    REQUIRE(vertices.TryPushBack(Vec3d(1.0, 2.0, 3.0)));
    NavMesh navMesh = Quad();
    REQUIRE(navMesh.IsValid());
    const dtPolyRef poly = OnlyPoly(*NavMeshInternal::StateOf(navMesh));
    REQUIRE(navMesh.PolyVertices(poly, vertices));
    REQUIRE(vertices.Size() == 4);
    Vec3d sum;
    for (const Vec3d& vertex : vertices) {
        sum += vertex;
    }

    CHECK(Near(sum * 0.25, navMesh.PolyCenter(poly).Value(), PositionTolerance));

    CHECK(navMesh.PolyVertices(InvalidNavPolyRef, vertices).Error() == ErrorCode::InvalidArgument);
    CHECK(vertices.IsEmpty());
    NavMesh empty;
    CHECK(empty.PolyVertices(poly, vertices).Error() == ErrorCode::NotReady);

    // off-mesh 연결은 두 끝점이다.
    NavMesh linked = LinkScene();
    REQUIRE(linked.IsValid());
    const dtPoly* linkPoly = nullptr;
    const dtPolyRef link = FirstOffMeshPoly(*NavMeshInternal::StateOf(linked), &linkPoly);
    REQUIRE(link != 0);
    REQUIRE(linked.PolyVertices(link, vertices));
    REQUIRE(vertices.Size() == 2);
    Vec3d start;
    Vec3d end;
    REQUIRE(linked.LinkEndPoints(link, start, end));
    const bool isInOrder = Near(vertices[0], start, PositionTolerance);
    CHECK(Near(vertices[isInOrder ? 0 : 1], start, PositionTolerance));
    CHECK(Near(vertices[isInOrder ? 1 : 0], end, PositionTolerance));
}

TEST(NavCrowdQuery_PolyCenterAndClosestPoint) {
    NavMesh navMesh = Floor();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    Result<NavLocation> projected = navMesh.ProjectPoint(Vec3d(ProbeX, ProbeY, AboveFloor));
    REQUIRE(projected);
    const NavPolyRef poly = projected.Value().polyRef;

    // 중심은 Detour 정점 평균이고 바닥 위다.
    Result<Vec3d> center = navMesh.PolyCenter(poly);
    REQUIRE(center);
    CHECK(Near(center.Value(), VertexAverage(*state, poly), PositionTolerance));
    CHECK(center.Value().x > 0.0);
    CHECK(center.Value().x < FloorLength);
    CHECK(math::Abs(center.Value().y) < FloorHalfWidth);

    // 다각형 위 점은 xy 그대로 바닥 높이다.
    const Vec3d above(projected.Value().location.x, projected.Value().location.y, AboveFloor);
    Result<Vec3d> onPoly = navMesh.ClosestPointOnPoly(poly, above);
    REQUIRE(onPoly);
    CHECK(math::Abs(onPoly.Value().x - above.x) <= PositionTolerance);
    CHECK(math::Abs(onPoly.Value().y - above.y) <= PositionTolerance);
    CHECK(math::Abs(onPoly.Value().z - projected.Value().location.z) <= HeightTolerance);

    // 다각형 밖 점은 다각형 경계 위 점이다(그 점의 가장 가까운 점은 자기 자신, 중심보다 가깝다).
    const Vec3d outside(center.Value().x, FarSideY, 0.0);
    Result<Vec3d> edge = navMesh.ClosestPointOnPoly(poly, outside);
    REQUIRE(edge);
    CHECK(edge.Value().y < FloorHalfWidth);
    CHECK(Distance(edge.Value(), outside) <= Distance(center.Value(), outside));
    Result<Vec3d> again = navMesh.ClosestPointOnPoly(poly, edge.Value());
    REQUIRE(again);
    CHECK(Near(again.Value(), edge.Value(), HeightTolerance));

    // 오류: 무효 ref·비유한 점은 InvalidArgument, 빈 navmesh는 NotReady다.
    CHECK(navMesh.PolyCenter(InvalidNavPolyRef).Error() == ErrorCode::InvalidArgument);
    CHECK(navMesh.ClosestPointOnPoly(InvalidNavPolyRef, above).Error() ==
          ErrorCode::InvalidArgument);
    const Vec3d notFinite(platform::PlatformMath::QuietNaN<double>(), 0.0, 0.0);
    CHECK(navMesh.ClosestPointOnPoly(poly, notFinite).Error() == ErrorCode::InvalidArgument);
    NavMesh empty;
    CHECK(empty.PolyCenter(poly).Error() == ErrorCode::NotReady);
    CHECK(empty.ClosestPointOnPoly(poly, above).Error() == ErrorCode::NotReady);
}

TEST(NavCrowdQuery_LinkEndPoints) {
    NavMesh navMesh = LinkScene();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const dtPoly* linkPoly = nullptr;
    const dtPolyRef link = FirstOffMeshPoly(*state, &linkPoly);
    REQUIRE(link != 0);

    // 연결 차례(시작·끝)다 — UE는 시작 쪽이 이어진 연결을 거꾸로 준다(7.8절 50).
    Vec3d start(-1.0, -1.0, -1.0);
    Vec3d end(-1.0, -1.0, -1.0);
    REQUIRE(navMesh.LinkEndPoints(link, start, end));
    const NavOffMeshLink expected = SceneLink();
    CHECK(math::Abs(start.x - expected.start.x) <= PositionTolerance);
    CHECK(math::Abs(start.y - expected.start.y) <= PositionTolerance);
    CHECK(math::Abs(end.x - expected.end.x) <= PositionTolerance);
    CHECK(math::Abs(end.y - expected.end.y) <= PositionTolerance);

    // 연결 다각형 중심은 두 끝점 가운데다.
    Result<Vec3d> center = navMesh.PolyCenter(link);
    REQUIRE(center);
    CHECK(Near(center.Value(), (start + end) * 0.5, PositionTolerance));

    // 지면 다각형·무효 ref·빈 navmesh는 거짓이고 출력을 건드리지 않는다.
    Result<NavLocation> ground = navMesh.ProjectPoint(Vec3d(LinkFloorEnd * 0.5, LaneY, 0.0));
    REQUIRE(ground);
    Vec3d untouchedStart(-1.0, -1.0, -1.0);
    Vec3d untouchedEnd(-1.0, -1.0, -1.0);
    CHECK(!navMesh.LinkEndPoints(ground.Value().polyRef, untouchedStart, untouchedEnd));
    CHECK(!navMesh.LinkEndPoints(InvalidNavPolyRef, untouchedStart, untouchedEnd));
    NavMesh empty;
    CHECK(!empty.LinkEndPoints(link, untouchedStart, untouchedEnd));
    CHECK(untouchedStart == Vec3d(-1.0, -1.0, -1.0));
    CHECK(untouchedEnd == Vec3d(-1.0, -1.0, -1.0));
}

TEST(NavCrowdQuery_AgentInterfaceDefaults) {
    // 순수 접점 기본은 UE ICrowdAgentInterface·GetAgentParams 값이다(장애물로만).
    PlainAgent agent;
    CHECK(agent.CrowdAvoidanceGroup() == 1u);
    CHECK(agent.CrowdGroupsToAvoid() == NavCrowdAllGroups);
    CHECK(agent.CrowdGroupsToIgnore() == 0u);
    Vec3d goal(1.0, 2.0, 3.0);
    CHECK(!agent.CrowdTrackMovingGoal(goal));
    CHECK(goal == Vec3d(1.0, 2.0, 3.0));
    const NavCrowdAgentParams params = agent.CrowdParams();
    CHECK(params.simulation == NavCrowdSimulation::Enabled);
    CHECK(params.avoidanceQuality == NavCrowdAvoidanceQuality::Low);
    CHECK(params.collisionQueryRange == 0.0f);
    CHECK(params.pathOptimizationRange == 0.0f);
    CHECK(params.separationWeight == 0.0f);
    CHECK(params.avoidanceRangeMultiplier == 1.0f);
    CHECK(params.updateFlags == NavCrowdUpdateFlags::None);

    // 따라가기 기본은 UE UCrowdFollowingComponent 생성자 값이다.
    constexpr NavCrowdAgentParams follower = NavCrowdFollowerDefaults::Params();
    CHECK(follower.collisionQueryRange == 400.0f);
    CHECK(follower.pathOptimizationRange == 1000.0f);
    CHECK(follower.separationWeight == 2.0f);
    CHECK(follower.avoidanceRangeMultiplier == 1.0f);
    CHECK(follower.avoidanceQuality == NavCrowdAvoidanceQuality::Low);
    CHECK(HasNavCrowdUpdateFlag(follower.updateFlags, NavCrowdUpdateFlags::ObstacleAvoidance));
    CHECK(HasNavCrowdUpdateFlag(follower.updateFlags, NavCrowdUpdateFlags::OptimizeVisibility));
    CHECK(HasNavCrowdUpdateFlag(follower.updateFlags, NavCrowdUpdateFlags::OptimizeTopology));
    CHECK(HasNavCrowdUpdateFlag(follower.updateFlags, NavCrowdUpdateFlags::SlowdownAtGoal));
    CHECK(!HasNavCrowdUpdateFlag(follower.updateFlags, NavCrowdUpdateFlags::AnticipateTurns));
    CHECK(!HasNavCrowdUpdateFlag(follower.updateFlags, NavCrowdUpdateFlags::Separation));

    // 회피 설정 칸 기본은 UE FCrowdAvoidanceConfig, 품질 상수는 UE 생성자 값이다.
    const NavCrowdAvoidanceConfig config;
    CHECK(config.velocityBias == 0.4f);
    CHECK(config.desiredVelocityWeight == 2.0f);
    CHECK(config.currentVelocityWeight == 0.75f);
    CHECK(config.sideBiasWeight == 0.75f);
    CHECK(config.impactTimeWeight == 2.5f);
    CHECK(config.impactTimeRange == 2.5f);
    CHECK(config.sideBiasThreshold == 0.01f);
    CHECK(config.rightSideBias == 0.0f);
    CHECK(config.customPatternIndex == NavCrowdAdaptiveSampling);
    CHECK(config.adaptiveDivisions == 7);
    CHECK(config.adaptiveRings == 2);
    CHECK(config.adaptiveDepth == 5);
    const NavCrowdAvoidanceConfig qualities[] = {NavCrowdAvoidanceLow, NavCrowdAvoidanceMedium,
                                                 NavCrowdAvoidanceGood, NavCrowdAvoidanceHigh};
    const uint8 shapes[][3] = {{5, 2, 1}, {5, 2, 2}, {7, 2, 3}, {7, 3, 3}};
    for (usize i = 0; i < sizeof(qualities) / sizeof(qualities[0]); ++i) {
        CHECK(qualities[i].velocityBias == 0.5f);
        CHECK(qualities[i].adaptiveDivisions == shapes[i][0]);
        CHECK(qualities[i].adaptiveRings == shapes[i][1]);
        CHECK(qualities[i].adaptiveDepth == shapes[i][2]);
        CHECK(qualities[i].impactTimeRange == config.impactTimeRange);
    }
}

} // namespace rocks::test::nav_crowd_query_tests_file
