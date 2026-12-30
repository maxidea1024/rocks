// 지형을 region마다의 파일로 나누는 사각형과 이름의 시험이다(Docs/Design/Terrain 9.8.6절 TN12b4 —
// 에디터 데이터 빌드): 격자에 맞지 않는 시작, 겹침과 빈틈, 거부, 이름, 지형 전체를 읽은 것과 같은
// 값.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <TerrainTools/World/TerrainExportTiles.h>
#include <TerrainTools/World/TerrainHeightExport.h>
#include <TerrainTools/World/TerrainImageReader.h>
#include <TerrainTools/World/TerrainWeightExport.h>
#include <TestSupport/Test.h>

#include "TerrainSculptWorldTestSupport.h"

namespace rocks::test::terrain_sculpt_world::export_tiles_tests_file {

namespace {

constexpr int32 TilesQuads = 7;

// component 칸 first–last를 덮는 정점 사각형이다.
IntRect TilesExtent(IntVec2 first, IntVec2 last) noexcept {
    return IntRect(IntVec2(first.x * TilesQuads, first.y * TilesQuads),
                   IntVec2((last.x + 1) * TilesQuads + 1, (last.y + 1) * TilesQuads + 1));
}

// tiles가 extent의 정점을 한 번씩 덮는지다.
bool TilesCoverOnce(Span<const TerrainExportTile> tiles, const IntRect& extent) noexcept {
    for (int32 y = extent.min.y; y < extent.max.y; ++y) {
        for (int32 x = extent.min.x; x < extent.max.x; ++x) {
            usize count = 0;
            for (const TerrainExportTile& tile : tiles) {
                const IntRect& held = tile.vertices;
                count += x >= held.min.x && x < held.max.x && y >= held.min.y && y < held.max.y
                             ? 1u
                             : 0u;
            }

            if (count != 1) {
                return false;
            }
        }
    }

    return true;
}

// part가 whole의 vertices 자리와 같은지다. whole의 첫 값은 extent.min이다.
template <class TSample>
bool TilesMatch(const TerrainSampleImage<TSample>& part, const IntRect& vertices,
                const TerrainSampleImage<TSample>& whole, const IntRect& extent) noexcept {
    if (!part.IsValid() || part.size.width != vertices.max.x - vertices.min.x ||
        part.size.height != vertices.max.y - vertices.min.y) {
        return false;
    }

    for (int32 y = 0; y < part.size.height; ++y) {
        for (int32 x = 0; x < part.size.width; ++x) {
            const int32 wholeAt = (vertices.min.y - extent.min.y + y) * whole.size.width +
                                  vertices.min.x - extent.min.x + x;
            if (part.values[static_cast<usize>(y * part.size.width + x)] !=
                whole.values[static_cast<usize>(wholeAt)]) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

TEST(Terrain_ExportTilesSplit) {
    Array<TerrainExportTile> tiles(TerrainAllocator());
    // 시작이 격자에 맞지 않는다. x의 칸은 -1(component -1), 0(0, 1), 1(2, 3), 2(4)다.
    const IntRect extent = TilesExtent(IntVec2(-1, 2), IntVec2(4, 4));
    REQUIRE(TerrainExportTiles::Split(extent, TerrainRegionGrid{2}, TilesQuads, tiles));
    REQUIRE(tiles.Size() == 8);
    for (usize index = 0; index < tiles.Size(); ++index) {
        CHECK(tiles[index].position ==
              IntVec2(static_cast<int32>(index % 4), static_cast<int32>(index / 4)));
    }

    CHECK(TilesCoverOnce(tiles.View(), extent));
    // 이웃과 함께 갖는 줄은 이웃에만 있고, 끝의 타일은 마지막 줄까지 갖는다.
    CHECK(tiles[0].vertices == IntRect(IntVec2(-7, 14), IntVec2(0, 28)));
    CHECK(tiles[1].vertices == IntRect(IntVec2(0, 14), IntVec2(14, 28)));
    CHECK(tiles[7].vertices == IntRect(IntVec2(28, 28), IntVec2(36, 36)));

    // region이 없으면 전체가 하나다. 격자가 지형보다 커도 하나다.
    for (const int32 size : {0, 64}) {
        const IntRect whole = TilesExtent(IntVec2(0, 0), IntVec2(2, 1));
        REQUIRE(TerrainExportTiles::Split(whole, TerrainRegionGrid{size}, TilesQuads, tiles));
        REQUIRE(tiles.Size() == 1);
        CHECK(tiles[0].position == IntVec2() && tiles[0].vertices == whole);
    }

    const auto refused = [&](const IntRect& vertices, int32 grid, int32 quads) noexcept {
        const auto split =
            TerrainExportTiles::Split(vertices, TerrainRegionGrid{grid}, quads, tiles);
        return !split && split.Error() == ErrorCode::InvalidArgument && tiles.IsEmpty();
    };
    CHECK(refused(IntRect(), 2, TilesQuads));
    CHECK(refused(extent, -1, TilesQuads));
    CHECK(refused(extent, TerrainRegionGrid::MaxSize + 1, TilesQuads));
    CHECK(refused(extent, 2, 0));
    CHECK(refused(IntRect(IntVec2(1, 0), IntVec2(15, 8)), 2, TilesQuads));
    CHECK(refused(IntRect(IntVec2(0, 0), IntVec2(14, 8)), 2, TilesQuads));
    CHECK(refused(IntRect(IntVec2(0, 0), IntVec2(1, 8)), 2, TilesQuads));
}

TEST(Terrain_ExportTilesNames) {
    String path(TerrainAllocator());
    REQUIRE(TerrainExportTiles::MakePath("D:/My.Maps/Alps.png", IntVec2(2, 13), path));
    CHECK(path.View() == "D:/My.Maps/Alps_x2_y13.png");
    REQUIRE(TerrainExportTiles::MakePath("D:/My.Maps/Alps", IntVec2(0, 0), path));
    CHECK(path.View() == "D:/My.Maps/Alps_x0_y0");
    REQUIRE(TerrainExportTiles::MakePattern("D:/My.Maps/Alps.png", path));
    CHECK(path.View() == "D:/My.Maps/Alps_x<x>_y<y>.png");

    struct Case {
        StringView file;
        StringView base;
    };

    const Case cases[] = {{"D:/Maps/Alps_x2_y13.png", "D:/Maps/Alps.png"},
                          {"Alps_x0_y0", "Alps"},
                          {"Alps_x1_y1_x2_y2.r16", "Alps_x1_y1.r16"},
                          // 타일의 이름이 아니다.
                          {"Alps.png", "Alps.png"},
                          {"Alps_x2_y.png", "Alps_x2_y.png"},
                          {"Alps_y2_x2.png", "Alps_y2_x2.png"},
                          {"Alps_x2y2.png", "Alps_x2y2.png"},
                          {"D:/Maps_x0_y0/Alps.png", "D:/Maps_x0_y0/Alps.png"},
                          {"D:/Maps/_x0_y0.png", "D:/Maps/_x0_y0.png"},
                          // 나눌 수 없는 경로는 그대로다. POSIX에서는 '\\'도 이름 글자라 나뉜다.
                          {"\\\\?\\D:\\Alps_x0_y0.png", ROCKS_PLATFORM_WINDOWS
                                                            ? "\\\\?\\D:\\Alps_x0_y0.png"
                                                            : "\\\\?\\D:\\Alps.png"},
                          {"", ""}};
    for (const Case& one : cases) {
        REQUIRE(TerrainExportTiles::RemovePosition(one.file, path));
        CHECK(path.View() == one.base);
    }
}

// 나눠 읽은 값은 지형 전체를 읽은 것과 같다. component가 하나도 없는 타일과, 가장 가까운
// component가 다른 타일에 있는 빈 칸도 그렇다.
TEST(Terrain_ExportTilesMatchWhole) {
    SculptScene scene(5, 4, true, true);
    REQUIRE(scene.ready && scene.PaintRock(scene.base, 12));
    for (const IntVec2 key : {IntVec2(2, 0), IntVec2(3, 0), IntVec2(2, 1), IntVec2(3, 1),
                              IntVec2(1, 2), IntVec2(4, 3)}) {
        REQUIRE(scene.RemoveComponent(key));
    }

    World& world = scene.GetWorld();
    REQUIRE(PartsMerge(world, scene.guid));
    for (const Guid* layer :
         {static_cast<const Guid*>(&scene.base), static_cast<const Guid*>(nullptr)}) {
        TerrainHeightImage heights;
        TerrainWeightImage weights;
        REQUIRE(layer != nullptr ? ReadTerrainLayerHeights(world, scene.guid, *layer, heights)
                                 : ReadTerrainMergedHeights(world, scene.guid, heights));
        REQUIRE(layer != nullptr
                    ? ReadTerrainLayerWeights(world, scene.guid, *layer, OpsRock, weights)
                    : ReadTerrainMergedWeights(world, scene.guid, OpsRock, weights));
        auto reader = TerrainImageReader::Open(world, scene.guid, layer);
        REQUIRE(reader);
        const IntRect extent = reader.Value().Extent();
        CHECK(extent == TilesExtent(IntVec2(0, 0), IntVec2(4, 3)));
        for (const int32 grid : {1, 2, 3}) {
            Array<TerrainExportTile> tiles(TerrainAllocator());
            REQUIRE(TerrainExportTiles::Split(extent, TerrainRegionGrid{grid}, TilesQuads, tiles));
            for (const TerrainExportTile& tile : tiles) {
                TerrainHeightImage height;
                TerrainWeightImage weight;
                REQUIRE(reader.Value().ReadHeights(tile.vertices, height));
                REQUIRE(reader.Value().ReadWeights(OpsRock, tile.vertices, weight));
                CHECK(TilesMatch(height, tile.vertices, heights, extent));
                CHECK(TilesMatch(weight, tile.vertices, weights, extent));
            }
        }

        // component의 경계에 맞지 않는 사각형도 된다.
        const IntRect inner(IntVec2(10, 3), IntVec2(33, 26));
        TerrainHeightImage part;
        REQUIRE(reader.Value().ReadHeights(inner, part));
        CHECK(TilesMatch(part, inner, heights, extent));

        for (const IntRect& wrong : {IntRect(), IntRect(IntVec2(-1, 0), IntVec2(5, 5)),
                                     IntRect(IntVec2(0, 0), IntVec2(extent.max.x + 1, 5))}) {
            const auto read = reader.Value().ReadHeights(wrong, part);
            CHECK(!read && read.Error() == ErrorCode::InvalidArgument && part.values.IsEmpty());
        }
    }

    CHECK(scene.logs.ToolErrors() == 0);
}

} // namespace rocks::test::terrain_sculpt_world::export_tiles_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
