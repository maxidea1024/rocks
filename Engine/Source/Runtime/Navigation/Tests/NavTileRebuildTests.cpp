// navmesh tile 다시 짓기 시험이다(Docs/Design/Navigation 4.10절 NV4a2): 빈 navmesh의 모든 경계
// tile을 증분으로 다시 지으면 전체 빌드 tile byte와 같음(commit 순서 무관), 빈 tile commit은
// 지우기, 판, 다른 navmesh tile 거부, tile 자리 수, 경계 밖·정밀도 밖 좌표, 빈 navmesh.
#include <Navigation/NavMeshTileBytes.h>
#include "NavTestGeometry.h"

#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Navigation/NavAgentSettings.h>
#include <Navigation/NavMeshGenerationSettings.h>

namespace rocks::test::nav_tile_rebuild_tests_file {

using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;

namespace {

// 기본 tile 너비(cm — trunc(1000 / 19) × 19)다.
constexpr double DefaultTileWidth = 988.0;
// 정밀도 한도(원점에서 2^22 cm) 밖의 tile 번호다.
constexpr int32 FarTile = 100000;

// 장애물·modifier가 있는 두 경계(겹침) 형상이다.
NavGeometry RichGeometry() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, -2500.0, -2500.0, 4500.0, 2500.0, 0.0);
    (void)nav_test_geometry::AddBox(geometry, 0.0, 0.0, 300.0, 0.0, 200.0);
    (void)nav_test_geometry::AddBox(geometry, 3100.0, -200.0, 250.0, 0.0, 120.0);
    (void)geometry.AddBoxModifier(
        Box<double>(Vec3d(-1500.0, 500.0, -50.0), Vec3d(-500.0, 900.0, 50.0)), Transform(),
        NavAreaObstacle);
    (void)geometry.AddBoxModifier(
        Box<double>(Vec3d(-300.0, -300.0, -50.0), Vec3d(300.0, 300.0, 50.0)),
        Transform(Rotator<double>(0.0, 30.0, 0.0).ToQuaternion(), Vec3d(-1200.0, -1200.0, 0.0),
                  Vec3d::One()),
        NavAreaNull);
    (void)geometry.AddCylinderModifier(
        250.0, 100.0, Transform(Quatd(), Vec3d(2600.0, 900.0, -50.0), Vec3d::One()),
        NavAreaObstacle);
    return geometry;
}

const Box<double> RichBounds[] = {Bounds(-2500.0, -2500.0, -200.0, 2500.0, 2500.0, 600.0),
                                  Bounds(2000.0, -1000.0, -200.0, 4500.0, 1500.0, 600.0)};

Result<NavMesh> BuildRich(const NavGeometry& geometry) noexcept {
    return NavMeshBuilder::Build(geometry, RichBounds, NavAgentSettings{},
                                 NavMeshGenerationSettings{}, NavAreaTable());
}

bool SameBytes(const NavMesh& left, const NavMesh& right) noexcept {
    SystemAllocator allocator;
    Array<uint8> a(allocator);
    Array<uint8> b(allocator);
    if (!navigation::AppendTileBytes(left, a) || !navigation::AppendTileBytes(right, b) ||
        a.IsEmpty() || a.Size() != b.Size()) {
        return false;
    }

    for (usize i = 0; i < a.Size(); ++i) {
        if (a[i] != b[i]) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(NavTile_IncrementalMatchesFull) {
    // 빈 형상으로 지은 navmesh(같은 경계 — 같은 원점·문맥)의 모든 경계 tile을 형상으로 다시 지으면
    // 전체 빌드와 tile byte가 같다. 한 묶음 commit과 거꾸로 하나씩 commit이 같다(link는 뺀 byte).
    const NavGeometry geometry = RichGeometry();
    Result<NavMesh> full = BuildRich(geometry);
    REQUIRE(full);
    REQUIRE(full.Value().TileCount() > 4u);

    SystemAllocator allocator;
    Array<NavTileCoord> coords(allocator);
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(full.Value(), coords));
    REQUIRE(coords.Size() > 4u);

    // 한 묶음.
    Result<NavMesh> batch = BuildRich(NavGeometry());
    REQUIRE(batch);
    CHECK(batch.Value().TileCount() == 0u);
    Array<NavTileData> tiles(allocator);
    for (const NavTileCoord coord : coords) {
        Result<NavTileData> tile = NavMeshBuilder::BuildTile(batch.Value(), coord, geometry);
        REQUIRE(tile);
        REQUIRE(tiles.TryPushBack(Move(tile.Value())));
    }

    REQUIRE(NavMeshBuilder::CommitTiles(batch.Value(), tiles.View()));
    CHECK(batch.Value().Version() == 2u);
    CHECK(batch.Value().TileCount() == full.Value().TileCount());
    for (const NavTileData& tile : tiles) {
        CHECK(tile.IsEmpty());
    }

    CHECK(SameBytes(full.Value(), batch.Value()));

    // 거꾸로 하나씩(이웃이 더해지는 순서가 다르다).
    Result<NavMesh> single = BuildRich(NavGeometry());
    REQUIRE(single);
    for (usize i = coords.Size(); i > 0; --i) {
        Result<NavTileData> tile =
            NavMeshBuilder::BuildTile(single.Value(), coords[i - 1], geometry);
        REQUIRE(tile);
        NavTileData one[] = {Move(tile.Value())};
        REQUIRE(NavMeshBuilder::CommitTiles(single.Value(), one));
    }

    CHECK(single.Value().Version() == 1u + coords.Size());
    CHECK(SameBytes(full.Value(), single.Value()));

    // 다시 지은 navmesh에서도 경로가 같다(link가 이어졌다).
    const NavPathQuery query =
        nav_test_geometry::PathQuery({-2000.0, -2000.0, 0.0}, {4000.0, 1000.0, 0.0});
    const NavPathResult fullPath = full.Value().FindPath(query);
    const NavPathResult singlePath = single.Value().FindPath(query);
    REQUIRE(nav_test_geometry::Succeeded(fullPath));
    REQUIRE(nav_test_geometry::Succeeded(singlePath));
    CHECK(!fullPath.partial);
    CHECK(!singlePath.partial);
    CHECK(fullPath.path.points.Size() == singlePath.path.points.Size());
}

TEST(NavTile_EmptyTileRemoves) {
    // 형상 없는 tile은 빈 tile이고 commit은 그 자리 tile을 지운다. 묶음마다 판이 한 번 오르고 빈
    // 묶음은 판을 바꾸지 않는다.
    Result<NavMesh> built = BuildRich(RichGeometry());
    REQUIRE(built);
    NavMesh& navMesh = built.Value();
    const uint32 before = navMesh.TileCount();
    SystemAllocator allocator;
    Array<NavTileCoord> coords(allocator);
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(navMesh, coords));
    REQUIRE(coords.Size() >= 2u);

    Result<NavTileData> first = NavMeshBuilder::BuildTile(navMesh, coords[0], NavGeometry());
    Result<NavTileData> second = NavMeshBuilder::BuildTile(navMesh, coords[1], NavGeometry());
    REQUIRE(first);
    REQUIRE(second);
    CHECK(first.Value().IsEmpty());
    CHECK(first.Value().ByteSize() == 0u);
    CHECK(first.Value().Coord() == coords[0]);
    NavTileData tiles[] = {Move(first.Value()), Move(second.Value())};
    REQUIRE(NavMeshBuilder::CommitTiles(navMesh, tiles));
    CHECK(navMesh.TileCount() == before - 2u);
    CHECK(navMesh.Version() == 2u);
    REQUIRE(NavMeshBuilder::CommitTiles(navMesh, Span<NavTileData>()));
    CHECK(navMesh.Version() == 2u);
}

TEST(NavTile_OtherNavMeshRejected) {
    // 다른 navmesh(같은 설정이어도)가 지은 tile은 아무것도 바꾸지 않고 거부한다.
    const NavGeometry geometry = RichGeometry();
    Result<NavMesh> left = BuildRich(geometry);
    Result<NavMesh> right = BuildRich(geometry);
    REQUIRE(left);
    REQUIRE(right);
    Result<NavTileData> tile = NavMeshBuilder::BuildTile(left.Value(), {0, 0}, NavGeometry());
    REQUIRE(tile);
    NavTileData tiles[] = {Move(tile.Value())};
    Result<void> committed = NavMeshBuilder::CommitTiles(right.Value(), tiles);
    CHECK(!committed && committed.Error() == ErrorCode::InvalidArgument);
    CHECK(right.Value().Version() == 1u);
    CHECK(right.Value().TileCount() == left.Value().TileCount());
}

TEST(NavTile_PoolAndBoundsTiles) {
    // tile 자리는 경계 격자 tile 수(겹친 경계는 한 번) × 2다. 경계 tile 목록은 (y, x) 순이다.
    const double half = DefaultTileWidth * 1.5;
    const Box<double> bounds[] = {Bounds(-half, -half, -200.0, half, half, 600.0),
                                  Bounds(-half, -half, -200.0, 0.0, 0.0, 600.0)};
    Result<NavMesh> built = NavMeshBuilder::Build(NavGeometry(), bounds, NavAgentSettings{},
                                                  NavMeshGenerationSettings{}, NavAreaTable());
    REQUIRE(built);
    SystemAllocator allocator;
    Array<NavTileCoord> coords(allocator);
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(built.Value(), coords));
    REQUIRE(!coords.IsEmpty());
    CHECK(built.Value().TilePoolSize() == coords.Size() * 2u);
    for (usize i = 1; i < coords.Size(); ++i) {
        const NavTileCoord& a = coords[i - 1];
        const NavTileCoord& b = coords[i];
        CHECK((a.y < b.y || (a.y == b.y && a.x < b.x)));
    }

    // 빈 navmesh는 자리가 없다.
    CHECK(NavMesh().TilePoolSize() == 0u);
}

TEST(NavTile_CoordinateRules) {
    // 경계 밖 좌표는 빈 tile이고, 정밀도 한도 밖 좌표는 거부한다. 빈 navmesh는 NotReady다.
    const NavGeometry geometry = RichGeometry();
    Result<NavMesh> built = BuildRich(geometry);
    REQUIRE(built);
    Result<NavTileData> outside = NavMeshBuilder::BuildTile(built.Value(), {40, 40}, geometry);
    REQUIRE(outside);
    CHECK(outside.Value().IsEmpty());
    Result<NavTileData> far = NavMeshBuilder::BuildTile(built.Value(), {FarTile, 0}, geometry);
    CHECK(!far && far.Error() == ErrorCode::InvalidArgument);

    NavMesh empty;
    Result<NavTileData> none = NavMeshBuilder::BuildTile(empty, {0, 0}, geometry);
    CHECK(!none && none.Error() == ErrorCode::NotReady);
    Result<void> nothing = NavMeshBuilder::CommitTiles(empty, Span<NavTileData>());
    CHECK(!nothing && nothing.Error() == ErrorCode::NotReady);
    SystemAllocator allocator;
    Array<NavTileCoord> coords(allocator);
    Result<void> listed = NavMeshBuilder::AppendBoundsTiles(empty, coords);
    CHECK(!listed && listed.Error() == ErrorCode::NotReady);
}

} // namespace rocks::test::nav_tile_rebuild_tests_file
