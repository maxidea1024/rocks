// edit layer 높이 격자 시험이다(Docs/Design/Terrain 8.9.2절 — 에디터 데이터 빌드): 정점 사각형으로
// 여는 묶음, component 경계의 쓰기, 빈 칸 채우기, 합성 읽기와 쓰기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <TerrainTools/Edit/TerrainMissingHeights.h>
#include <TerrainTools/Sculpt/TerrainLayerHeights.h>
#include <TestSupport/Test.h>

#include "TerrainSculptWorldTestSupport.h"

namespace rocks::test::terrain_sculpt_world::layer_heights_tests_file {

namespace {

constexpr uint16 GridNeutral = TerrainHeightCodec::DefaultHeight;

TerrainVertexRect GridInclusive(const IntRect& rect) noexcept {
    return {rect.min, IntVec2(rect.max.x - 1, rect.max.y - 1)};
}

uint16 GridPattern(int32 x, int32 y) noexcept {
    return PartsHeight(static_cast<usize>(x), static_cast<usize>(y));
}

} // namespace

// 사각형에 걸친 component만 빌린다. 경계의 정점은 양쪽 component가 갖는다.
TEST(Terrain_WorldEditOpensRect) {
    SculptScene scene(4, 4, false);
    REQUIRE(scene.ready);
    TerrainDiscardChangeSink discard;
    const auto opened = [&](IntVec2 min, IntVec2 max) noexcept {
        auto edit = TerrainWorldEdit::Open(scene.GetWorld(), scene.guid, {min, max}, discard);
        CHECK(edit);
        return edit ? edit.Value().ComponentCount() : usize{0};
    };
    CHECK(opened(IntVec2(1, 1), IntVec2(6, 6)) == 1);
    CHECK(opened(IntVec2(1, 1), IntVec2(7, 6)) == 2);
    CHECK(opened(IntVec2(7, 7), IntVec2(7, 7)) == 4);
    CHECK(opened(IntVec2(8, 8), IntVec2(20, 13)) == 2);
    // 지형 끝 밖의 칸은 비어 있으므로 그 칸을 둘러싼 이웃도 빌린다.
    CHECK(opened(IntVec2(-2, 8), IntVec2(3, 9)) == 3);
    CHECK(opened(IntVec2(-100, -100), IntVec2(-90, -90)) == 0);

    auto reversed = TerrainWorldEdit::Open(scene.GetWorld(), scene.guid,
                                           {IntVec2(5, 5), IntVec2(4, 5)}, discard);
    REQUIRE(!reversed);
    CHECK(reversed.Error() == ErrorCode::InvalidArgument);

    // 빈 칸 안의 사각형은 이웃 여덟을 빌린다.
    REQUIRE(scene.RemoveComponent(IntVec2(1, 1)));
    CHECK(opened(IntVec2(8, 8), IntVec2(13, 13)) == 8);
    CHECK(scene.logs.ToolErrors() == 0);
}

TEST(Terrain_LayerHeightsWriteAcrossComponents) {
    SculptScene scene(2, 1, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    Array<PartsValues> before(TerrainAllocator());
    REQUIRE(PartsRead(world, scene.guid, before));
    UndoSink sink;
    const IntRect rect(IntVec2(4, 1), IntVec2(12, 6));
    {
        auto edit = TerrainWorldEdit::Open(world, scene.guid, GridInclusive(rect), sink);
        REQUIRE(edit);
        auto heights = TerrainLayerHeights::Read(edit.Value(), scene.base, rect, false);
        REQUIRE(heights);
        TerrainHeightGrid& grid = heights.Value().Grid();
        for (int32 y = rect.min.y; y < rect.max.y; ++y) {
            for (int32 x = rect.min.x; x < rect.max.x; ++x) {
                CHECK(grid.At(x, y) == GridPattern(x, y));
            }
        }

        // 바뀐 것이 없으면 쓰지도 기록하지도 않는다.
        auto written = heights.Value().Write(edit.Value());
        REQUIRE(written);
        CHECK(written.Value().IsEmpty());
        CHECK(sink.records.IsEmpty());

        // 두 component가 함께 갖는 정점과 오른쪽 component의 정점이다.
        grid.At(7, 2) = 1000;
        grid.At(9, 4) = 2000;
        written = heights.Value().Write(edit.Value());
        REQUIRE(written);
        CHECK((written.Value() == IntRect(IntVec2(7, 2), IntVec2(10, 5))));
        CHECK(sink.records.Size() == 2);
    }

    for (int32 y = 0; y <= PartsQuads; ++y) {
        for (int32 x = 0; x <= 2 * PartsQuads; ++x) {
            uint16 expected = GridPattern(x, y);
            if (x == 7 && y == 2) {
                expected = 1000;
            } else if (x == 9 && y == 4) {
                expected = 2000;
            }

            CHECK(scene.LayerHeight(scene.base, x, y) == expected);
        }
    }

    Array<PartsValues> after(TerrainAllocator());
    REQUIRE(PartsRead(world, scene.guid, after));
    CHECK(after[0].layerHeights[2 * PartsVerts + 7] == 1000);
    CHECK(after[1].layerHeights[2 * PartsVerts] == 1000);

    sink.Undo(world);
    REQUIRE(PartsRead(world, scene.guid, after));
    CHECK(PartsSame(before, after, true));
}

// 빈 칸은 이웃의 높이로 채우고, 그 안의 값은 쓰지 않는다.
TEST(Terrain_LayerHeightsFillGaps) {
    SculptScene scene(3, 3, true);
    REQUIRE(scene.ready);
    REQUIRE(scene.RemoveComponent(IntVec2(1, 1)));
    World& world = scene.GetWorld();
    // 빈 칸을 둘러싼 줄까지다.
    const IntRect rect(IntVec2(6, 6), IntVec2(16, 16));
    uint16 left[PartsVerts];
    uint16 right[PartsVerts];
    uint16 top[PartsVerts];
    uint16 bottom[PartsVerts];
    for (int32 index = 0; index <= PartsQuads; ++index) {
        left[index] = GridPattern(PartsQuads, PartsQuads + index);
        right[index] = GridPattern(2 * PartsQuads, PartsQuads + index);
        top[index] = GridPattern(PartsQuads + index, PartsQuads);
        bottom[index] = GridPattern(PartsQuads + index, 2 * PartsQuads);
    }

    TerrainMissingHeights missing;
    missing.left = left;
    missing.right = right;
    missing.top = top;
    missing.bottom = bottom;
    missing.corners[0] = left[0];
    missing.corners[1] = right[0];
    missing.corners[2] = left[PartsQuads];
    missing.corners[3] = right[PartsQuads];
    uint16 filled[PartsVerts * PartsVerts];
    REQUIRE(missing.Fill(PartsQuads, filled));

    UndoSink sink;
    {
        auto edit = TerrainWorldEdit::Open(world, scene.guid, GridInclusive(rect), sink);
        REQUIRE(edit);
        auto heights = TerrainLayerHeights::Read(edit.Value(), scene.base, rect, false);
        REQUIRE(heights);
        TerrainHeightGrid& grid = heights.Value().Grid();
        for (int32 y = rect.min.y; y < rect.max.y; ++y) {
            for (int32 x = rect.min.x; x < rect.max.x; ++x) {
                const bool isGap =
                    x > PartsQuads && x < 2 * PartsQuads && y > PartsQuads && y < 2 * PartsQuads;
                const usize at = static_cast<usize>(y - PartsQuads) * PartsVerts +
                                 static_cast<usize>(x - PartsQuads);
                CHECK(grid.At(x, y) == (isGap ? filled[at] : GridPattern(x, y)));
            }
        }

        grid.At(10, 10) = 1;
        auto written = heights.Value().Write(edit.Value());
        REQUIRE(written);
        CHECK(written.Value().IsEmpty());

        // 빈 칸의 둘레는 이웃 component의 정점이라 쓴다.
        grid.At(7, 10) = 1500;
        written = heights.Value().Write(edit.Value());
        REQUIRE(written);
        CHECK((written.Value() == IntRect(IntVec2(7, 10), IntVec2(8, 11))));
    }

    CHECK(scene.LayerHeight(scene.base, 7, 10) == 1500);

    // 지형 끝의 바깥은 끝의 높이를 잇는다. 이웃이 하나도 없는 칸은 높이 0이다.
    TerrainDiscardChangeSink discard;
    const IntRect corner(IntVec2(-3, -3), IntVec2(1, 1));
    auto outside = TerrainWorldEdit::Open(world, scene.guid, GridInclusive(corner), discard);
    REQUIRE(outside);
    auto cornerHeights = TerrainLayerHeights::Read(outside.Value(), scene.base, corner, false);
    REQUIRE(cornerHeights);
    CHECK(cornerHeights.Value().Grid().At(-3, -3) == GridPattern(0, 0));
    const IntRect far(IntVec2(-60, -60), IntVec2(-55, -55));
    auto nowhere = TerrainWorldEdit::Open(world, scene.guid, GridInclusive(far), discard);
    REQUIRE(nowhere);
    auto farHeights = TerrainLayerHeights::Read(nowhere.Value(), scene.base, far, false);
    REQUIRE(farHeights);
    for (const uint16 height : farHeights.Value().Grid().heights) {
        CHECK(height == GridNeutral);
    }
}

// 합성 높이를 고치면 이 layer의 값은 alpha로 나눈 차이가 되고, 고치지 않은 정점의 값은 그대로다.
TEST(Terrain_LayerHeightsCombined) {
    SculptScene scene(2, 1, true);
    REQUIRE(scene.ready);
    const Guid upper = scene.AddLayer(0.5f);
    REQUIRE(upper != Guid{});
    World& world = scene.GetWorld();
    TerrainDiscardChangeSink discard;
    const IntRect rect(IntVec2(1, 1), IntVec2(12, 6));
    auto edit = TerrainWorldEdit::Open(world, scene.guid, GridInclusive(rect), discard);
    REQUIRE(edit);
    {
        // alpha 0.5에서 반올림이 남는 홀수 차이다.
        auto direct = TerrainLayerHeights::Read(edit.Value(), upper, rect, false);
        REQUIRE(direct);
        CHECK(direct.Value().Grid().At(5, 5) == GridNeutral);
        direct.Value().Grid().At(5, 5) = GridNeutral + 3;
        REQUIRE(direct.Value().Write(edit.Value()));
    }

    auto combined = TerrainLayerHeights::Read(edit.Value(), upper, rect, true);
    REQUIRE(combined);
    TerrainHeightGrid& grid = combined.Value().Grid();
    CHECK(grid.At(3, 3) == GridPattern(3, 3));
    grid.At(3, 3) = static_cast<uint16>(grid.At(3, 3) + 200);
    grid.At(9, 5) = static_cast<uint16>(grid.At(9, 5) - 150);
    auto written = combined.Value().Write(edit.Value());
    REQUIRE(written);
    CHECK((written.Value() == IntRect(IntVec2(3, 3), IntVec2(10, 6))));

    auto layer = TerrainLayerHeights::Read(edit.Value(), upper, rect, false);
    REQUIRE(layer);
    CHECK(layer.Value().Grid().At(3, 3) == GridNeutral + 400);
    CHECK(layer.Value().Grid().At(9, 5) == GridNeutral - 300);
    CHECK(layer.Value().Grid().At(5, 5) == GridNeutral + 3);
    CHECK(layer.Value().Grid().At(4, 4) == GridNeutral);
    auto again = TerrainLayerHeights::Read(edit.Value(), upper, rect, true);
    REQUIRE(again);
    CHECK(again.Value().Grid().At(3, 3) == GridPattern(3, 3) + 200);
    CHECK(again.Value().Grid().At(9, 5) == GridPattern(9, 5) - 150);

    // 아래 layer의 합성 읽기는 위 layer를 보지 않는다.
    auto lower = TerrainLayerHeights::Read(edit.Value(), scene.base, rect, true);
    REQUIRE(lower);
    CHECK(lower.Value().Grid().At(3, 3) == GridPattern(3, 3));

    auto missing = TerrainLayerHeights::Read(edit.Value(), Guid{1, 2}, rect, false);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::test::terrain_sculpt_world::layer_heights_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
