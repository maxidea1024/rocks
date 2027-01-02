// 저장한 tile 표면에서 다시 짓기의 시험이다(Docs/Design/Navigation 14.3·14.5·14.7절, NV14a):
// 표면에서 지은 tile의 byte가 형상부터 지은 tile과 같음, 통째로 비운 tile의 표면, 담지 않는 표면,
// commit이 표면을 바꾸는 규칙, 문맥 사본과 일부 좌표 빌드, 손상된 표면.
#include "../Private/NavTileSurface.h"
#include "NavHeightfieldTestSupport.h"
#include "NavTestGeometry.h"

#include <Base/InitializerList.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Navigation/NavMeshTileBytes.h>
#include <Navigation/NavRegionPartitioning.h>
#include <Navigation/NavigationAllocator.h>
#include <Task/WorkerScheduler.h>

namespace rocks::test::nav_tile_surface_tests_file {

using nav_test_geometry::AddBox;
using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;

namespace {

using TileSurfaceRef = SharedPtr<const navigation::NavTileSurface>;

constexpr uint32 WorkerCount = 3;
// 기본 tile 너비(cm)다.
constexpr double TileWidth = 988.0;
// 위층 바닥의 높이(cm)다.
constexpr double UpperHeight = 300.0;

const Box<double> SceneBounds[] = {Bounds(-2500.0, -2500.0, -800.0, 2500.0, 2500.0, 1200.0)};

// 두 층과 장애물이다. hills면 아래층이 완만한 언덕이다.
NavGeometry Ground(bool hills) noexcept {
    NavGeometry geometry;
    if (hills) {
        const double half = -nav_heightfield::FieldLength * 0.5;
        CHECK(geometry.AddHeightfield(
            nav_heightfield::MakeHills(),
            Transform(Quatd::Identity(), Vec3d(half, half, 0.0), Vec3d::One()),
            Transform::Identity()));
    } else {
        CHECK(AddFloor(geometry, -2500.0, -2500.0, 2500.0, 2500.0, 0.0));
    }

    CHECK(AddFloor(geometry, -1200.0, -1200.0, 900.0, 900.0, UpperHeight));
    CHECK(AddBox(geometry, 1500.0, 0.0, 250.0, 0.0, 200.0));
    CHECK(AddBox(geometry, -300.0, -300.0, 120.0, UpperHeight, 90.0));
    return geometry;
}

// modifier와 link의 갈래다.
enum class Inputs {
    None,
    One,
    Overlapping,
    AcrossTileEdge,
    WholeTile,
    AgentHeight,
    Replace,
    Link,
    Count,
};

void AddModifier(NavGeometry& geometry, const Vec3d& low, const Vec3d& high, uint8 area) noexcept {
    CHECK(geometry.AddBoxModifier(Box<double>(low, high), Transform(), area));
}

void AddInputs(NavGeometry& geometry, Inputs inputs) noexcept {
    switch (inputs) {
    case Inputs::None:
    case Inputs::Count:
        break;
    case Inputs::One:
        AddModifier(geometry, {-700.0, 400.0, -100.0}, {-300.0, 800.0, 100.0}, NavAreaNull);
        break;
    case Inputs::Overlapping:
        for (const double step : {0.0, 90.0, 180.0, 270.0, 360.0}) {
            AddModifier(geometry, {1200.0 + step, 1200.0 + step, -100.0},
                        {1500.0 + step, 1600.0 + step, 100.0},
                        step == 180.0 ? NavAreaNull : NavAreaObstacle);
        }

        break;
    case Inputs::AcrossTileEdge:
        CHECK(geometry.AddBoxModifier(
            Box<double>(Vec3d(-200.0, -200.0, -100.0), Vec3d(200.0, 200.0, 100.0)),
            Transform(Rotator<double>(0.0, 30.0, 0.0).ToQuaternion(),
                      Vec3d(TileWidth, -TileWidth, 0.0), Vec3d::One()),
            NavAreaNull));
        break;
    case Inputs::WholeTile:
        AddModifier(geometry, {-10.0, -10.0, -800.0}, {2.0 * TileWidth, 2.0 * TileWidth, 1200.0},
                    NavAreaNull);
        break;
    case Inputs::AgentHeight:
        AddModifier(geometry, {-900.0, -900.0, 120.0}, {-500.0, -500.0, 200.0}, NavAreaNull);
        CHECK(!geometry.modifiers.IsEmpty());
        geometry.modifiers[geometry.modifiers.Size() - 1].includeAgentHeight = true;
        break;
    case Inputs::Replace:
        AddModifier(geometry, {-2000.0, 1000.0, -100.0}, {-1000.0, 2000.0, 100.0}, NavAreaObstacle);
        AddModifier(geometry, {-1600.0, 1200.0, -100.0}, {-800.0, 1800.0, 100.0}, NavAreaNull);
        CHECK(geometry.modifiers.Size() == 2u);
        geometry.modifiers[1].replaceArea = NavAreaObstacle;
        break;
    case Inputs::Link: {
        NavOffMeshLink link;
        link.start = {1000.0, -600.0, 0.0};
        link.end = {700.0, -600.0, UpperHeight};
        CHECK(geometry.AddLink(link));
        break;
    }
    }
}

Result<NavMesh> Build(const NavGeometry& geometry, bool keepSurfaces,
                      const NavMeshGenerationSettings& generation = {},
                      WorkerScheduler* scheduler = nullptr) noexcept {
    return NavMeshBuilder::Build(geometry, SceneBounds, NavAgentSettings{}, generation,
                                 NavAreaTable(), scheduler, 0, keepSurfaces);
}

bool SameTiles(const NavMesh& left, const NavMesh& right) noexcept {
    SystemAllocator allocator;
    Array<uint8> a(allocator);
    Array<uint8> b(allocator);
    return navigation::AppendTileBytes(left, a) && navigation::AppendTileBytes(right, b) &&
           a.Size() == b.Size() && !a.IsEmpty() && memcmp(a.Data(), b.Data(), a.Size()) == 0;
}

Array<NavTileCoord> AllTiles(const NavMesh& navMesh) noexcept {
    Array<NavTileCoord> coords(NavigationAllocator());
    CHECK(NavMeshBuilder::AppendBoundsTiles(navMesh, coords));
    return coords;
}

// navMesh가 쥔 표면 모두에서 inputs로 다시 지어 넣는다.
bool RebuildFromSurfaces(NavMesh& navMesh, const NavGeometry& inputs) noexcept {
    const Array<NavTileCoord> coords = AllTiles(navMesh);
    Array<NavTileData> tiles(NavigationAllocator());
    for (const NavTileCoord coord : coords) {
        const TileSurfaceRef surface = NavMeshBuilder::TileSurface(navMesh, coord);
        if (!surface) {
            continue;
        }

        auto tile = NavMeshBuilder::BuildTileFromSurface(navMesh, coord, *surface, inputs);
        if (!tile || !tiles.TryPushBack(Move(tile.Value()))) {
            return false;
        }
    }

    return !tiles.IsEmpty() && NavMeshBuilder::CommitTiles(navMesh, tiles.View()).IsOk();
}

usize SurfaceCount(const NavMesh& navMesh) noexcept {
    usize count = 0;
    for (const NavTileCoord coord : AllTiles(navMesh)) {
        count += NavMeshBuilder::TileSurface(navMesh, coord) ? 1u : 0u;
    }

    return count;
}

// 점을 품는 tile이다.
NavTileCoord TileAt(const NavMesh& navMesh, const Vec3d& point) noexcept {
    auto context = NavMeshBuilder::CaptureTileContext(navMesh);
    if (!context) {
        CHECK(false);
        return {};
    }

    for (const NavTileCoord coord : AllTiles(navMesh)) {
        const Vec3d center = context.Value().TileCenter(coord);
        const double half = context.Value().TileWidth() * 0.5;
        if (point.x >= center.x - half && point.x < center.x + half && point.y >= center.y - half &&
            point.y < center.y + half) {
            return coord;
        }
    }

    CHECK(false);
    return {};
}

// raw를 다시 눌러 표면으로 만든다.
TileSurfaceRef Repack(const navigation::NavTileSurface& like, Span<const uint8> raw) noexcept {
    auto made = SharedPtr<navigation::NavTileSurface>::TryMake(NavigationAllocator());
    auto settings = CompressionSettings::TryDefault(CompressionFormat::Zstd);
    if (!made || !settings || !TryCompressAppend(settings.Value(), raw, made.Value()->packed)) {
        return {};
    }

    made.Value()->minHeight = like.minHeight;
    made.Value()->maxHeight = like.maxHeight;
    return Move(made.Value());
}

Array<uint8> Unpack(const navigation::NavTileSurface& surface) noexcept {
    Array<uint8> raw(NavigationAllocator());
    CHECK(TryDecompressAppend(CompressionFormat::Zstd, surface.packed.View(), usize{1} << 24, raw));
    return raw;
}

} // namespace

TEST(NavTileSurface_RebuildMatchesGeometry) {
    for (const bool hills : {false, true}) {
        for (const NavRegionPartitioning partitioning :
             {NavRegionPartitioning::Watershed, NavRegionPartitioning::Monotone,
              NavRegionPartitioning::Layers}) {
            NavMeshGenerationSettings generation;
            generation.partitioning = partitioning;
            const NavGeometry ground = Ground(hills);
            Result<NavMesh> kept = Build(ground, true, generation);
            REQUIRE(kept);
            REQUIRE(SurfaceCount(kept.Value()) > 4u);
            for (usize index = 0; index < static_cast<usize>(Inputs::Count); ++index) {
                const Inputs inputs = static_cast<Inputs>(index);
                NavGeometry whole = Ground(hills);
                AddInputs(whole, inputs);
                Result<NavMesh> full = Build(whole, false, generation);
                REQUIRE(full);
                NavGeometry only;
                AddInputs(only, inputs);
                // 앞 갈래를 지은 navmesh에 이어서 짓는다. 표면은 처음 것 그대로다.
                REQUIRE(RebuildFromSurfaces(kept.Value(), only));
                CHECK(full.Value().TileCount() == kept.Value().TileCount());
                CHECK(SameTiles(full.Value(), kept.Value()));
            }
        }
    }
}

TEST(NavTileSurface_KeepingDoesNotChangeTiles) {
    NavGeometry geometry = Ground(false);
    AddInputs(geometry, Inputs::Overlapping);
    Result<NavMesh> plain = Build(geometry, false);
    Result<NavMesh> kept = Build(geometry, true);
    SystemAllocator allocator;
    WorkerScheduler workers(allocator);
    WorkerSchedulerConfig config;
    config.workerCount = WorkerCount;
    REQUIRE(workers.Start(config));
    Result<NavMesh> parallel = Build(geometry, true, {}, &workers);
    REQUIRE(plain && kept && parallel);
    CHECK(SameTiles(plain.Value(), kept.Value()));
    CHECK(SameTiles(plain.Value(), parallel.Value()));
    CHECK(SurfaceCount(plain.Value()) == 0u);
    for (const NavTileCoord coord : AllTiles(kept.Value())) {
        const TileSurfaceRef left = NavMeshBuilder::TileSurface(kept.Value(), coord);
        const TileSurfaceRef right = NavMeshBuilder::TileSurface(parallel.Value(), coord);
        REQUIRE(static_cast<bool>(left) == static_cast<bool>(right));
        CHECK(!left ||
              (left->packed.Size() == right->packed.Size() &&
               memcmp(left->packed.Data(), right->packed.Data(), left->packed.Size()) == 0));
    }
}

TEST(NavTileSurface_EmptiedTileComesBack) {
    // modifier가 통째로 비운 좌표도 표면은 남는다. modifier를 치우면 tile이 생긴다.
    NavGeometry geometry = Ground(false);
    AddInputs(geometry, Inputs::WholeTile);
    Result<NavMesh> navMesh = Build(geometry, true);
    Result<NavMesh> open = Build(Ground(false), false);
    REQUIRE(navMesh && open);
    CHECK(navMesh.Value().TileCount() < open.Value().TileCount());
    REQUIRE(RebuildFromSurfaces(navMesh.Value(), NavGeometry()));
    CHECK(SameTiles(navMesh.Value(), open.Value()));
}

TEST(NavTileSurface_SkipsGroundOnlyInBorder) {
    // 옆 tile의 바닥이 가장자리에만 걸친 좌표는 담지 않는다. 표면의 수는 tile의 수와 같다.
    Result<NavMesh> probe = Build(NavGeometry(), true);
    REQUIRE(probe);
    CHECK(SurfaceCount(probe.Value()) == 0u);
    auto context = NavMeshBuilder::CaptureTileContext(probe.Value());
    REQUIRE(context);
    const NavTileCoord tile = TileAt(probe.Value(), Vec3d(300.0, 300.0, 0.0));
    const Vec3d center = context.Value().TileCenter(tile);
    const double half = context.Value().TileWidth() * 0.5;
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, center.x - half, center.y - half, center.x + half, center.y + half,
                     0.0));
    Result<NavMesh> navMesh = Build(geometry, true);
    REQUIRE(navMesh);
    CHECK(navMesh.Value().TileCount() == 1u);
    CHECK(SurfaceCount(navMesh.Value()) == 1u);
    CHECK(NavMeshBuilder::TileSurface(navMesh.Value(), tile));
}

TEST(NavTileSurface_CommitReplacesSurface) {
    Result<NavMesh> navMesh = Build(Ground(false), true);
    REQUIRE(navMesh);
    const NavTileCoord tile = TileAt(navMesh.Value(), Vec3d(1500.0, 0.0, 0.0));
    const TileSurfaceRef first = NavMeshBuilder::TileSurface(navMesh.Value(), tile);
    REQUIRE(first);

    // 표면에서 지은 tile은 쥔 표면을 그대로 둔다.
    auto same = NavMeshBuilder::BuildTileFromSurface(navMesh.Value(), tile, *first, NavGeometry());
    REQUIRE(same);
    REQUIRE(NavMeshBuilder::CommitTiles(navMesh.Value(), Span<NavTileData>(&same.Value(), 1)));
    CHECK(NavMeshBuilder::TileSurface(navMesh.Value(), tile).Get() == first.Get());

    // 형상에서 지은 tile은 표면도 바꾼다. 문맥 사본에서 지어도 같다.
    NavGeometry flat;
    REQUIRE(AddFloor(flat, -2500.0, -2500.0, 2500.0, 2500.0, 0.0));
    auto context = NavMeshBuilder::CaptureTileContext(navMesh.Value());
    REQUIRE(context);
    auto changed = NavMeshBuilder::BuildTile(context.Value(), tile, flat);
    REQUIRE(changed);
    REQUIRE(NavMeshBuilder::CommitTiles(navMesh.Value(), Span<NavTileData>(&changed.Value(), 1)));
    const TileSurfaceRef second = NavMeshBuilder::TileSurface(navMesh.Value(), tile);
    REQUIRE(second);
    CHECK(second.Get() != first.Get());

    // 형상이 없어지면 표면도 없다.
    auto none = NavMeshBuilder::BuildTile(navMesh.Value(), tile, NavGeometry());
    REQUIRE(none);
    REQUIRE(NavMeshBuilder::CommitTiles(navMesh.Value(), Span<NavTileData>(&none.Value(), 1)));
    CHECK(!NavMeshBuilder::TileSurface(navMesh.Value(), tile));

    // 쥔 표면은 navmesh와 따로 산다. 문맥 사본으로도 표면에서 짓는다.
    auto back = NavMeshBuilder::BuildTileFromSurface(context.Value(), tile, *first, NavGeometry());
    REQUIRE(back);
    CHECK(!back.Value().IsEmpty());
}

TEST(NavTileSurface_SubsetKeepsSurfaces) {
    Result<NavMesh> navMesh = Build(Ground(false), true);
    REQUIRE(navMesh);
    const NavTileCoord tile = TileAt(navMesh.Value(), Vec3d(1500.0, 0.0, 0.0));
    Result<NavMesh> subset = NavMeshBuilder::BuildSubset(
        navMesh.Value(), Span<const NavTileCoord>(&tile, 1), Ground(false), nullptr);
    REQUIRE(subset);
    const TileSurfaceRef left = NavMeshBuilder::TileSurface(navMesh.Value(), tile);
    const TileSurfaceRef right = NavMeshBuilder::TileSurface(subset.Value(), tile);
    REQUIRE(left && right);
    REQUIRE(left->packed.Size() == right->packed.Size());
    CHECK(memcmp(left->packed.Data(), right->packed.Data(), left->packed.Size()) == 0);
}

TEST(NavTileSurface_RejectsDamagedBytes) {
    Result<NavMesh> navMesh = Build(Ground(false), true);
    REQUIRE(navMesh);
    const NavTileCoord tile = TileAt(navMesh.Value(), Vec3d(-300.0, -300.0, 0.0));
    const TileSurfaceRef surface = NavMeshBuilder::TileSurface(navMesh.Value(), tile);
    REQUIRE(surface);
    auto build = [&](const navigation::NavTileSurface& from) noexcept {
        auto built =
            NavMeshBuilder::BuildTileFromSurface(navMesh.Value(), tile, from, NavGeometry());
        return built ? ErrorCode::None : built.Error();
    };

    // 누른 byte를 하나씩 바꾸거나 자르면 checksum이나 길이가 어긋난다.
    for (usize i = 0; i < surface->packed.Size(); ++i) {
        navigation::NavTileSurface damaged;
        damaged.minHeight = surface->minHeight;
        damaged.maxHeight = surface->maxHeight;
        REQUIRE(damaged.packed.TryAppend(surface->packed.View()));
        damaged.packed[i] = static_cast<uint8>(damaged.packed[i] ^ 0x5au);
        const ErrorCode error = build(damaged);
        CHECK(error == ErrorCode::CorruptData || error == ErrorCode::None);
    }

    navigation::NavTileSurface cut;
    CHECK(build(cut) == ErrorCode::CorruptData);
    REQUIRE(cut.packed.TryAppend(surface->packed.View().Slice(0, surface->packed.Size() / 2)));
    CHECK(build(cut) == ErrorCode::CorruptData);

    // 바르게 누른 틀린 내용이다.
    Array<uint8> raw = Unpack(*surface);
    REQUIRE(!raw.IsEmpty());
    const TileSurfaceRef again = Repack(*surface, raw.View());
    REQUIRE(again);
    CHECK(build(*again) == ErrorCode::None);

    const TileSurfaceRef shorter = Repack(*surface, raw.View().Slice(0, raw.Size() - 1));
    REQUIRE(shorter);
    CHECK(build(*shorter) == ErrorCode::CorruptData);

    // 첫 칸의 span 수를 늘리면 길이가 맞지 않는다.
    Array<uint8> counts = Unpack(*surface);
    counts[0] = static_cast<uint8>(counts[0] + 1u);
    const TileSurfaceRef more = Repack(*surface, counts.View());
    REQUIRE(more);
    CHECK(build(*more) == ErrorCode::CorruptData);

    // span이 하나도 없는 표면은 만들지 않는 값이다.
    Array<uint8> zeros(NavigationAllocator());
    REQUIRE(zeros.TryResize(raw.Size()));
    memset(zeros.Data(), 0, zeros.Size());
    const TileSurfaceRef empty = Repack(*surface, zeros.View());
    REQUIRE(empty);
    CHECK(build(*empty) == ErrorCode::CorruptData);

    // 푼 byte를 하나씩 바꿔도 죽지 않는다. 높이의 위 byte를 바꾸면 범위나 순서가 어긋난다.
    for (usize i = 0; i < raw.Size(); i += 7) {
        const uint8 before = raw[i];
        raw[i] = static_cast<uint8>(before ^ 0xffu);
        const TileSurfaceRef damaged = Repack(*surface, raw.View());
        raw[i] = before;
        REQUIRE(damaged);
        const ErrorCode error = build(*damaged);
        CHECK(error == ErrorCode::CorruptData || error == ErrorCode::None);
    }
}

} // namespace rocks::test::nav_tile_surface_tests_file
