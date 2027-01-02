// 레벨 navigation 데이터의 셀 나누기 시험이다(Docs/Design/Navigation 8.3·8.10절 NV9a): 종류 셋의
// 왕복, 종류에 맞지 않는 내용과 어긋난 좌표 목록 거부, 모든 byte 변이, tile마다 묶음 하나(칸 경계의
// 중심·음수 칸·폭과 원점이 다른 agent·tile보다 작은 칸), 상자 식, 셀 데이터를 모두 붙인 navmesh의
// 경로, 잘못된 입력.
#include <Navigation/NavLevelDataSplit.h>
#include "NavTestGeometry.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SystemAllocator.h>
#include <Navigation/NavAgentSettings.h>
#include <Navigation/NavMeshGenerationSettings.h>
#include <Navigation/NavMeshTileBytes.h>
#include <TestSupport/NFailAllocator.h>
#include <string.h>

namespace rocks::test::nav_level_data_split_tests_file {

using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;
using nav_test_geometry::PathQuery;
using nav_test_geometry::Succeeded;

namespace {

// 셀 고르기 상자의 여유(cm)다.
constexpr double PlacementMargin = 1.0;
constexpr double WideChunk = 3000.0;
// tile 폭(988 cm)보다 작은 칸이다.
constexpr double NarrowChunk = 400.0;
// 머리말에서 종류 칸의 자리(byte)다: magic, 형식 판, Detour 판, 배치 표지 다음이다.
constexpr usize KindOffset = 16;
constexpr usize AgentCountOffset = 20;
constexpr usize VersionOffset = 4;
constexpr uint32 FirstVersion = 1;
// 이름이 빈 첫 agent에서 좌표 목록 수의 자리다: 머리말 24, 이름 길이 4, 지문 32, 원점 24, 폭과
// 높이 12, 표면 표시 4, 상자 수 4 byte 다음이다(상자가 없는 데이터).
constexpr usize StreamedCountOffset = 104;
constexpr uint32 UnknownKind = 3;
constexpr uint8 MutationMask = 0xa5;

const Box<double> LevelBounds[] = {Bounds(-2500.0, -2500.0, -200.0, 2500.0, 2500.0, 600.0),
                                   Bounds(2000.0, -1000.0, -200.0, 4500.0, 1500.0, 600.0)};
const Box<double> ShiftedBounds[] = {Bounds(-1700.0, -900.0, -200.0, 3300.0, 2100.0, 600.0)};

NavGeometry LevelGeometry() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, -2500.0, -2500.0, 4500.0, 2500.0, 0.0);
    (void)nav_test_geometry::AddBox(geometry, 0.0, 0.0, 300.0, 0.0, 200.0);
    return geometry;
}

// 지원 agent 둘의 데이터다. 둘째는 tile 폭과 원점이 다르다.
Result<Array<uint8>> WriteTwoAgents() noexcept {
    NavMeshGenerationSettings finer;
    finer.cellSize = 10.0f;
    Result<NavMesh> first = NavMeshBuilder::Build(LevelGeometry(), LevelBounds, NavAgentSettings{},
                                                  NavMeshGenerationSettings{}, NavAreaTable());
    Result<NavMesh> second = NavMeshBuilder::Build(LevelGeometry(), ShiftedBounds,
                                                   NavAgentSettings{}, finer, NavAreaTable());
    if (!first || !second) {
        return Result<Array<uint8>>::Failure(ErrorCode::NotReady);
    }

    nav_test_geometry::AreaNames names;
    NavLevelDataWriter writer;
    if (Result<void> added =
            writer.AddAgent(first.Value(), StringView("Small"), LevelBounds, &names.pool);
        !added) {
        return Result<Array<uint8>>::Failure(added.Error());
    }

    if (Result<void> added =
            writer.AddAgent(second.Value(), StringView("Fine"), ShiftedBounds, &names.pool);
        !added) {
        return Result<Array<uint8>>::Failure(added.Error());
    }

    return writer.Finish();
}

// 이름이 빈 agent 하나의 데이터다. bounds로 짓고 written 상자의 tile만 쓴다.
Result<Array<uint8>> WriteOneAgent(const NavGeometry& geometry, Span<const Box<double>> bounds,
                                   Span<const Box<double>> written) noexcept {
    Result<NavMesh> built = NavMeshBuilder::Build(geometry, bounds, NavAgentSettings{},
                                                  NavMeshGenerationSettings{}, NavAreaTable());
    if (!built) {
        return Result<Array<uint8>>::Failure(built.Error());
    }

    nav_test_geometry::AreaNames names;
    NavLevelDataWriter writer;
    if (Result<void> added = writer.AddAgent(built.Value(), StringView(), written, &names.pool);
        !added) {
        return Result<Array<uint8>>::Failure(added.Error());
    }

    return writer.Finish();
}

// 원점 둘레 tile 넷의 작은 데이터다.
Result<Array<uint8>> WriteSmall() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, -400.0, -400.0, 400.0, 400.0, 0.0);
    const Box<double> bounds[] = {Bounds(-400.0, -400.0, -100.0, 400.0, 400.0, 100.0)};
    return WriteOneAgent(geometry, bounds, bounds);
}

bool FailsWith(Span<const uint8> bytes, ErrorCode error) noexcept {
    Result<NavLevelData> data = NavLevelData::Open(bytes);
    return !data && data.Error() == error;
}

bool SameSpan(Span<const uint8> a, Span<const uint8> b) noexcept {
    return a.Size() == b.Size() && (a.IsEmpty() || memcmp(a.Data(), b.Data(), a.Size()) == 0);
}

Result<Array<uint8>> CellOf(const NavLevelData& whole, const NavTileChunk& chunk) noexcept {
    const NavTileChunk* const placed[] = {&chunk};
    return WriteNavCellData(whole, placed);
}

// tile 중심이다(cm).
Vec2d CenterOf(const NavLevelAgent& agent, NavTileCoord coord) noexcept {
    const double width = static_cast<double>(agent.tileWidth);
    return Vec2d(agent.origin.x - (static_cast<double>(coord.x) + 0.5) * width,
                 agent.origin.y - (static_cast<double>(coord.y) + 0.5) * width);
}

bool Covers(const Box<double>& box, const Vec2d& point) noexcept {
    return point.x >= box.min.x && point.x <= box.max.x && point.y >= box.min.y &&
           point.y <= box.max.y;
}

// 모든 tile이 묶음 하나에만 들고, 상자가 규칙에 맞는지다.
void CheckChunks(const NavLevelData& whole, Span<const NavTileChunk> chunks,
                 double chunkSize) noexcept {
    usize total = 0;
    for (const NavLevelAgent& agent : whole.Agents()) {
        total += agent.tiles.Size();
    }

    usize seen = 0;
    for (usize i = 0; i < chunks.Size(); ++i) {
        const NavTileChunk& chunk = chunks[i];
        CHECK(!chunk.tiles.IsEmpty());
        // 칸 원점은 chunkSize의 정수배이고 상자는 그 칸을 1 cm 줄인 것이다.
        const double minX = chunk.placement.min.x - PlacementMargin;
        const double minY = chunk.placement.min.y - PlacementMargin;
        CHECK(math::Floor(minX / chunkSize) * chunkSize == minX);
        CHECK(math::Floor(minY / chunkSize) * chunkSize == minY);
        CHECK(chunk.placement.max.x == minX + chunkSize - PlacementMargin);
        CHECK(chunk.placement.max.y == minY + chunkSize - PlacementMargin);
        CHECK(chunk.placement.min.z == chunk.content.min.z - PlacementMargin);
        CHECK(chunk.placement.max.z == chunk.content.max.z + PlacementMargin);
        if (i > 0) {
            const Vec3d before = chunks[i - 1].placement.min;
            CHECK((before.y < chunk.placement.min.y ||
                   (before.y == chunk.placement.min.y && before.x < chunk.placement.min.x)));
        }

        for (usize k = 0; k < chunk.tiles.Size(); ++k) {
            const NavChunkTile at = chunk.tiles[k];
            REQUIRE(at.agent < whole.Agents().Size());
            const NavLevelAgent& agent = whole.Agents()[at.agent];
            REQUIRE(at.tile < agent.tiles.Size());
            const Vec2d center = CenterOf(agent, agent.tiles[at.tile].coord);
            const double half = static_cast<double>(agent.tileWidth) * 0.5;
            CHECK(math::Floor(center.x / chunkSize) * chunkSize == minX);
            CHECK(math::Floor(center.y / chunkSize) * chunkSize == minY);
            CHECK(Covers(chunk.content, Vec2d(center.x - half, center.y - half)));
            CHECK(Covers(chunk.content, Vec2d(center.x + half, center.y + half)));
            if (k > 0) {
                const NavChunkTile last = chunk.tiles[k - 1];
                CHECK((last.agent < at.agent || (last.agent == at.agent && last.tile < at.tile)));
            }
        }

        seen += chunk.tiles.Size();
    }

    // 묶음 안은 엄격한 증가 순서이고 칸이 서로 다르므로, 수가 같으면 정확히 한 번씩이다.
    CHECK(seen == total);
}

} // namespace

TEST(NavLevelDataSplit_EveryTileGoesToOneChunk) {
    Result<Array<uint8>> bytes = WriteTwoAgents();
    REQUIRE(bytes);
    Result<NavLevelData> whole = NavLevelData::Open(bytes.Value().View());
    REQUIRE(whole);
    CHECK(whole.Value().Kind() == NavLevelDataKind::Whole);
    REQUIRE(whole.Value().Agents().Size() == 2u);
    CHECK(whole.Value().Agents()[0].tileWidth != whole.Value().Agents()[1].tileWidth);
    CHECK(!(whole.Value().Agents()[0].origin == whole.Value().Agents()[1].origin));

    Array<NavTileChunk> chunks(NavigationAllocator());
    for (const double size : {WideChunk, NarrowChunk, 102400.0}) {
        REQUIRE(BuildNavTileChunks(whole.Value(), size, chunks));
        CHECK(!chunks.IsEmpty());
        CheckChunks(whole.Value(), chunks.View(), size);
    }

    // 원점을 사이에 둔 맵이라 큰 칸에서도 음수 칸과 양수 칸 넷으로 나뉜다.
    CHECK(chunks.Size() == 4u);

    // 두 agent의 tile이 같은 칸에 함께 든다.
    bool shared = false;
    for (const NavTileChunk& chunk : chunks) {
        shared = shared || chunk.tiles[0].agent != chunk.tiles[chunk.tiles.Size() - 1].agent;
    }

    CHECK(shared);
}

// 내용 상자는 tile의 World 자리다. 원점 (988, 0, 200), 폭 988 cm이고 tile은 x -4..3, y -3..2다
// (Recast 축은 World XY의 반대쪽이다). X가 비대칭이라 축·부호·원점이 틀리면 어긋난다.
TEST(NavLevelDataSplit_ContentIsInWorldSpace) {
    Result<Array<uint8>> bytes = WriteOneAgent(LevelGeometry(), LevelBounds, LevelBounds);
    REQUIRE(bytes);
    Result<NavLevelData> whole = NavLevelData::Open(bytes.Value().View());
    REQUIRE(whole);
    Array<NavTileChunk> chunks(NavigationAllocator());
    REQUIRE(BuildNavTileChunks(whole.Value(), WideChunk, chunks));
    Box<double> all = Box<double>::Empty();
    for (const NavTileChunk& chunk : chunks) {
        all = all.Union(chunk.content);
    }

    CHECK(all.min == Vec3d(-2964.0, -2964.0, -200.0));
    CHECK(all.max.x == 4940.0);
    CHECK(all.max.y == 2964.0);
    CHECK(all.max.z >= 600.0);
}

TEST(NavLevelDataSplit_AllocationFailureLeavesNoChunks) {
    Result<Array<uint8>> bytes = WriteSmall();
    REQUIRE(bytes);
    Result<NavLevelData> whole = NavLevelData::Open(bytes.Value().View());
    REQUIRE(whole);
    SystemAllocator system;
    test::NFailAllocator failing(system);
    failing.FailFromAttempt(1);
    Array<NavTileChunk> chunks(failing);
    Result<void> built = BuildNavTileChunks(whole.Value(), WideChunk, chunks);
    CHECK(!built && built.Error() == ErrorCode::OutOfMemory);
    CHECK(chunks.IsEmpty());
}

TEST(NavLevelDataSplit_CenterOnBorderGoesToUpperChunk) {
    Result<Array<uint8>> bytes = WriteSmall();
    REQUIRE(bytes);
    Result<NavLevelData> whole = NavLevelData::Open(bytes.Value().View());
    REQUIRE(whole);
    const NavLevelAgent& agent = whole.Value().Agents()[0];
    REQUIRE(!agent.tiles.IsEmpty());
    // 칸 한 변을 첫 tile 중심의 X와 같게 하면 중심이 칸 경계에 정확히 놓인다.
    const Vec2d center = CenterOf(agent, agent.tiles[0].coord);
    const double size = math::Abs(center.x);
    REQUIRE(size >= NavMinTileChunkSize);
    Array<NavTileChunk> chunks(NavigationAllocator());
    REQUIRE(BuildNavTileChunks(whole.Value(), size, chunks));
    CheckChunks(whole.Value(), chunks.View(), size);
    bool found = false;
    for (const NavTileChunk& chunk : chunks) {
        for (const NavChunkTile& at : chunk.tiles) {
            if (at.tile == 0) {
                // 아래 경계는 칸에 들고 위 경계는 다음 칸이다.
                CHECK(chunk.placement.min.x == center.x + PlacementMargin);
                found = true;
            }
        }
    }

    CHECK(found);
}

TEST(NavLevelDataSplit_MainAndCellsHoldTheWhole) {
    Result<Array<uint8>> bytes = WriteTwoAgents();
    REQUIRE(bytes);
    Result<NavLevelData> opened = NavLevelData::Open(bytes.Value().View());
    REQUIRE(opened);
    const NavLevelData& whole = opened.Value();
    Array<NavTileChunk> chunks(NavigationAllocator());
    REQUIRE(BuildNavTileChunks(whole, WideChunk, chunks));
    REQUIRE(chunks.Size() > 1u);

    Result<Array<uint8>> mainBytes = WriteNavMainData(whole);
    Result<Array<uint8>> again = WriteNavMainData(whole);
    REQUIRE(mainBytes);
    REQUIRE(again);
    CHECK(SameSpan(mainBytes.Value().View(), again.Value().View()));
    Result<NavLevelData> main = NavLevelData::Open(mainBytes.Value().View());
    REQUIRE(main);
    CHECK(main.Value().Kind() == NavLevelDataKind::Main);
    REQUIRE(main.Value().Agents().Size() == whole.Agents().Size());
    for (usize k = 0; k < whole.Agents().Size(); ++k) {
        const NavLevelAgent& a = whole.Agents()[k];
        const NavLevelAgent& b = main.Value().Agents()[k];
        CHECK(a.name == b.name);
        CHECK(a.fingerprint == b.fingerprint);
        CHECK(a.origin == b.origin);
        CHECK(a.tileWidth == b.tileWidth);
        CHECK(a.minHeight == b.minHeight);
        CHECK(a.maxHeight == b.maxHeight);
        CHECK(a.boxes.Size() == b.boxes.Size());
        CHECK(b.tiles.IsEmpty());
        REQUIRE(b.streamed.Size() == a.tiles.Size());
        for (usize i = 0; i < a.tiles.Size(); ++i) {
            CHECK(b.streamed[i] == a.tiles[i].coord);
        }
    }

    // 셀 데이터를 모두 합치면 원본 tile이 정확히 한 번씩, 같은 byte로 나온다.
    Array<uint32> found(NavigationAllocator());
    REQUIRE(found.TryResize(whole.Agents()[0].tiles.Size() + whole.Agents()[1].tiles.Size()));
    for (uint32& count : found) {
        count = 0;
    }

    for (const NavTileChunk& chunk : chunks) {
        Result<Array<uint8>> cellBytes = CellOf(whole, chunk);
        REQUIRE(cellBytes);
        Result<NavLevelData> cell = NavLevelData::Open(cellBytes.Value().View());
        REQUIRE(cell);
        CHECK(cell.Value().Kind() == NavLevelDataKind::Cell);
        for (const NavLevelAgent& agent : cell.Value().Agents()) {
            const usize k = agent.name == whole.Agents()[0].name ? 0u : 1u;
            const NavLevelAgent& source = whole.Agents()[k];
            CHECK(agent.name == source.name);
            CHECK(agent.fingerprint == source.fingerprint);
            CHECK(agent.origin == source.origin);
            CHECK(agent.tileWidth == source.tileWidth);
            CHECK(agent.boxes.IsEmpty());
            CHECK(agent.streamed.IsEmpty());
            for (const NavLevelTile& tile : agent.tiles) {
                for (usize i = 0; i < source.tiles.Size(); ++i) {
                    if (source.tiles[i].coord == tile.coord) {
                        CHECK(SameSpan(source.tiles[i].bytes, tile.bytes));
                        ++found[(k == 0 ? 0u : whole.Agents()[0].tiles.Size()) + i];
                    }
                }
            }
        }
    }

    for (const uint32 count : found) {
        CHECK(count == 1u);
    }
}

TEST(NavLevelDataSplit_CellMergesChunksInAnyOrder) {
    Result<Array<uint8>> bytes = WriteTwoAgents();
    REQUIRE(bytes);
    Result<NavLevelData> whole = NavLevelData::Open(bytes.Value().View());
    REQUIRE(whole);
    Array<NavTileChunk> chunks(NavigationAllocator());
    REQUIRE(BuildNavTileChunks(whole.Value(), WideChunk, chunks));
    REQUIRE(chunks.Size() >= 3u);
    const NavTileChunk* const forward[] = {&chunks[0], &chunks[1], &chunks[2]};
    const NavTileChunk* const backward[] = {&chunks[2], &chunks[0], &chunks[1]};
    Result<Array<uint8>> a = WriteNavCellData(whole.Value(), forward);
    Result<Array<uint8>> b = WriteNavCellData(whole.Value(), backward);
    REQUIRE(a);
    REQUIRE(b);
    CHECK(SameSpan(a.Value().View(), b.Value().View()));
    CHECK(NavLevelData::Open(a.Value().View()));

    const NavTileChunk* const repeated[] = {&chunks[0], &chunks[1], &chunks[0]};
    Result<Array<uint8>> twice = WriteNavCellData(whole.Value(), repeated);
    CHECK((!twice && twice.Error() == ErrorCode::InvalidArgument));
}

TEST(NavLevelDataSplit_AttachedCellsKeepPaths) {
    // 주 데이터로 만든 navmesh에 셀 tile을 모두 붙이면 나누지 않은 것과 경로가 같다.
    Result<NavMesh> built = NavMeshBuilder::Build(LevelGeometry(), LevelBounds, NavAgentSettings{},
                                                  NavMeshGenerationSettings{}, NavAreaTable());
    REQUIRE(built);
    nav_test_geometry::AreaNames names;
    NavLevelDataWriter writer;
    REQUIRE(writer.AddAgent(built.Value(), StringView(), LevelBounds, &names.pool));
    Result<Array<uint8>> bytes = writer.Finish();
    REQUIRE(bytes);
    Result<NavLevelData> whole = NavLevelData::Open(bytes.Value().View());
    REQUIRE(whole);
    Result<Array<uint8>> mainBytes = WriteNavMainData(whole.Value());
    REQUIRE(mainBytes);
    Result<NavLevelData> main = NavLevelData::Open(mainBytes.Value().View());
    REQUIRE(main);
    Result<NavMesh> made = NavMeshBuilder::CreateForLevelData(
        main.Value().Agents()[0], NavAgentSettings{}, NavMeshGenerationSettings{}, NavAreaTable(),
        built.Value().TileCount());
    REQUIRE(made);
    Array<NavTileChunk> chunks(NavigationAllocator());
    REQUIRE(BuildNavTileChunks(whole.Value(), WideChunk, chunks));
    // 뒤에서부터 붙여 순서가 결과에 들지 않는 것도 본다.
    for (usize c = chunks.Size(); c > 0; --c) {
        Result<Array<uint8>> cellBytes = CellOf(whole.Value(), chunks[c - 1]);
        REQUIRE(cellBytes);
        Result<NavLevelData> cell = NavLevelData::Open(cellBytes.Value().View());
        REQUIRE(cell);
        const NavLevelAgent& agent = cell.Value().Agents()[0];
        REQUIRE(NavMeshBuilder::CheckLevelOrigin(made.Value(), agent));
        for (usize i = 0; i < agent.tiles.Size(); ++i) {
            Result<NavTileData> tile = NavMeshBuilder::LevelTile(made.Value(), agent, i);
            REQUIRE(tile);
            NavTileData tiles[] = {Move(tile.Value())};
            REQUIRE(NavMeshBuilder::CommitTiles(made.Value(), tiles));
        }
    }

    CHECK(made.Value().TileCount() == built.Value().TileCount());
    Array<uint8> left(NavigationAllocator());
    Array<uint8> right(NavigationAllocator());
    REQUIRE(navigation::AppendTileBytes(built.Value(), left));
    REQUIRE(navigation::AppendTileBytes(made.Value(), right));
    CHECK(SameSpan(left.View(), right.View()));
    const NavPathQuery query = PathQuery(Vec3d(-2000.0, -2000.0, 0.0), Vec3d(4000.0, 1000.0, 0.0));
    const NavPathResult a = built.Value().FindPath(query);
    const NavPathResult b = made.Value().FindPath(query);
    REQUIRE(Succeeded(a));
    REQUIRE(Succeeded(b));
    REQUIRE(a.path.points.Size() == b.path.points.Size());
    for (usize i = 0; i < a.path.points.Size(); ++i) {
        CHECK(a.path.points[i].location == b.path.points[i].location);
    }
}

TEST(NavLevelDataSplit_RefusesBadInput) {
    Result<Array<uint8>> bytes = WriteSmall();
    REQUIRE(bytes);
    Result<NavLevelData> whole = NavLevelData::Open(bytes.Value().View());
    REQUIRE(whole);
    Array<NavTileChunk> chunks(NavigationAllocator());
    REQUIRE(BuildNavTileChunks(whole.Value(), WideChunk, chunks));
    REQUIRE(!chunks.IsEmpty());
    Result<Array<uint8>> cellBytes = CellOf(whole.Value(), chunks[0]);
    Result<Array<uint8>> mainBytes = WriteNavMainData(whole.Value());
    REQUIRE(cellBytes);
    REQUIRE(mainBytes);

    const auto invalid = [](const auto& result) noexcept {
        return !result && result.Error() == ErrorCode::InvalidArgument;
    };
    // 이미 나눈 데이터는 다시 나누지 않는다.
    for (const Array<uint8>* split : {&cellBytes.Value(), &mainBytes.Value()}) {
        Result<NavLevelData> data = NavLevelData::Open(split->View());
        REQUIRE(data);
        Array<NavTileChunk> none(NavigationAllocator());
        CHECK(invalid(BuildNavTileChunks(data.Value(), WideChunk, none)));
        CHECK(invalid(WriteNavMainData(data.Value())));
        CHECK(invalid(CellOf(data.Value(), chunks[0])));
    }

    // 빈 데이터(기본 생성)는 묶음이 없고 주 데이터를 쓰지 못한다.
    const NavLevelData empty;
    Array<NavTileChunk> none(NavigationAllocator());
    CHECK(BuildNavTileChunks(empty, WideChunk, none));
    CHECK(none.IsEmpty());
    CHECK(invalid(WriteNavMainData(empty)));

    CHECK(invalid(WriteNavCellData(whole.Value(), Span<const NavTileChunk* const>())));
    const NavTileChunk* const null[] = {nullptr};
    CHECK(invalid(WriteNavCellData(whole.Value(), null)));
    CHECK(invalid(CellOf(whole.Value(), NavTileChunk())));
    NavTileChunk outside;
    REQUIRE(outside.tiles.TryPushBack(
        NavChunkTile{0, static_cast<uint32>(whole.Value().Agents()[0].tiles.Size())}));
    CHECK(invalid(CellOf(whole.Value(), outside)));
    outside.tiles[0] = NavChunkTile{1, 0};
    CHECK(invalid(CellOf(whole.Value(), outside)));

    // 실패하면 결과를 비운다.
    for (const double size : {0.0, -WideChunk, NavMinTileChunkSize - 1.0}) {
        REQUIRE(BuildNavTileChunks(whole.Value(), WideChunk, chunks));
        CHECK(invalid(BuildNavTileChunks(whole.Value(), size, chunks)));
        CHECK(chunks.IsEmpty());
    }
}

TEST(NavLevelDataSplit_KindRulesAreChecked) {
    Result<Array<uint8>> bytes = WriteTwoAgents();
    REQUIRE(bytes);
    Result<NavLevelData> whole = NavLevelData::Open(bytes.Value().View());
    REQUIRE(whole);
    Array<NavTileChunk> chunks(NavigationAllocator());
    REQUIRE(BuildNavTileChunks(whole.Value(), WideChunk, chunks));
    Result<Array<uint8>> cellBytes = CellOf(whole.Value(), chunks[0]);
    Result<Array<uint8>> mainBytes = WriteNavMainData(whole.Value());
    REQUIRE(cellBytes);
    REQUIRE(mainBytes);

    // 종류 칸만 바꾸면 내용이 종류에 맞지 않는다. 셀 데이터만은 Whole의 규칙(좌표 목록 없음)도
    // 지키므로 Whole로 바꿔도 열린다.
    const auto openAs = [](const Array<uint8>& source, uint32 kind) noexcept {
        Array<uint8> changed(NavigationAllocator());
        if (!changed.TryAppend(source.View())) {
            return ErrorCode::OutOfMemory;
        }

        memcpy(changed.Data() + KindOffset, &kind, sizeof(kind));
        Result<NavLevelData> data = NavLevelData::Open(changed.View());
        return data ? ErrorCode::None : data.Error();
    };
    const uint32 asWhole = static_cast<uint32>(NavLevelDataKind::Whole);
    const uint32 asMain = static_cast<uint32>(NavLevelDataKind::Main);
    const uint32 asCell = static_cast<uint32>(NavLevelDataKind::Cell);
    CHECK(openAs(bytes.Value(), asWhole) == ErrorCode::None);
    CHECK(openAs(bytes.Value(), asMain) == ErrorCode::CorruptData);
    CHECK(openAs(bytes.Value(), asCell) == ErrorCode::CorruptData);
    CHECK(openAs(mainBytes.Value(), asWhole) == ErrorCode::CorruptData);
    CHECK(openAs(mainBytes.Value(), asMain) == ErrorCode::None);
    CHECK(openAs(mainBytes.Value(), asCell) == ErrorCode::CorruptData);
    CHECK(openAs(cellBytes.Value(), asWhole) == ErrorCode::None);
    CHECK(openAs(cellBytes.Value(), asMain) == ErrorCode::CorruptData);
    CHECK(openAs(cellBytes.Value(), asCell) == ErrorCode::None);
    CHECK(openAs(bytes.Value(), UnknownKind) == ErrorCode::CorruptData);

    // agent가 없는 데이터는 Whole만 된다.
    Array<uint8> bare(NavigationAllocator());
    REQUIRE(bare.TryAppend(Span<const uint8>(bytes.Value().Data(), AgentCountOffset + 4)));
    const uint32 zero = 0;
    memcpy(bare.Data() + AgentCountOffset, &zero, sizeof(zero));
    CHECK(openAs(bare, asWhole) == ErrorCode::None);
    CHECK(openAs(bare, asMain) == ErrorCode::CorruptData);
    CHECK(openAs(bare, asCell) == ErrorCode::CorruptData);
}

// Cell 규칙을 하나씩 어긴다: tile 없는 agent, 좌표 목록이 있는 agent.
TEST(NavLevelDataSplit_CellAgentNeedsTilesAndNoList) {
    NavGeometry geometry;
    (void)AddFloor(geometry, -400.0, -400.0, 400.0, 400.0, 0.0);
    const Box<double> bounds[] = {Bounds(-400.0, -400.0, -100.0, 400.0, 400.0, 100.0)};
    Result<Array<uint8>> bare = WriteOneAgent(geometry, bounds, {});
    REQUIRE(bare);
    const uint32 asCell = static_cast<uint32>(NavLevelDataKind::Cell);
    CHECK(NavLevelData::Open(bare.Value().View()));
    memcpy(bare.Value().Data() + KindOffset, &asCell, sizeof(asCell));
    CHECK(FailsWith(bare.Value().View(), ErrorCode::CorruptData));

    Result<Array<uint8>> bytes = WriteSmall();
    REQUIRE(bytes);
    Result<NavLevelData> whole = NavLevelData::Open(bytes.Value().View());
    REQUIRE(whole);
    Array<NavTileChunk> chunks(NavigationAllocator());
    REQUIRE(BuildNavTileChunks(whole.Value(), WideChunk, chunks));
    Result<Array<uint8>> cell = CellOf(whole.Value(), chunks[0]);
    REQUIRE(cell);
    const Span<const uint8> good = cell.Value().View();
    CHECK(NavLevelData::Open(good));
    uint32 count = 1;
    memcpy(&count, good.Data() + StreamedCountOffset, sizeof(count));
    REQUIRE(count == 0u);
    count = 1;
    const int32 coord[2] = {0, 0};
    const usize after = StreamedCountOffset + sizeof(count);
    Array<uint8> listed(NavigationAllocator());
    REQUIRE(listed.TryAppend(good.Slice(0, StreamedCountOffset)));
    REQUIRE(
        listed.TryAppend(Span<const uint8>(reinterpret_cast<const uint8*>(&count), sizeof(count))));
    REQUIRE(
        listed.TryAppend(Span<const uint8>(reinterpret_cast<const uint8*>(coord), sizeof(coord))));
    REQUIRE(listed.TryAppend(good.Slice(after, good.Size() - after)));
    CHECK(FailsWith(listed.View(), ErrorCode::CorruptData));

    // 목록을 뺀 앞 판의 데이터는 다시 지어야 한다.
    memcpy(bytes.Value().Data() + VersionOffset, &FirstVersion, sizeof(FirstVersion));
    CHECK(FailsWith(bytes.Value().View(), ErrorCode::Unsupported));
}

TEST(NavLevelDataSplit_StreamedListMustAscend) {
    Result<Array<uint8>> bytes = WriteTwoAgents();
    REQUIRE(bytes);
    Result<NavLevelData> whole = NavLevelData::Open(bytes.Value().View());
    REQUIRE(whole);
    Result<Array<uint8>> main = WriteNavMainData(whole.Value());
    REQUIRE(main);
    // 마지막 agent의 목록은 끝의 tile 수(4 byte) 바로 앞에 있다.
    constexpr usize CoordBytes = 8;
    const Array<uint8>& good = main.Value();
    const usize last = good.Size() - sizeof(uint32) - CoordBytes;
    Array<uint8> bad(NavigationAllocator());
    REQUIRE(bad.TryAppend(good.View()));
    // 앞 좌표를 덮어 써 중복을 만든다.
    memcpy(bad.Data() + last, good.Data() + last - CoordBytes, CoordBytes);
    CHECK(FailsWith(bad.View(), ErrorCode::CorruptData));
    // 둘을 바꿔 순서를 어긴다.
    memcpy(bad.Data() + last - CoordBytes, good.Data() + last, CoordBytes);
    CHECK(FailsWith(bad.View(), ErrorCode::CorruptData));
}

TEST(NavLevelDataSplit_MutatedBytesNeverCrash) {
    Result<Array<uint8>> bytes = WriteSmall();
    REQUIRE(bytes);
    Result<NavLevelData> whole = NavLevelData::Open(bytes.Value().View());
    REQUIRE(whole);
    Array<NavTileChunk> chunks(NavigationAllocator());
    REQUIRE(BuildNavTileChunks(whole.Value(), WideChunk, chunks));
    Result<Array<uint8>> cellBytes = CellOf(whole.Value(), chunks[0]);
    Result<Array<uint8>> mainBytes = WriteNavMainData(whole.Value());
    REQUIRE(cellBytes);
    REQUIRE(mainBytes);
    for (Array<uint8>* data : {&bytes.Value(), &cellBytes.Value(), &mainBytes.Value()}) {
        Array<uint8> bad(NavigationAllocator());
        REQUIRE(bad.TryAppend(data->View()));
        for (usize i = 0; i < bad.Size(); ++i) {
            const uint8 good = bad[i];
            bad[i] = static_cast<uint8>(good ^ MutationMask);
            Result<NavLevelData> opened = NavLevelData::Open(bad.View());
            if (opened) {
                // 열린 데이터는 나누기에 넘겨도 안전하다(값이 이상하면 오류만 난다).
                Array<NavTileChunk> parts(NavigationAllocator());
                if (BuildNavTileChunks(opened.Value(), WideChunk, parts) && !parts.IsEmpty()) {
                    (void)CellOf(opened.Value(), parts[0]);
                    (void)WriteNavMainData(opened.Value());
                }
            } else {
                CHECK((opened.Error() == ErrorCode::CorruptData ||
                       opened.Error() == ErrorCode::Unsupported));
            }

            bad[i] = good;
        }

        for (usize size = 0; size < bad.Size(); ++size) {
            CHECK(!NavLevelData::Open(Span<const uint8>(bad.Data(), size)));
        }
    }
}

} // namespace rocks::test::nav_level_data_split_tests_file
