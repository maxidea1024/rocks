// tile 표면을 담은 레벨 navigation 데이터의 시험이다(Docs/Design/Navigation 14.4·14.7절, NV14b):
// 왕복, 표면만 있는 좌표, 원점 옮기기, 표면 없는 판 2 읽기, 틀의 손상, 셀 나누기, 편집 World의
// 저장과 열기.
#include <Navigation/NavLevelDataSplit.h>
#include "../Private/NavTileSurface.h"
#include "NavEditorLevelFixture.h"
#include "NavMapSettingsTestSupport.h"
#include "NavTestGeometry.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavMeshTileBytes.h>
#include <Navigation/NavigationAllocator.h>
#include <string.h>

namespace rocks::test::nav_level_data_surface_tests_file {

using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;

namespace {

using TileSurfaceRef = SharedPtr<const navigation::NavTileSurface>;

// 기본 tile 너비(cm)다.
constexpr double TileWidth = 988.0;
constexpr double ChunkSize = 3000.0;
// 머리말의 형식 판 자리(byte)다.
constexpr usize VersionOffset = 4;
constexpr uint32 SurfacelessVersion = 2;
// 이름이 빈 첫 agent에서 표면을 담았는지의 자리다: 머리말 24, 이름 길이 4, 지문 32, 원점 24, 폭과
// 높이 12 byte 다음이다.
constexpr usize HasSurfacesOffset = 96;

const Box<double> SceneBounds[] = {Bounds(-2500.0, -2500.0, -200.0, 2500.0, 2500.0, 600.0)};

// tile 하나를 통째로 덮는 modifier가 있는 바닥이다.
NavGeometry BlockedFloor() noexcept {
    NavGeometry geometry;
    CHECK(AddFloor(geometry, -2500.0, -2500.0, 2500.0, 2500.0, 0.0));
    CHECK(geometry.AddBoxModifier(
        Box<double>(Vec3d(-10.0, -10.0, -200.0), Vec3d(2.0 * TileWidth, 2.0 * TileWidth, 600.0)),
        Transform(), NavAreaNull));
    return geometry;
}

Result<NavMesh> BuildFloor(bool keepSurfaces = true) noexcept {
    return NavMeshBuilder::Build(BlockedFloor(), SceneBounds, NavAgentSettings{},
                                 NavMeshGenerationSettings{}, NavAreaTable(), nullptr, 0,
                                 keepSurfaces);
}

Result<Array<uint8>> Write(const NavMesh& navMesh, bool withSurfaces) noexcept {
    nav_test_geometry::AreaNames names;
    NavLevelDataWriter writer;
    if (Result<void> added =
            writer.AddAgent(navMesh, StringView(), SceneBounds, &names.pool, withSurfaces);
        !added) {
        return Result<Array<uint8>>::Failure(added.Error());
    }

    return writer.Finish();
}

// 데이터로 만든 navmesh다. 표면은 넣지 않는다.
Result<NavMesh> Attach(const NavLevelAgent& agent) noexcept {
    Result<NavMesh> made = NavMeshBuilder::CreateForLevelData(
        agent, NavAgentSettings{}, NavMeshGenerationSettings{}, NavAreaTable(), 64);
    for (usize i = 0; made && i < agent.tiles.Size(); ++i) {
        Result<NavTileData> tile = NavMeshBuilder::LevelTile(made.Value(), agent, i);
        if (!tile) {
            return Result<NavMesh>::Failure(tile.Error());
        }

        NavTileData tiles[] = {Move(tile.Value())};
        if (Result<void> committed = NavMeshBuilder::CommitTiles(made.Value(), tiles); !committed) {
            return Result<NavMesh>::Failure(committed.Error());
        }
    }

    return made;
}

bool SameSurface(const navigation::NavTileSurface& surface, Span<const uint8> bytes) noexcept {
    return surface.packed.Size() == bytes.Size() &&
           memcmp(surface.packed.Data(), bytes.Data(), bytes.Size()) == 0;
}

// 표면 없이 쓴 data를 판 2로 바꾼다. 판 3에서 더한 칸(표면을 담았는지, tile마다 표면 길이)을 뺀다.
Array<uint8> ToSurfacelessVersion(const Array<uint8>& data) noexcept {
    Array<uint8> out(NavigationAllocator());
    Result<NavLevelData> opened = NavLevelData::Open(data.View());
    if (!opened || opened.Value().Agents().Size() != 1u) {
        CHECK(false);
        return out;
    }

    usize from = HasSurfacesOffset + sizeof(uint32);
    bool copied = out.TryAppend(data.View().Slice(0, HasSurfacesOffset)).IsOk();
    for (const NavLevelTile& tile : opened.Value().Agents()[0].tiles) {
        const usize end = static_cast<usize>(tile.bytes.Data() - data.Data()) + tile.bytes.Size();
        copied = copied && out.TryAppend(data.View().Slice(from, end - from)).IsOk();
        from = end + sizeof(uint32);
    }

    CHECK(copied);
    CHECK(from == data.Size());
    memcpy(out.Data() + VersionOffset, &SurfacelessVersion, sizeof(SurfacelessVersion));
    return out;
}

} // namespace

TEST(NavLevelDataSurface_RoundTrip) {
    Result<NavMesh> built = BuildFloor();
    REQUIRE(built);
    Result<Array<uint8>> bytes = Write(built.Value(), true);
    REQUIRE(bytes);
    Result<NavLevelData> opened = NavLevelData::Open(bytes.Value().View());
    REQUIRE(opened);
    REQUIRE(opened.Value().Agents().Size() == 1u);
    const NavLevelAgent& agent = opened.Value().Agents()[0];
    CHECK(agent.hasSurfaces);

    usize surfaceOnly = 0;
    for (const NavLevelTile& tile : agent.tiles) {
        const TileSurfaceRef surface = NavMeshBuilder::TileSurface(built.Value(), tile.coord);
        REQUIRE(surface);
        CHECK(SameSurface(*surface, tile.surface));
        surfaceOnly += tile.bytes.IsEmpty() ? 1u : 0u;
    }

    // modifier가 통째로 비운 좌표도 표면을 남긴다.
    CHECK(surfaceOnly > 0u);
    CHECK(agent.tiles.Size() == built.Value().TileCount() + surfaceOnly);

    Result<NavMesh> attached = Attach(agent);
    REQUIRE(attached);
    CHECK(attached.Value().TileCount() == built.Value().TileCount());
    CHECK(!NavMeshBuilder::KeepsSurfaces(attached.Value()));
    REQUIRE(NavMeshBuilder::AdoptLevelSurfaces(attached.Value(), agent));
    CHECK(NavMeshBuilder::KeepsSurfaces(attached.Value()));

    // 되살린 navmesh를 다시 저장하면 같은 byte다.
    Result<Array<uint8>> again = Write(attached.Value(), true);
    REQUIRE(again);
    REQUIRE(again.Value().Size() == bytes.Value().Size());
    CHECK(memcmp(again.Value().Data(), bytes.Value().Data(), bytes.Value().Size()) == 0);
}

// 비운 좌표는 저장한 표면에서 modifier 없이 다시 지으면 형상부터 지은 tile이 된다.
TEST(NavLevelDataSurface_BlockedTileComesBack) {
    Result<NavMesh> built = BuildFloor();
    REQUIRE(built);
    Result<Array<uint8>> bytes = Write(built.Value(), true);
    REQUIRE(bytes);
    Result<NavLevelData> opened = NavLevelData::Open(bytes.Value().View());
    REQUIRE(opened);
    const NavLevelAgent& agent = opened.Value().Agents()[0];
    Result<NavMesh> attached = Attach(agent);
    REQUIRE(attached);

    const NavGeometry nothing;
    for (usize i = 0; i < agent.tiles.Size(); ++i) {
        auto surface = NavMeshBuilder::LevelSurface(attached.Value(), agent, i);
        REQUIRE(surface);
        REQUIRE(surface.Value());
        auto tile = NavMeshBuilder::BuildTileFromSurface(attached.Value(), agent.tiles[i].coord,
                                                         *surface.Value(), nothing);
        REQUIRE(tile);
        CHECK(!tile.Value().IsEmpty());
        NavTileData tiles[] = {Move(tile.Value())};
        REQUIRE(NavMeshBuilder::CommitTiles(attached.Value(), tiles));
    }

    NavGeometry open;
    REQUIRE(AddFloor(open, -2500.0, -2500.0, 2500.0, 2500.0, 0.0));
    Result<NavMesh> expected = NavMeshBuilder::Build(open, SceneBounds, NavAgentSettings{},
                                                     NavMeshGenerationSettings{}, NavAreaTable());
    REQUIRE(expected);
    SystemAllocator allocator;
    Array<uint8> a(allocator);
    Array<uint8> b(allocator);
    REQUIRE(navigation::AppendTileBytes(attached.Value(), a));
    REQUIRE(navigation::AppendTileBytes(expected.Value(), b));
    REQUIRE(a.Size() == b.Size());
    CHECK(memcmp(a.Data(), b.Data(), a.Size()) == 0);
}

// 원점이 다른 navmesh에는 표면의 높이 범위만 옮긴다.
TEST(NavLevelDataSurface_MovesHeightsOnly) {
    Result<NavMesh> built = BuildFloor();
    REQUIRE(built);
    Result<Array<uint8>> bytes = Write(built.Value(), true);
    REQUIRE(bytes);
    Result<NavLevelData> opened = NavLevelData::Open(bytes.Value().View());
    REQUIRE(opened);
    const NavLevelAgent& agent = opened.Value().Agents()[0];
    Result<NavMesh> attached = Attach(agent);
    REQUIRE(attached);

    const double rise = static_cast<double>(NavMeshGenerationSettings{}.cellHeight) * 100.0;
    NavLevelAgent moved;
    moved.origin = agent.origin + Vec3d(TileWidth, 0.0, rise);
    moved.tileWidth = agent.tileWidth;
    moved.minHeight = agent.minHeight;
    moved.maxHeight = agent.maxHeight;
    moved.hasSurfaces = true;
    REQUIRE(moved.tiles.TryPushBack(agent.tiles[0]));
    auto surface = NavMeshBuilder::LevelSurface(attached.Value(), moved, 0);
    REQUIRE(surface);
    REQUIRE(surface.Value());
    CHECK(SameSurface(*surface.Value(), agent.tiles[0].surface));
    constexpr double Tolerance = 0.01; // cm
    CHECK(math::Abs(static_cast<double>(surface.Value()->minHeight) -
                    static_cast<double>(agent.minHeight) - rise) < Tolerance);
    CHECK(math::Abs(static_cast<double>(surface.Value()->maxHeight) -
                    static_cast<double>(agent.maxHeight) - rise) < Tolerance);
    CHECK(NavMeshBuilder::LevelSurface(attached.Value(), moved, 1).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(NavLevelDataSurface_ReadsTheVersionWithoutSurfaces) {
    Result<NavMesh> built = BuildFloor(false);
    REQUIRE(built);
    Result<Array<uint8>> bytes = Write(built.Value(), false);
    REQUIRE(bytes);
    const Array<uint8> old = ToSurfacelessVersion(bytes.Value());
    Result<NavLevelData> opened = NavLevelData::Open(old.View());
    REQUIRE(opened);
    REQUIRE(opened.Value().Agents().Size() == 1u);
    const NavLevelAgent& agent = opened.Value().Agents()[0];
    CHECK(!agent.hasSurfaces);
    CHECK(agent.tiles.Size() == built.Value().TileCount());
    Result<NavMesh> attached = Attach(agent);
    REQUIRE(attached);
    CHECK(NavMeshBuilder::AdoptLevelSurfaces(attached.Value(), agent).Error() ==
          ErrorCode::InvalidArgument);

    // 판 2의 데이터를 다시 쓰면 판 3의 표면 없는 데이터다.
    Result<Array<uint8>> again = Write(attached.Value(), false);
    REQUIRE(again);
    REQUIRE(again.Value().Size() == bytes.Value().Size());
    CHECK(memcmp(again.Value().Data(), bytes.Value().Data(), bytes.Value().Size()) == 0);

    for (const uint32 version : {uint32{1}, NavLevelDataVersion + 1u}) {
        Array<uint8>& changed = bytes.Value();
        memcpy(changed.Data() + VersionOffset, &version, sizeof(version));
        CHECK(NavLevelData::Open(changed.View()).Error() == ErrorCode::Unsupported);
    }
}

TEST(NavLevelDataSurface_RejectsBrokenFrames) {
    Result<NavMesh> built = BuildFloor();
    REQUIRE(built);
    Result<Array<uint8>> bytes = Write(built.Value(), true);
    REQUIRE(bytes);
    // 표면을 담지 않았다면서 표면이 있거나, 모르는 값이다.
    for (const uint32 flag : {uint32{0}, uint32{2}}) {
        memcpy(bytes.Value().Data() + HasSurfacesOffset, &flag, sizeof(flag));
        CHECK(NavLevelData::OpenFrame(bytes.Value().View()).Error() == ErrorCode::CorruptData);
    }

    constexpr uint32 HasSurfaces = 1;
    memcpy(bytes.Value().Data() + HasSurfacesOffset, &HasSurfaces, sizeof(HasSurfaces));
    Result<NavLevelData> opened = NavLevelData::OpenFrame(bytes.Value().View());
    REQUIRE(opened);
    const NavLevelTile& first = opened.Value().Agents()[0].tiles[0];
    const usize lengthAt =
        static_cast<usize>(first.surface.Data() - bytes.Value().Data()) - sizeof(uint32);
    constexpr uint32 TooLong = NavMaxTileBytes + 1u;
    memcpy(bytes.Value().Data() + lengthAt, &TooLong, sizeof(TooLong));
    CHECK(NavLevelData::OpenFrame(bytes.Value().View()).Error() == ErrorCode::CorruptData);

    // tile도 표면도 없는 좌표는 쓰지 않는다.
    CHECK(!NavLevelData::IsTileValid(NavLevelTile{}));
}

// 표면은 tile과 같은 셀에 실리고, 표면만 있는 좌표도 주 데이터의 목록에 든다.
TEST(NavLevelDataSurface_CellsCarrySurfaces) {
    Result<NavMesh> built = BuildFloor();
    REQUIRE(built);
    Result<Array<uint8>> bytes = Write(built.Value(), true);
    REQUIRE(bytes);
    Result<NavLevelData> whole = NavLevelData::Open(bytes.Value().View());
    REQUIRE(whole);
    const NavLevelAgent& source = whole.Value().Agents()[0];
    Result<Array<uint8>> mainBytes = WriteNavMainData(whole.Value());
    REQUIRE(mainBytes);
    Result<NavLevelData> main = NavLevelData::Open(mainBytes.Value().View());
    REQUIRE(main);
    CHECK(main.Value().Agents()[0].hasSurfaces);
    CHECK(main.Value().Agents()[0].streamed.Size() == source.tiles.Size());

    Array<NavTileChunk> chunks(NavigationAllocator());
    REQUIRE(BuildNavTileChunks(whole.Value(), ChunkSize, chunks));
    usize found = 0;
    for (const NavTileChunk& chunk : chunks) {
        const NavTileChunk* one[] = {&chunk};
        Result<Array<uint8>> cellBytes = WriteNavCellData(whole.Value(), one);
        REQUIRE(cellBytes);
        Result<NavLevelData> cell = NavLevelData::Open(cellBytes.Value().View());
        REQUIRE(cell);
        const NavLevelAgent& agent = cell.Value().Agents()[0];
        CHECK(agent.hasSurfaces);
        for (const NavLevelTile& tile : agent.tiles) {
            for (const NavLevelTile& original : source.tiles) {
                if (original.coord.x != tile.coord.x || original.coord.y != tile.coord.y) {
                    continue;
                }

                ++found;
                REQUIRE(original.surface.Size() == tile.surface.Size());
                CHECK(memcmp(original.surface.Data(), tile.surface.Data(), tile.surface.Size()) ==
                      0);
                CHECK(original.bytes.Size() == tile.bytes.Size());
            }
        }
    }

    CHECK(found == source.tiles.Size());
}

#if ROCKS_WITH_EDITOR_DATA

using namespace nav_editor_level_fixture;
using namespace nav_map_settings_test_support;

namespace {

constexpr const char* AroundInvokersLayer =
    R"({ "Navigation": { "runtimeGeneration": "DynamicModifiersOnly",
                         "generateOnlyAroundInvokers": true } })";

bool HasSurfaces(const Array<uint8>& data) noexcept {
    Result<NavLevelData> opened = NavLevelData::Open(data.View());
    return opened && !opened.Value().Agents().IsEmpty() && opened.Value().Agents()[0].hasSurfaces;
}

bool ArriveAll(EditorLevel& editor) noexcept {
    return editor.Arrive(editor.first) && editor.Arrive(editor.second) &&
           SettleTiles(editor.fixture);
}

} // namespace

// 게임이 표면에서 다시 짓는 프로젝트만 표면을 저장한다.
TEST(NavLevelDataSurface_OnlyModifierProjectsStoreThem) {
    CHECK(HasSurfaces(SavedLevel(&AddScene, StringView(ModifiersOnlyLayer))));
    for (const char* layer : {DynamicLayer, AroundInvokersLayer}) {
        const Array<uint8> saved = SavedLevel(&AddScene, StringView(layer));
        CHECK(!saved.IsEmpty());
        CHECK(!HasSurfaces(saved));
    }
}

TEST(NavLevelDataSurface_ReopenedLevelKeepsThem) {
    const StringView layer(ModifiersOnlyLayer);
    const Array<uint8> stored = SavedLevel(&AddScene, layer);
    REQUIRE(HasSurfaces(stored));
    EditorLevel editor(layer);
    REQUIRE(OpenScene(editor, stored));
    REQUIRE(ArriveAll(editor));
    CHECK(editor.IsUntouched());
    CHECK(SameBytes(editor.Exported(), stored));

    // 일부만 다시 지은 레벨도 처음부터 지은 것과 같은 표면을 저장한다.
    REQUIRE(editor.MoveTo(editor.first, MovedTo));
    REQUIRE(SettleTiles(editor.fixture));
    CHECK(editor.Navigation().TileRebuildCount() > 0u);
    CHECK(HasSurfaces(editor.Exported()));
    CHECK(editor.MatchesRebuild());
}

// 표면 없는 저장본은 그대로 열리고 저장되지만, 전체 짓기까지 낡은 것으로 보인다.
TEST(NavLevelDataSurface_LevelWithoutThemIsOutdated) {
    const Array<uint8> stored = SavedLevel(&AddScene);
    REQUIRE(!stored.IsEmpty());
    REQUIRE(!HasSurfaces(stored));
    EditorLevel editor{StringView(ModifiersOnlyLayer)};
    REQUIRE(OpenScene(editor, stored));
    REQUIRE(ArriveAll(editor));
    CHECK(editor.Navigation().BuildCount() == 0u);
    CHECK(editor.Navigation().BuildStatus().storedOutdated);
    CHECK(SameBytes(editor.Exported(), stored));

    REQUIRE(editor.Navigation().RequestBuild());
    REQUIRE(FinishEditorBuild(editor.Navigation()));
    CHECK(!editor.Navigation().BuildStatus().storedOutdated);
    CHECK(HasSurfaces(editor.Exported()));
}

// strictlyStatic 맵은 표면을 저장하지 않는다. 쥔 표면은 남아 되돌리면 짓지 않고 저장한다.
TEST(NavLevelDataSurface_StrictlyStaticMapLeavesThemOut) {
    EditorLevel editor{StringView(ModifiersOnlyLayer)};
    REQUIRE(editor.ready);
    REQUIRE(editor.Open({}, &AddScene));
    REQUIRE(editor.Arrive(editor.first) && editor.Arrive(editor.second));
    REQUIRE(editor.Navigation().Rebuild());
    const Array<uint8> first = editor.Exported();
    REQUIRE(HasSurfaces(first));

    // 편집 World의 설정은 주 Level의 것이다.
    World& world = *editor.fixture.world;
    const ObjectHandle settings = world.LevelWorldSettings(editor.level);
    MapChoice choice;
    choice.strictlyStatic = true;
    REQUIRE(WriteChoice(world, settings, choice));
    const Array<uint8> without = editor.Exported();
    CHECK(!without.IsEmpty());
    CHECK(!HasSurfaces(without));
    CHECK(!editor.Navigation().BuildStatus().storedOutdated);

    REQUIRE(WriteChoice(world, settings, MapChoice{}));
    CHECK(SameBytes(editor.Exported(), first));
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks::test::nav_level_data_surface_tests_file
