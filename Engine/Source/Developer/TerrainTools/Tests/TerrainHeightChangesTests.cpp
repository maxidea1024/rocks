// 병합이 바꾼 바닥 모으기 시험이다(Docs/Design/Terrain 6.7절): 사각형 합치기, 종류마다 견주기,
// 제자리로 돌아온 component 빼기, 칸 전체, 여러 지형, 이동과 비우기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/World/TerrainHeightChanges.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_height_changes_file {

using Part = TerrainHeightChanges::Part;

namespace {

constexpr int32 ChangesQuads = 63;
constexpr Guid ChangesFirst{0x6368616e676573ull, 1};
constexpr Guid ChangesSecond{0x6368616e676573ull, 2};

ContentHash ChangesHash(uint8 value) noexcept {
    return ContentHasher::Hash(Span<const uint8>(&value, 1));
}

bool ChangesIs(const TerrainHeightsArea& area, IntVec2 min, IntVec2 max) noexcept {
    return area.min == min && area.max == max;
}

} // namespace

TEST(TerrainHeightChanges_UnitesAreas) {
    TerrainHeightChanges changes;
    CHECK(changes.IsEmpty());
    REQUIRE(changes.Add(ChangesFirst, IntVec2(0, 0), Part::Heights, {IntVec2(5, 9), IntVec2(7, 9)},
                        ChangesHash(1), ChangesHash(2)));
    REQUIRE(changes.Add(ChangesFirst, IntVec2(0, 0), Part::Heights, {IntVec2(6, 2), IntVec2(8, 3)},
                        ChangesHash(2), ChangesHash(3)));
    REQUIRE(changes.Add(ChangesFirst, IntVec2(-1, 0), Part::Holes, {IntVec2(-9, 4), IntVec2(-8, 5)},
                        ChangesHash(1), ChangesHash(2)));
    CHECK(!changes.IsEmpty());
    REQUIRE(changes.TerrainCount() == 1);
    CHECK(changes.TerrainAt(0) == ChangesFirst);
    Array<TerrainHeightsArea> areas(TerrainAllocator());
    REQUIRE(changes.AppendAreas(0, areas));
    REQUIRE(areas.Size() == 2);
    CHECK(ChangesIs(areas[0], IntVec2(5, 2), IntVec2(8, 9)));
    CHECK(ChangesIs(areas[1], IntVec2(-9, 4), IntVec2(-8, 5)));
}

// 높이가 제자리로 돌아와도 구멍이 바뀌었으면 구멍의 사각형만 남는다.
TEST(TerrainHeightChanges_DropsRestored) {
    TerrainHeightChanges changes;
    const TerrainHeightsArea heights{IntVec2(1, 1), IntVec2(30, 30)};
    const TerrainHeightsArea holes{IntVec2(4, 5), IntVec2(6, 7)};
    REQUIRE(changes.Add(ChangesFirst, IntVec2(0, 0), Part::Heights, heights, ChangesHash(1),
                        ChangesHash(2)));
    REQUIRE(changes.Add(ChangesFirst, IntVec2(0, 0), Part::Heights, heights, ChangesHash(2),
                        ChangesHash(1)));
    Array<TerrainHeightsArea> areas(TerrainAllocator());
    REQUIRE(changes.AppendAreas(0, areas));
    CHECK(areas.IsEmpty());

    REQUIRE(changes.Add(ChangesFirst, IntVec2(0, 0), Part::Holes, holes, ChangesHash(1),
                        ChangesHash(2)));
    REQUIRE(changes.AppendAreas(0, areas));
    REQUIRE(areas.Size() == 1);
    CHECK(ChangesIs(areas[0], holes.min, holes.max));

    // 다시 바뀌면 처음 값과 견준다.
    REQUIRE(changes.Add(ChangesFirst, IntVec2(0, 0), Part::Heights, heights, ChangesHash(1),
                        ChangesHash(3)));
    areas.Clear();
    REQUIRE(changes.AppendAreas(0, areas));
    REQUIRE(areas.Size() == 1);
    CHECK(ChangesIs(areas[0], heights.min, heights.max));
}

TEST(TerrainHeightChanges_WholeComponents) {
    TerrainHeightChanges changes;
    REQUIRE(changes.AddComponent(ChangesFirst, IntVec2(-1, 2), ChangesQuads));
    // 칸 전체로 적은 뒤의 값은 견주지 않는다.
    REQUIRE(changes.Add(ChangesFirst, IntVec2(-1, 2), Part::Heights,
                        {IntVec2(-5, 130), IntVec2(-4, 131)}, ChangesHash(1), ChangesHash(1)));
    REQUIRE(changes.AddComponent(ChangesSecond, IntVec2(0, 0), ChangesQuads));
    REQUIRE(changes.TerrainCount() == 2);
    CHECK(changes.TerrainAt(1) == ChangesSecond);
    Array<TerrainHeightsArea> areas(TerrainAllocator());
    REQUIRE(changes.AppendAreas(0, areas));
    REQUIRE(areas.Size() == 1);
    CHECK(ChangesIs(areas[0], IntVec2(-63, 126), IntVec2(0, 189)));
}

TEST(TerrainHeightChanges_MovesAndClears) {
    TerrainHeightChanges changes;
    REQUIRE(changes.AddComponent(ChangesFirst, IntVec2(0, 0), ChangesQuads));
    TerrainHeightChanges taken(Move(changes));
    CHECK(changes.IsEmpty());
    CHECK(taken.TerrainCount() == 1);
    REQUIRE(changes.AddComponent(ChangesSecond, IntVec2(1, 0), ChangesQuads));
    CHECK(changes.TerrainCount() == 1);
    CHECK(changes.TerrainAt(0) == ChangesSecond);
    taken.Clear();
    CHECK(taken.IsEmpty());
}

} // namespace rocks::test::terrain_height_changes_file

#endif // ROCKS_WITH_EDITOR_DATA
