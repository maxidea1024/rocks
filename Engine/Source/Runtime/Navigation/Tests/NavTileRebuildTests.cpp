// navmesh tile 다시 짓기 시험이다(Docs/Design/Navigation 4.10절 NV4a2): 빈 navmesh의 모든 경계
// tile을 증분으로 다시 지으면 전체 빌드 tile byte와 같음(commit 순서 무관, tile 입력 범위와 겹치는
// 부분 형상·겹친 같은 비용 modifier 포함), 형상이 바뀐 뒤 바뀐 tile만 다시 지으면 바뀐 형상의 전체
// 빌드와 같음, 빈 tile commit은 지우기, 판, 다른 navmesh tile 거부, tile 자리 수, 경계 밖·정밀도
// 밖 좌표, 빈 navmesh. 경계 바꾸기(4.10절 NV4a3b — UpdateBounds·BoundsChangedTiles). 문맥 사본
// 빌드(4.10절 NV4b — worker에서 지은 tile, 잡은 때의 값, 다시 지은 navmesh의 commit 거부). 일부
// 좌표만 든 navmesh(8.8절 NV9d — BuildSubset).
#include <Navigation/NavMeshTileBytes.h>
#include "NavTestGeometry.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Function.h>
#include <Core/Memory/SystemAllocator.h>
#include <Navigation/NavAgentSettings.h>
#include <Navigation/NavMeshGenerationSettings.h>
#include <Task/WorkerScheduler.h>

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

// 두 상자가 겹치는지다(닿음 포함).
bool Touches(const Box<double>& a, const Box<double>& b) noexcept {
    return a.min.x <= b.max.x && a.max.x >= b.min.x && a.min.y <= b.max.y && a.max.y >= b.min.y &&
           a.min.z <= b.max.z && a.max.z >= b.min.z;
}

// box와 겹치는 삼각형·modifier만 원래 순서대로 고른 형상이다(NV4a3 색인 질의가 넘기는 모양 —
// 수집 번호는 달라지고 상대 순서만 같다).
NavGeometry SubsetFor(const NavGeometry& geometry, const Box<double>& box) noexcept {
    NavGeometry subset;
    for (usize triangle = 0; triangle < geometry.TriangleCount(); ++triangle) {
        const Vec3d& a = geometry.vertices[geometry.indices[triangle * 3]];
        const Vec3d& b = geometry.vertices[geometry.indices[triangle * 3 + 1]];
        const Vec3d& c = geometry.vertices[geometry.indices[triangle * 3 + 2]];
        const Box<double> bounds(
            Vec3d(math::Min(a.x, math::Min(b.x, c.x)), math::Min(a.y, math::Min(b.y, c.y)),
                  math::Min(a.z, math::Min(b.z, c.z))),
            Vec3d(math::Max(a.x, math::Max(b.x, c.x)), math::Max(a.y, math::Max(b.y, c.y)),
                  math::Max(a.z, math::Max(b.z, c.z))));
        if (Touches(bounds, box)) {
            CHECK(subset.AddTriangle(a, b, c));
        }
    }

    for (const NavAreaModifier& modifier : geometry.modifiers) {
        if (!Touches(modifier.bounds, box)) {
            continue;
        }

        NavAreaModifier copy = modifier;
        copy.firstPoint = static_cast<uint32>(subset.modifierPoints.Size());
        for (uint32 point = 0; point < modifier.pointCount; ++point) {
            CHECK(subset.modifierPoints.TryPushBack(
                geometry.modifierPoints[modifier.firstPoint + point]));
        }

        CHECK(subset.modifiers.TryPushBack(copy));
    }

    return subset;
}

// 비용이 같고 area가 다른 project area 둘(번호 2·3)이다.
constexpr uint8 Gravel = NavFirstProjectArea;
constexpr uint8 Sand = NavFirstProjectArea + 1;
constexpr float SharedCost = 3.0f;

// 비용이 같은 Gravel·Sand modifier 둘을 겹쳐 더한다(겹친 곳은 수집 순서로 정한다).
void AddOverlappingModifiers(NavGeometry& geometry, bool sandFirst) noexcept {
    const Box<double> gravel(Vec3d(1000.0, -2200.0, -50.0), Vec3d(1800.0, -1400.0, 50.0));
    const Box<double> sand(Vec3d(1400.0, -1800.0, -50.0), Vec3d(2200.0, -1000.0, 50.0));
    if (sandFirst) {
        CHECK(geometry.AddBoxModifier(sand, Transform(), Sand));
    }

    CHECK(geometry.AddBoxModifier(gravel, Transform(), Gravel));
    if (!sandFirst) {
        CHECK(geometry.AddBoxModifier(sand, Transform(), Sand));
    }
}

// 옮길 상자(중심 x만 바뀐다)다.
constexpr double MovedBoxY = 1800.0;
constexpr double MovedBoxHalf = 200.0;
constexpr double MovedBoxHeight = 150.0;

// RichGeometry에 중심 (x, MovedBoxY) 상자를 더한 형상이다.
NavGeometry GeometryWithBoxAt(double x) noexcept {
    NavGeometry geometry = RichGeometry();
    CHECK(nav_test_geometry::AddBox(geometry, x, MovedBoxY, MovedBoxHalf, 0.0, MovedBoxHeight));
    return geometry;
}

Box<double> MovedBoxBounds(double x) noexcept {
    return Bounds(x - MovedBoxHalf, MovedBoxY - MovedBoxHalf, 0.0, x + MovedBoxHalf,
                  MovedBoxY + MovedBoxHalf, MovedBoxHeight);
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

TEST(NavTile_PartialGeometryMatchesFull) {
    // tile마다 입력 범위(TileInputBounds)와 겹치는 삼각형·modifier만 원래 순서대로 넘겨도 전체
    // 빌드와 tile byte가 같다. 겹친 같은 비용 modifier는 수집 순서가 결과를 정한다(순서를 바꾸면
    // 다르다) — 부분 형상에서 번호가 달라져도 상대 순서가 같으면 같다.
    nav_test_geometry::AreaNames names;
    const NavAreaDefinition project[] = {names.Area("Gravel", SharedCost),
                                         names.Area("Sand", SharedCost)};
    REQUIRE(names.ready);
    Result<NavAreaTable> table = NavAreaTable::Create(&names.pool, project);
    REQUIRE(table);
    NavGeometry geometry = RichGeometry();
    AddOverlappingModifiers(geometry, false);
    NavGeometry swapped = RichGeometry();
    AddOverlappingModifiers(swapped, true);
    auto build = [&](const NavGeometry& input) noexcept {
        return NavMeshBuilder::Build(input, RichBounds, NavAgentSettings{},
                                     NavMeshGenerationSettings{}, table.Value());
    };

    Result<NavMesh> full = build(geometry);
    Result<NavMesh> swappedFull = build(swapped);
    REQUIRE(full);
    REQUIRE(swappedFull);
    CHECK(!SameBytes(full.Value(), swappedFull.Value()));

    Result<NavMesh> partial = build(NavGeometry());
    REQUIRE(partial);
    SystemAllocator allocator;
    Array<NavTileCoord> coords(allocator);
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(partial.Value(), coords));
    Array<NavTileData> tiles(allocator);
    usize smallest = geometry.TriangleCount();
    for (const NavTileCoord coord : coords) {
        Result<Box<double>> range = NavMeshBuilder::TileInputBounds(partial.Value(), coord);
        REQUIRE(range);
        const NavGeometry subset = SubsetFor(geometry, range.Value());
        smallest = math::Min(smallest, subset.TriangleCount());
        Result<NavTileData> tile = NavMeshBuilder::BuildTile(partial.Value(), coord, subset);
        REQUIRE(tile);
        REQUIRE(tiles.TryPushBack(Move(tile.Value())));
    }

    CHECK(smallest < geometry.TriangleCount());
    REQUIRE(NavMeshBuilder::CommitTiles(partial.Value(), tiles.View()));
    CHECK(SameBytes(full.Value(), partial.Value()));
}

TEST(NavTile_WideAgentRotatedModifiersMatchFull) {
    // 반경이 큰 agent는 45° 돌린 상자 modifier를 반경의 2배까지 넓혀 칠한다(miter). 입력 범위가 그
    // 넓힘을 담아야 tile마다 부분 형상으로 지어도 전체 빌드와 같다(4.10절 NV4a3a 리뷰 M1). modifier
    // 상자를 반경 넓힘이 없던 입력 범위 바로 밖(tile 가장자리에서 border·cs + cs 넘어)에 둔다 —
    // 꼭짓점 쪽 miter가 tile 안까지 칠한다.
    constexpr float WideRadius = 300.0f;
    constexpr double MiterReach = 2.0 * WideRadius; // NavGrowMiterFactor × 반경
    constexpr double ModifierHalf = 80.0;
    const double halfDiagonal = ModifierHalf * math::Sqrt(2.0);
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, -2500.0, -2500.0, 4500.0, 2500.0, 0.0));
    NavAgentSettings agent;
    agent.radius = WideRadius;
    auto build = [&](const NavGeometry& input) noexcept {
        return NavMeshBuilder::Build(input, RichBounds, agent, NavMeshGenerationSettings{},
                                     NavAreaTable());
    };

    Result<NavMesh> partial = build(NavGeometry());
    REQUIRE(partial);
    SystemAllocator allocator;
    Array<NavTileCoord> coords(allocator);
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(partial.Value(), coords));

    // 바닥 가운데 tile과 x 이웃으로 tile 가장자리·범위 넓힘을 잰다.
    bool placed = false;
    for (const NavTileCoord coord : coords) {
        Result<Box<double>> range = NavMeshBuilder::TileInputBounds(partial.Value(), coord);
        Result<Box<double>> next =
            NavMeshBuilder::TileInputBounds(partial.Value(), NavTileCoord{coord.x + 1, coord.y});
        if (!range || !next) {
            continue;
        }

        const Box<double>& r = range.Value();
        const double centerX = (r.min.x + r.max.x) * 0.5;
        const double centerY = (r.min.y + r.max.y) * 0.5;
        if (centerX < -1000.0 || centerX > 3000.0 || centerY < -1000.0 || centerY > 1000.0) {
            continue;
        }

        const double width = math::Abs(next.Value().min.x - r.min.x);
        const double grow = ((r.max.x - r.min.x) - width) * 0.5;
        const double oldGrow = grow - MiterReach;
        const bool nextIsRight = next.Value().min.x > r.min.x;
        const double edge = nextIsRight ? r.max.x - grow : r.min.x + grow;
        const double offset = oldGrow + 1.0 + halfDiagonal;
        const double x = nextIsRight ? edge + offset : edge - offset;
        REQUIRE(geometry.AddBoxModifier(Box<double>(Vec3d(-ModifierHalf, -ModifierHalf, -50.0),
                                                    Vec3d(ModifierHalf, ModifierHalf, 50.0)),
                                        Transform(Rotator<double>(0.0, 45.0, 0.0).ToQuaternion(),
                                                  Vec3d(x, centerY, 0.0), Vec3d::One()),
                                        NavAreaObstacle));
        placed = true;
        break;
    }

    REQUIRE(placed);
    Result<NavMesh> full = build(geometry);
    REQUIRE(full);
    Array<NavTileData> tiles(allocator);
    for (const NavTileCoord coord : coords) {
        Result<Box<double>> range = NavMeshBuilder::TileInputBounds(partial.Value(), coord);
        REQUIRE(range);
        Result<NavTileData> tile =
            NavMeshBuilder::BuildTile(partial.Value(), coord, SubsetFor(geometry, range.Value()));
        REQUIRE(tile);
        REQUIRE(tiles.TryPushBack(Move(tile.Value())));
    }

    REQUIRE(NavMeshBuilder::CommitTiles(partial.Value(), tiles.View()));
    CHECK(SameBytes(full.Value(), partial.Value()));
}

TEST(NavTile_ChangedTilesMatchFull) {
    // 상자를 옮긴 뒤 옛·새 상자 범위와 입력 범위가 겹치는 tile만 바뀐 형상의 부분으로 다시 지으면
    // 바뀐 형상의 전체 빌드와 tile byte가 같고, 경로도 같다(이웃 link가 다시 이어졌다).
    constexpr double OldX = -1800.0;
    constexpr double NewX = -300.0;
    const NavGeometry after = GeometryWithBoxAt(NewX);
    Result<NavMesh> navMesh = BuildRich(GeometryWithBoxAt(OldX));
    Result<NavMesh> full = BuildRich(after);
    REQUIRE(navMesh);
    REQUIRE(full);
    CHECK(!SameBytes(navMesh.Value(), full.Value()));

    SystemAllocator allocator;
    Array<NavTileCoord> coords(allocator);
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(navMesh.Value(), coords));
    const Box<double> oldBox = MovedBoxBounds(OldX);
    const Box<double> newBox = MovedBoxBounds(NewX);
    Array<NavTileData> tiles(allocator);
    for (const NavTileCoord coord : coords) {
        Result<Box<double>> range = NavMeshBuilder::TileInputBounds(navMesh.Value(), coord);
        REQUIRE(range);
        if (!Touches(range.Value(), oldBox) && !Touches(range.Value(), newBox)) {
            continue;
        }

        Result<NavTileData> tile =
            NavMeshBuilder::BuildTile(navMesh.Value(), coord, SubsetFor(after, range.Value()));
        REQUIRE(tile);
        REQUIRE(tiles.TryPushBack(Move(tile.Value())));
    }

    CHECK(!tiles.IsEmpty());
    CHECK(tiles.Size() < coords.Size());
    REQUIRE(NavMeshBuilder::CommitTiles(navMesh.Value(), tiles.View()));
    CHECK(SameBytes(navMesh.Value(), full.Value()));

    const NavPathQuery query =
        nav_test_geometry::PathQuery({-2200.0, 2200.0, 0.0}, {2200.0, 1400.0, 0.0});
    const NavPathResult fullPath = full.Value().FindPath(query);
    const NavPathResult rebuiltPath = navMesh.Value().FindPath(query);
    REQUIRE(nav_test_geometry::Succeeded(fullPath));
    REQUIRE(nav_test_geometry::Succeeded(rebuiltPath));
    CHECK(!rebuiltPath.partial);
    REQUIRE(fullPath.path.points.Size() == rebuiltPath.path.points.Size());
    for (usize i = 0; i < fullPath.path.points.Size(); ++i) {
        // poly ref는 tile salt가 달라 비교하지 않는다.
        CHECK(fullPath.path.points[i].location == rebuiltPath.path.points[i].location);
        CHECK(fullPath.path.points[i].flags == rebuiltPath.path.points[i].flags);
    }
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

    // 없는 tile을 지우는 빈 tile 묶음은 navmesh를 바꾸지 않아 판도 그대로다.
    Result<NavTileData> again = NavMeshBuilder::BuildTile(navMesh, coords[0], NavGeometry());
    REQUIRE(again);
    NavTileData none[] = {Move(again.Value())};
    REQUIRE(NavMeshBuilder::CommitTiles(navMesh, none));
    CHECK(navMesh.Version() == 2u);
    CHECK(navMesh.TileCount() == before - 2u);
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

TEST(NavTile_DirtyTiles) {
    // dirty 영역이 고르는 tile(4.10절 NV4a3a): tile 가운데 작은 영역은 그 tile 하나, 입력 범위
    // 가장자리 안이면 이웃도, 높이 범위·경계 밖은 없음, 전체를 덮으면 경계 tile 목록과 같다(겹친
    // 경계 중복 없이). 잘못된 상자·빈 navmesh는 거부한다.
    Result<NavMesh> built = BuildRich(RichGeometry());
    REQUIRE(built);
    const NavMesh& navMesh = built.Value();
    SystemAllocator allocator;
    Array<NavTileCoord> bounds(allocator);
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(navMesh, bounds));
    REQUIRE(bounds.Size() > 4u);
    // x 양쪽 이웃이 모두 경계 tile인 좌표를 고른다.
    NavTileCoord inside = bounds[0];
    for (usize i = 1; i + 1 < bounds.Size(); ++i) {
        if (bounds[i - 1].y == bounds[i].y && bounds[i + 1].y == bounds[i].y &&
            bounds[i - 1].x + 1 == bounds[i].x && bounds[i].x + 1 == bounds[i + 1].x) {
            inside = bounds[i];
            break;
        }
    }

    REQUIRE(!(inside == bounds[0]));
    Result<Box<double>> range = NavMeshBuilder::TileInputBounds(navMesh, inside);
    REQUIRE(range);
    const Vec3d center = range.Value().Center();
    auto pointArea = [](const Vec3d& at) noexcept {
        return Box<double>(at - Vec3d(1.0, 1.0, 1.0), at + Vec3d(1.0, 1.0, 1.0));
    };

    Array<NavTileCoord> coords(allocator);
    REQUIRE(NavMeshBuilder::AppendDirtyTiles(navMesh, pointArea(Vec3d(center.x, center.y, 0.0)),
                                             coords));
    REQUIRE(coords.Size() == 1u);
    CHECK(coords[0] == inside);

    // 입력 범위 안이지만 tile 밖(가장자리 넓힘)이면 이웃 tile도 고른다.
    coords.Clear();
    const Vec3d edge(range.Value().min.x + 2.0, center.y, 0.0);
    REQUIRE(NavMeshBuilder::AppendDirtyTiles(navMesh, pointArea(edge), coords));
    REQUIRE(coords.Size() == 2u);
    CHECK((coords[0] == inside || coords[1] == inside));
    CHECK(coords[0].y == coords[1].y);
    CHECK(coords[0].x + 1 == coords[1].x);

    // 높이 범위 위·경계 밖은 없다.
    coords.Clear();
    REQUIRE(NavMeshBuilder::AppendDirtyTiles(
        navMesh, pointArea(Vec3d(center.x, center.y, RichBounds[0].max.z + 500.0)), coords));
    REQUIRE(NavMeshBuilder::AppendDirtyTiles(navMesh, pointArea(Vec3d(-20000.0, -20000.0, 0.0)),
                                             coords));
    CHECK(coords.IsEmpty());

    // 전체를 덮으면 경계 tile 목록과 같다(겹친 경계는 한 번, (y, x) 순).
    REQUIRE(NavMeshBuilder::AppendDirtyTiles(
        navMesh, Bounds(-100000.0, -100000.0, -100.0, 100000.0, 100000.0, 100.0), coords));
    REQUIRE(coords.Size() == bounds.Size());
    for (usize i = 0; i < coords.Size(); ++i) {
        CHECK(coords[i] == bounds[i]);
    }

    // 잘못된 상자·빈 navmesh(out은 그대로).
    Result<void> inverted =
        NavMeshBuilder::AppendDirtyTiles(navMesh, Bounds(10.0, 0.0, 0.0, 0.0, 10.0, 10.0), coords);
    CHECK(!inverted && inverted.Error() == ErrorCode::InvalidArgument);
    Result<void> empty = NavMeshBuilder::AppendDirtyTiles(NavMesh(), pointArea(center), coords);
    CHECK(!empty && empty.Error() == ErrorCode::NotReady);
    CHECK(coords.Size() == bounds.Size());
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
    Result<Box<double>> farRange = NavMeshBuilder::TileInputBounds(built.Value(), {FarTile, 0});
    CHECK(!farRange && farRange.Error() == ErrorCode::InvalidArgument);

    // 입력 범위는 tile 너비에 양쪽 가장자리를 더한 만큼이다.
    Result<Box<double>> range = NavMeshBuilder::TileInputBounds(built.Value(), {0, 0});
    REQUIRE(range);
    CHECK(range.Value().max.x - range.Value().min.x > DefaultTileWidth);
    CHECK(range.Value().max.y - range.Value().min.y > DefaultTileWidth);
    CHECK(range.Value().min.z < RichBounds[0].min.z);
    CHECK(range.Value().max.z > RichBounds[0].max.z);

    NavMesh empty;
    Result<NavTileData> none = NavMeshBuilder::BuildTile(empty, {0, 0}, geometry);
    CHECK(!none && none.Error() == ErrorCode::NotReady);
    Result<Box<double>> noRange = NavMeshBuilder::TileInputBounds(empty, {0, 0});
    CHECK(!noRange && noRange.Error() == ErrorCode::NotReady);
    Result<void> nothing = NavMeshBuilder::CommitTiles(empty, Span<NavTileData>());
    CHECK(!nothing && nothing.Error() == ErrorCode::NotReady);
    SystemAllocator allocator;
    Array<NavTileCoord> coords(allocator);
    Result<void> listed = NavMeshBuilder::AppendBoundsTiles(empty, coords);
    CHECK(!listed && listed.Error() == ErrorCode::NotReady);
}

// 합 상자를 정하는 바깥 경계 둘과 그 사이 가운데 경계다(RichGeometry 바닥 위 — 가운데를 빼도 합
// 상자는 같다).
const Box<double> SideBounds[] = {Bounds(-2500.0, -2500.0, -200.0, -500.0, 2500.0, 600.0),
                                  Bounds(1500.0, -2500.0, -200.0, 4500.0, 2500.0, 600.0)};
const Box<double> AllBounds[] = {SideBounds[0], SideBounds[1],
                                 Bounds(-600.0, -1000.0, -200.0, 1600.0, 1000.0, 600.0)};

Result<NavMesh> BuildWith(const NavGeometry& geometry, Span<const Box<double>> bounds) noexcept {
    return NavMeshBuilder::Build(geometry, bounds, NavAgentSettings{}, NavMeshGenerationSettings{},
                                 NavAreaTable());
}

// 가장자리 경계 시험의 기대 좌표 범위다(tile 폭 988 — edge 상자가 닿는 tile 열·행에 여유 한 칸).
constexpr int EdgeColumnLimit = -5;
constexpr int EdgeRowReach = 3;

// 경계를 bounds로 바꾸고 BoundsChangedTiles가 고른 tile만 geometry로 다시 지어 commit한다.
// rebuilt는 다시 지은 좌표 수다.
bool ChangeBounds(NavMesh& navMesh, Span<const Box<double>> bounds, const NavGeometry& geometry,
                  usize& rebuilt) noexcept {
    SystemAllocator allocator;
    Array<NavTileCoord> coords(allocator);
    if (!NavMeshBuilder::BoundsChangedTiles(navMesh, bounds, coords) ||
        !NavMeshBuilder::UpdateBounds(navMesh, bounds)) {
        return false;
    }

    rebuilt = coords.Size();
    for (const NavTileCoord& coord : coords) {
        Result<NavTileData> tile = NavMeshBuilder::BuildTile(navMesh, coord, geometry);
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

TEST(NavTile_UpdateBoundsMatchesFresh) {
    // 경계를 바꾸고 BoundsChangedTiles 좌표만 다시 지으면 새 경계로 처음 지은 navmesh와 byte가
    // 같다(합 상자 같음 — 원점·높이 범위가 같다). 빼기와 다시 넣기 모두다. tile 자리는 처음 것
    // 그대로다.
    const NavGeometry geometry = RichGeometry();
    Result<NavMesh> built = BuildWith(geometry, AllBounds);
    Result<NavMesh> sides = BuildWith(geometry, SideBounds);
    Result<NavMesh> all = BuildWith(geometry, AllBounds);
    REQUIRE(built);
    REQUIRE(sides);
    REQUIRE(all);
    NavMesh& navMesh = built.Value();
    const uint32 pool = navMesh.TilePoolSize();
    CHECK(!SameBytes(navMesh, sides.Value()));

    usize removed = 0;
    REQUIRE(ChangeBounds(navMesh, SideBounds, geometry, removed));
    CHECK(removed > 0u);
    CHECK(SameBytes(navMesh, sides.Value()));
    CHECK(navMesh.TilePoolSize() == pool);

    usize added = 0;
    REQUIRE(ChangeBounds(navMesh, AllBounds, geometry, added));
    CHECK(added == removed);
    CHECK(SameBytes(navMesh, all.Value()));
    CHECK(navMesh.TilePoolSize() == pool);
}

TEST(NavTile_UpdateBoundsRejects) {
    // 고정 범위 밖(경계 없음·높이 밖·정밀도 밖·tile 자리 넘음)은 CapacityExceeded, 잘못된 상자는
    // InvalidArgument, 빈 navmesh는 NotReady다(UpdateBounds·BoundsChangedTiles 같음). 실패하면
    // navmesh 경계와 out은 그대로다.
    const NavGeometry geometry = RichGeometry();
    Result<NavMesh> built = BuildWith(geometry, AllBounds);
    REQUIRE(built);
    NavMesh& navMesh = built.Value();
    SystemAllocator allocator;
    Array<NavTileCoord> before(allocator);
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(navMesh, before));

    const Box<double> higher[] = {Bounds(-2500.0, -2500.0, -200.0, 4500.0, 2500.0, 700.0)};
    const Box<double> far[] = {Bounds(5000000.0, 0.0, -200.0, 5001000.0, 1000.0, 600.0)};
    const Box<double> wide[] = {Bounds(-20000.0, -20000.0, -200.0, 20000.0, 20000.0, 600.0)};
    const Box<double> inverted[] = {Bounds(10.0, 0.0, 0.0, 0.0, 10.0, 10.0)};
    Array<NavTileCoord> changed(allocator);
    auto errorOf = [&](Span<const Box<double>> bounds) noexcept {
        Result<void> listed = NavMeshBuilder::BoundsChangedTiles(navMesh, bounds, changed);
        Result<void> updated = NavMeshBuilder::UpdateBounds(navMesh, bounds);
        CHECK(static_cast<bool>(listed) == static_cast<bool>(updated));
        CHECK(listed || updated || listed.Error() == updated.Error());
        return updated ? ErrorCode::None : updated.Error();
    };
    CHECK(errorOf(Span<const Box<double>>()) == ErrorCode::CapacityExceeded);
    CHECK(errorOf(higher) == ErrorCode::CapacityExceeded);
    CHECK(errorOf(far) == ErrorCode::CapacityExceeded);
    CHECK(errorOf(wide) == ErrorCode::CapacityExceeded);
    CHECK(errorOf(inverted) == ErrorCode::InvalidArgument);
    CHECK(changed.IsEmpty());
    NavMesh none;
    Result<void> empty = NavMeshBuilder::UpdateBounds(none, AllBounds);
    CHECK(!empty && empty.Error() == ErrorCode::NotReady);
    Result<void> noTiles = NavMeshBuilder::BoundsChangedTiles(none, AllBounds, changed);
    CHECK(!noTiles && noTiles.Error() == ErrorCode::NotReady);

    Array<NavTileCoord> after(allocator);
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(navMesh, after));
    REQUIRE(after.Size() == before.Size());
    for (usize i = 0; i < after.Size(); ++i) {
        CHECK(after[i] == before[i]);
    }

    // 같은 경계(높이 끝이 처음 빌드 값과 같음)는 들어맞고 바뀐 tile이 없다.
    CHECK(errorOf(AllBounds) == ErrorCode::None);
    CHECK(changed.IsEmpty());
}

TEST(NavTile_BoundsChangedTiles) {
    // 큰 경계 안에 같은 높이의 작은 경계를 넣고 빼면 바뀐 tile이 없다(큰 경계가 그 tile을 모두
    // 덮는다 — 리뷰 M1). byte도 그 두 경계로 처음 지은 것과 같다.
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, -7000.0, -7000.0, 7000.0, 7000.0, 0.0));
    const Box<double> outer = Bounds(-6000.0, -6000.0, -200.0, 6000.0, 6000.0, 600.0);
    const Box<double> inner = Bounds(-1000.0, -1000.0, -200.0, 1000.0, 1000.0, 600.0);
    const Box<double> alone[] = {outer};
    const Box<double> both[] = {outer, inner};
    Result<NavMesh> built = BuildWith(geometry, alone);
    Result<NavMesh> fresh = BuildWith(geometry, both);
    REQUIRE(built);
    REQUIRE(fresh);
    NavMesh& navMesh = built.Value();
    SystemAllocator allocator;
    Array<NavTileCoord> coords(allocator);
    REQUIRE(NavMeshBuilder::BoundsChangedTiles(navMesh, both, coords));
    CHECK(coords.IsEmpty());
    REQUIRE(NavMeshBuilder::UpdateBounds(navMesh, both));
    CHECK(SameBytes(navMesh, fresh.Value()));
    REQUIRE(NavMeshBuilder::BoundsChangedTiles(navMesh, alone, coords));
    CHECK(coords.IsEmpty());

    // 큰 경계 가장자리에 붙은 경계는 그 둘레 tile만 고른다(전부가 아니다 — 합 상자는 같다).
    const Box<double> edge = Bounds(5000.0, -1000.0, -200.0, 6000.0, 1000.0, 600.0);
    const Box<double> withEdge[] = {outer, edge};
    Array<NavTileCoord> all(allocator);
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(navMesh, all));
    REQUIRE(NavMeshBuilder::BoundsChangedTiles(navMesh, withEdge, coords));
    CHECK(!coords.IsEmpty());
    CHECK(coords.Size() < all.Size());
    for (usize i = 1; i < coords.Size(); ++i) {
        CHECK(coords[i - 1].y < coords[i].y ||
              (coords[i - 1].y == coords[i].y && coords[i - 1].x < coords[i].x));
    }

    // edge(월드 X 5000~6000 → tile x 음수 끝, Y ±1000 → tile y -2~1)의 바깥 열과 그 높이 띠뿐이다.
    for (const NavTileCoord& coord : coords) {
        CHECK(coord.x <= EdgeColumnLimit);
        CHECK(coord.y >= -EdgeRowReach && coord.y <= EdgeRowReach);
    }

    usize rebuilt = 0;
    REQUIRE(ChangeBounds(navMesh, withEdge, geometry, rebuilt));
    Result<NavMesh> edgeFresh = BuildWith(geometry, withEdge);
    REQUIRE(edgeFresh);
    CHECK(SameBytes(navMesh, edgeFresh.Value()));
}

TEST(NavTile_BoundsGrowRebuildsRing) {
    // 경계 하나를 키우면 이전·새 상자가 모두 덮는 가운데 tile은 고르지 않고 둘레 띠만 다시 짓는다
    // (재확인 L1 — 남은 상자 없이도). 합 상자는 모서리 경계 둘이 고정한다. byte는 처음 빌드와 같다.
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, -7000.0, -7000.0, 7000.0, 7000.0, 0.0));
    const Box<double> lowCorner = Bounds(-6000.0, -6000.0, -200.0, -5500.0, -5500.0, 600.0);
    const Box<double> highCorner = Bounds(5500.0, 5500.0, -200.0, 6000.0, 6000.0, 600.0);
    const Box<double> small[] = {lowCorner, highCorner,
                                 Bounds(-2000.0, -2000.0, -200.0, 2000.0, 2000.0, 600.0)};
    const Box<double> grown[] = {lowCorner, highCorner,
                                 Bounds(-2900.0, -2900.0, -200.0, 2900.0, 2900.0, 600.0)};
    Result<NavMesh> built = BuildWith(geometry, small);
    Result<NavMesh> fresh = BuildWith(geometry, grown);
    REQUIRE(built);
    REQUIRE(fresh);
    NavMesh& navMesh = built.Value();
    SystemAllocator allocator;
    Array<NavTileCoord> coords(allocator);
    REQUIRE(NavMeshBuilder::BoundsChangedTiles(navMesh, grown, coords));
    REQUIRE(!coords.IsEmpty());
    for (const NavTileCoord& coord : coords) {
        // 가운데 2 × 2 tile(월드 ±988 안)은 두 상자가 모두 덮는다.
        CHECK(!(coord.x >= -1 && coord.x <= 0 && coord.y >= -1 && coord.y <= 0));
    }

    usize rebuilt = 0;
    REQUIRE(ChangeBounds(navMesh, grown, geometry, rebuilt));
    CHECK(rebuilt == coords.Size());
    CHECK(SameBytes(navMesh, fresh.Value()));
}

TEST(NavTile_BuildTileOutsideBounds) {
    // 경계 tile 범위 밖 좌표의 BuildTile은 그 자리에 형상이 있어도 빈 tile이다(빠진 경계의 tile을
    // 지운다).
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, -6000.0, -6000.0, 6000.0, 6000.0, 0.0));
    const Box<double> bounds[] = {Bounds(-1500.0, -1500.0, -200.0, 1500.0, 1500.0, 600.0)};
    Result<NavMesh> built = BuildWith(geometry, bounds);
    REQUIRE(built);
    const NavMesh& navMesh = built.Value();
    SystemAllocator allocator;
    Array<NavTileCoord> inBounds(allocator);
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(navMesh, inBounds));
    REQUIRE(!inBounds.IsEmpty());

    // 경계 tile의 좌표는 짓는다.
    Result<NavTileData> inside = NavMeshBuilder::BuildTile(navMesh, inBounds[0], geometry);
    REQUIRE(inside);
    CHECK(!inside.Value().IsEmpty());

    // 경계 tile 바로 옆과 몇 칸 밖(형상 있음)은 빈 tile이다.
    const int steps[] = {1, 3};
    for (const int step : steps) {
        NavTileCoord next = inBounds[inBounds.Size() - 1];
        next.x += step;
        Result<NavTileData> beside = NavMeshBuilder::BuildTile(navMesh, next, geometry);
        REQUIRE(beside);
        CHECK(beside.Value().IsEmpty());
        CHECK(beside.Value().Coord() == next);
    }
}

// worker에서 문맥 사본으로 지을 tile 하나다(몸체만 data·error를 쓴다).
struct ContextTileJob {
    const NavTileBuildContext* context = nullptr;
    NavTileCoord coord{};
    NavGeometry geometry;
    NavTileData data;
    ErrorCode error = ErrorCode::NotReady;
};

TEST(NavTile_ContextBuildOnWorkerMatchesFull) {
    // 문맥 사본(4.10절 NV4b)으로 worker에서 지은 바뀐 tile은 navmesh 판과 같은 크기이고, commit하면
    // 바뀐 형상의 전체 빌드와 byte가 같다. 사본과 결과의 빌드 번호는 navmesh의 것이다.
    constexpr double OldX = -1800.0;
    constexpr double NewX = -300.0;
    const NavGeometry after = GeometryWithBoxAt(NewX);
    Result<NavMesh> navMesh = BuildRich(GeometryWithBoxAt(OldX));
    Result<NavMesh> full = BuildRich(after);
    REQUIRE(navMesh);
    REQUIRE(full);
    Result<NavTileBuildContext> context = NavMeshBuilder::CaptureTileContext(navMesh.Value());
    REQUIRE(context);
    CHECK(context.Value().IsValid());
    CHECK(context.Value().BuildSerial() == navMesh.Value().BuildSerial());
    CHECK(context.Value().BuildSerial() != full.Value().BuildSerial());

    SystemAllocator allocator;
    Array<NavTileCoord> coords(allocator);
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(navMesh.Value(), coords));
    const Box<double> oldBox = MovedBoxBounds(OldX);
    const Box<double> newBox = MovedBoxBounds(NewX);
    Array<ContextTileJob> jobs(allocator);
    for (const NavTileCoord coord : coords) {
        Result<Box<double>> range = NavMeshBuilder::TileInputBounds(navMesh.Value(), coord);
        REQUIRE(range);
        if (!Touches(range.Value(), oldBox) && !Touches(range.Value(), newBox)) {
            continue;
        }

        ContextTileJob job;
        job.context = &context.Value();
        job.coord = coord;
        job.geometry = SubsetFor(after, range.Value());
        REQUIRE(jobs.TryPushBack(Move(job)));
    }

    REQUIRE(!jobs.IsEmpty());

    // job 배열은 다 채운 뒤에만 몸체에 넘긴다(자리가 바뀌지 않는다).
    WorkerScheduler scheduler(allocator);
    REQUIRE(scheduler.Start({.workerCount = 2}));
    Array<WorkerTaskHandle> handles(allocator);
    for (ContextTileJob& job : jobs) {
        ContextTileJob* raw = &job;
        auto body = Function<void(WorkerTaskContext&)>::TryCreate(
            allocator, [raw](WorkerTaskContext&) noexcept {
                Result<NavTileData> tile =
                    NavMeshBuilder::BuildTile(*raw->context, raw->coord, raw->geometry);
                raw->error = tile ? ErrorCode::None : tile.Error();
                if (tile) {
                    raw->data = Move(tile.Value());
                }
            });
        REQUIRE(body);
        auto task = scheduler.Submit(Move(body.Value()));
        REQUIRE(task);
        REQUIRE(handles.TryPushBack(Move(task.Value())));
    }

    for (const WorkerTaskHandle& handle : handles) {
        CHECK(handle.Wait());
    }

    REQUIRE(scheduler.Shutdown());
    Array<NavTileData> tiles(allocator);
    for (ContextTileJob& job : jobs) {
        REQUIRE(job.error == ErrorCode::None);
        CHECK(job.data.BuildSerial() == navMesh.Value().BuildSerial());
        Result<NavTileData> direct =
            NavMeshBuilder::BuildTile(navMesh.Value(), job.coord, job.geometry);
        REQUIRE(direct);
        CHECK(direct.Value().ByteSize() == job.data.ByteSize());
        REQUIRE(tiles.TryPushBack(Move(job.data)));
    }

    REQUIRE(NavMeshBuilder::CommitTiles(navMesh.Value(), tiles.View()));
    CHECK(SameBytes(navMesh.Value(), full.Value()));
}

TEST(NavTile_ContextKeepsCapturedState) {
    // 문맥 사본은 잡은 때의 값이다: navmesh 경계를 바꿔도 사본은 옛 경계로 짓고(빠진 경계 tile도
    // 짓는다), 다시 지은 navmesh는 사본이 지은 tile을 거부한다(빌드 번호). 경계 합 중심은 잡은
    // 경계의 것이다. 빈 navmesh·빈 문맥은 NotReady다.
    const NavGeometry geometry = RichGeometry();
    Result<NavMesh> built = BuildWith(geometry, AllBounds);
    REQUIRE(built);
    NavMesh& navMesh = built.Value();
    Result<NavTileBuildContext> context = NavMeshBuilder::CaptureTileContext(navMesh);
    REQUIRE(context);
    const Vec3d center = context.Value().BoundsCenter();
    CHECK(center.x == (SideBounds[0].min.x + SideBounds[1].max.x) * 0.5);
    CHECK(center.y == (SideBounds[0].min.y + SideBounds[0].max.y) * 0.5);

    SystemAllocator allocator;
    Array<NavTileCoord> all(allocator);
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(navMesh, all));
    REQUIRE(NavMeshBuilder::UpdateBounds(navMesh, SideBounds));
    Array<NavTileCoord> sides(allocator);
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(navMesh, sides));
    NavTileCoord removed{};
    bool found = false;
    for (const NavTileCoord& coord : all) {
        bool kept = false;
        for (const NavTileCoord& side : sides) {
            kept = kept || side == coord;
        }

        if (!kept) {
            removed = coord;
            found = true;
            break;
        }
    }

    REQUIRE(found);
    Result<NavTileData> fromContext = NavMeshBuilder::BuildTile(context.Value(), removed, geometry);
    Result<NavTileData> fromNavMesh = NavMeshBuilder::BuildTile(navMesh, removed, geometry);
    REQUIRE(fromContext);
    REQUIRE(fromNavMesh);
    CHECK(!fromContext.Value().IsEmpty());
    CHECK(fromNavMesh.Value().IsEmpty());

    // 같은 입력으로 다시 지은 navmesh(빌드 번호가 다르다)는 사본의 tile을 거부한다.
    Result<NavMesh> rebuilt = BuildWith(geometry, AllBounds);
    REQUIRE(rebuilt);
    CHECK(rebuilt.Value().BuildSerial() != context.Value().BuildSerial());
    NavTileData tiles[] = {Move(fromContext.Value())};
    Result<void> committed = NavMeshBuilder::CommitTiles(rebuilt.Value(), tiles);
    CHECK(!committed && committed.Error() == ErrorCode::InvalidArgument);
    CHECK(rebuilt.Value().Version() == 1u);

    NavMesh none;
    CHECK(none.BuildSerial() == 0u);
    Result<NavTileBuildContext> noContext = NavMeshBuilder::CaptureTileContext(none);
    CHECK(!noContext && noContext.Error() == ErrorCode::NotReady);
    const NavTileBuildContext empty;
    CHECK(!empty.IsValid());
    CHECK(empty.BuildSerial() == 0u);
    Result<NavTileData> nothing = NavMeshBuilder::BuildTile(empty, removed, geometry);
    CHECK(!nothing && nothing.Error() == ErrorCode::NotReady);
}

TEST(NavTile_SubsetMatchesFull) {
    // 다른 형상으로 지은 navmesh의 문맥으로 지은 부분 navmesh가 그 형상의 전체 빌드와 같다.
    const NavGeometry geometry = RichGeometry();
    Result<NavMesh> full = BuildRich(geometry);
    Result<NavMesh> source = BuildRich(NavGeometry());
    REQUIRE(full);
    REQUIRE(source);
    SystemAllocator allocator;
    Array<NavTileCoord> coords(allocator);
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(source.Value(), coords));
    REQUIRE(coords.Size() > 4u);

    Result<NavMesh> all =
        NavMeshBuilder::BuildSubset(source.Value(), coords.View(), geometry, nullptr);
    REQUIRE(all);
    CHECK(SameBytes(all.Value(), full.Value()));
    CHECK(all.Value().BuildSerial() != source.Value().BuildSerial());
    // 원래 navmesh는 읽기만 한다.
    CHECK(source.Value().TileCount() == 0u);
    CHECK(source.Value().Version() == 1u);

    // 좌표의 차례는 상관없다.
    Array<NavTileCoord> reversed(allocator);
    for (usize i = coords.Size(); i > 0; --i) {
        REQUIRE(reversed.TryPushBack(coords[i - 1]));
    }

    Result<NavMesh> shuffled =
        NavMeshBuilder::BuildSubset(source.Value(), reversed.View(), geometry, nullptr);
    REQUIRE(shuffled);
    CHECK(SameBytes(shuffled.Value(), full.Value()));

    WorkerScheduler scheduler(allocator);
    REQUIRE(scheduler.Start({.workerCount = 3}));
    Result<NavMesh> parallel =
        NavMeshBuilder::BuildSubset(source.Value(), coords.View(), geometry, &scheduler);
    CHECK(parallel);
    CHECK(parallel && SameBytes(parallel.Value(), full.Value()));
    REQUIRE(scheduler.Shutdown());

    // 좌표 하나만 지으면 그 tile만 있고, 전체 빌드에서 꺼낸 것과 같은 byte다.
    for (const NavTileCoord coord : coords) {
        Result<NavMesh> one = NavMeshBuilder::BuildSubset(
            source.Value(), Span<const NavTileCoord>(&coord, 1), geometry, nullptr);
        REQUIRE(one);
        Result<NavMesh> alone = BuildRich(NavGeometry());
        REQUIRE(alone);
        Result<NavTileData> tile = NavMeshBuilder::BuildTile(alone.Value(), coord, geometry);
        REQUIRE(tile);
        const bool empty = tile.Value().IsEmpty();
        CHECK(one.Value().TileCount() == (empty ? 0u : 1u));
        NavTileData tiles[] = {Move(tile.Value())};
        REQUIRE(NavMeshBuilder::CommitTiles(alone.Value(), tiles));
        CHECK(empty || SameBytes(one.Value(), alone.Value()));
    }
}

TEST(NavTile_SubsetRejects) {
    const NavGeometry geometry = RichGeometry();
    Result<NavMesh> built = BuildRich(geometry);
    REQUIRE(built);
    // 경계 밖 좌표와 빈 목록은 tile 없는 navmesh다.
    const NavTileCoord outside[] = {{40, 40}};
    Result<NavMesh> nothing =
        NavMeshBuilder::BuildSubset(built.Value(), outside, geometry, nullptr);
    REQUIRE(nothing);
    CHECK(nothing.Value().TileCount() == 0u);
    Result<NavMesh> empty = NavMeshBuilder::BuildSubset(built.Value(), {}, geometry, nullptr);
    REQUIRE(empty);
    CHECK(empty.Value().TileCount() == 0u);

    const NavTileCoord far[] = {{FarTile, 0}};
    Result<NavMesh> rejected = NavMeshBuilder::BuildSubset(built.Value(), far, geometry, nullptr);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    const NavMesh none;
    Result<NavMesh> missing = NavMeshBuilder::BuildSubset(none, outside, geometry, nullptr);
    CHECK(!missing && missing.Error() == ErrorCode::NotReady);
}

} // namespace rocks::test::nav_tile_rebuild_tests_file
