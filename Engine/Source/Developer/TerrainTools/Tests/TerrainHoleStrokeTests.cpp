// 구멍 붓의 시험이다(Docs/Design/Terrain 8.9.6절 — 에디터 데이터 빌드): 뚫기와 메우기, 다른 칠
// layer, 선택 영역, 빈 칸, 되돌리기와 병합 예약, 붓이 덮는 component, 거부.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainSelection.h>
#include <TerrainTools/Brush/TerrainBrushPosition.h>
#include <TerrainTools/Brush/TerrainBrushValues.h>
#include <TerrainTools/Brush/TerrainCircleBrush.h>
#include <TerrainTools/World/TerrainHoleStroke.h>
#include <TerrainTools/World/TerrainSculptValues.h>
#include <TerrainTools/World/TerrainStrokeBrush.h>
#include <TestSupport/Test.h>

#include "TerrainSculptWorldTestSupport.h"

namespace rocks::test::terrain_sculpt_world::hole_stroke_tests_file {

namespace {

// 정점 사이가 100 cm라 반경이 네 정점이다.
constexpr float HoleRadius = 400.0f;
constexpr uint8 HoleFull = 255;

// 세기는 듣지 않아야 하므로 작게 둔다.
TerrainSculptValues HoleValues() noexcept {
    TerrainSculptValues values;
    values.brushRadius = HoleRadius;
    values.brushFalloff = 0.5f;
    values.strength = 0.1f;
    return values;
}

struct HoleScene : SculptScene {
    HoleScene(int32 countX, int32 countY) noexcept
        : SculptScene(countX, countY, true), stroke(guid, base) {
    }

    Result<IntRect> Dig(const TerrainSculptValues& values, Vec2d position, bool isInverted,
                        TerrainChangeSink& sink) noexcept {
        const TerrainBrushPosition positions[] = {{position, isInverted}};
        return stroke.Apply(GetWorld(), values, TerrainPaintingRestriction::None,
                            TerrainStrokeBrush{}, positions, sink);
    }

    uint8 Hole(int32 x, int32 y) noexcept {
        return LayerWeight(base, EngineTerrainHoleLayerId, x, y);
    }

    // position의 붓이 덮는 component의 key와 차례까지 같은지다.
    bool Covers(const TerrainSculptValues& values, Vec2d position,
                Span<const IntVec2> keys) noexcept {
        const TerrainBrushPosition positions[] = {{position, false}};
        Array<ObjectHandle> found(TerrainAllocator());
        if (!stroke.FindComponents(GetWorld(), values, TerrainStrokeBrush{}, positions, found) ||
            found.Size() != keys.Size()) {
            return false;
        }

        for (usize index = 0; index < keys.Size(); ++index) {
            if (found[index] != PartsComponent(GetWorld(), guid, keys[index])) {
                return false;
            }
        }

        return true;
    }

    TerrainHoleStroke stroke;
};

} // namespace

// 붓 값이 조금이라도 있는 정점은 모두 뚫린다. 높이와 다른 칠 layer는 그대로다.
TEST(Terrain_HoleStrokeDigs) {
    HoleScene scene(2, 2);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    REQUIRE(scene.PaintRock(scene.base, 2 * PartsQuads));
    Array<PartsValues> before(TerrainAllocator());
    REQUIRE(PartsRead(world, scene.guid, before));
    const Vec2d center(6.6, 7.3);
    TerrainCircleBrush circle;
    circle.radius = HoleRadius / 100.0f;
    circle.falloff = 0.5f;
    circle.shape = HoleValues().brushShape;
    const IntRect whole(IntVec2(0, 0), IntVec2(2 * PartsQuads + 1, 2 * PartsQuads + 1));
    const TerrainBrushPosition pressed[] = {{center, false}};
    TerrainBrushValues amounts;
    REQUIRE(circle.Evaluate(pressed, whole, amounts));

    UndoSink sink;
    auto dug = scene.Dig(HoleValues(), center, false, sink);
    REQUIRE(dug);
    IntVec2 low(whole.max);
    IntVec2 high(whole.min);
    bool hasSoft = false;
    for (int32 y = 0; y < whole.max.y; ++y) {
        for (int32 x = 0; x < whole.max.x; ++x) {
            const bool isInBounds = x >= amounts.bounds.min.x && x < amounts.bounds.max.x &&
                                    y >= amounts.bounds.min.y && y < amounts.bounds.max.y;
            const float amount = isInBounds ? amounts.At(x, y) : 0.0f;
            const bool isDug = amount > 0.0f;
            hasSoft = hasSoft || (isDug && amount < 0.1f);
            CHECK(scene.Hole(x, y) == (isDug ? HoleFull : 0));
            CHECK(scene.LayerWeight(scene.base, OpsRock, x, y) == HoleFull);
            if (isDug) {
                low = IntVec2(math::Min(low.x, x), math::Min(low.y, y));
                high = IntVec2(math::Max(high.x, x), math::Max(high.y, y));
            }
        }
    }

    CHECK(hasSoft);
    CHECK((dug.Value() == IntRect(low, IntVec2(high.x + 1, high.y + 1))));
    Array<ObjectHandle> requested(TerrainAllocator());
    REQUIRE(PartsTakeRequests(world, scene.guid, TerrainMergeKind::Weightmap, requested));
    CHECK(requested.Size() == 4);
    for (const ObjectHandle component : requested) {
        REQUIRE(scene.Subsystem().RequestMerge(scene.guid, component, TerrainMergeKind::Weightmap));
    }

    REQUIRE(scene.MergeWeights());
    CHECK(scene.MergedWeight(EngineTerrainHoleLayerId, 7, 7) == HoleFull);
    CHECK(scene.MergedWeight(EngineTerrainHoleLayerId, 0, 0) == 0);

    // 이미 뚫린 자리는 기록도 예약도 하지 않는다.
    const usize records = sink.records.Size();
    auto again = scene.Dig(HoleValues(), center, false, sink);
    REQUIRE(again);
    CHECK(again.Value().IsEmpty());
    CHECK(sink.records.Size() == records && !scene.Subsystem().HasMergeRequests(scene.guid));

    // Shift는 메운다. 마지막 자리의 것이 정한다.
    const TerrainBrushPosition mixed[] = {{Vec2d(1.0, 1.0), false}, {center, true}};
    auto filled = scene.stroke.Apply(world, HoleValues(), TerrainPaintingRestriction::None,
                                     TerrainStrokeBrush{}, mixed, sink);
    REQUIRE(filled);
    CHECK(!filled.Value().IsEmpty());
    CHECK(scene.Hole(7, 7) == 0 && scene.Hole(1, 1) == 0);

    sink.Undo(world);
    REQUIRE(scene.Subsystem().RequestFullMerge(scene.guid, TerrainMergeKind::Weightmap));
    REQUIRE(scene.MergeWeights());
    Array<PartsValues> after(TerrainAllocator());
    REQUIRE(PartsRead(world, scene.guid, after));
    CHECK(PartsSame(before, after, true));
    CHECK(scene.logs.ToolErrors() == 0);
}

// 선택 영역 안만 뚫는다. 값이 조금이라도 있으면 안이다.
TEST(Terrain_HoleStrokeRegion) {
    HoleScene scene(2, 2);
    REQUIRE(scene.ready);
    TerrainSelection* selection = scene.Subsystem().FindSelection(scene.guid);
    REQUIRE(selection != nullptr);
    const float faint[] = {0.01f};
    REQUIRE(selection->WriteRegion(IntVec2(4, 6), IntVec2(4, 6), faint));
    TerrainSculptValues values = HoleValues();
    values.usesRegion = true;
    values.invertsRegion = false;
    const IntVec2 lone[] = {IntVec2(0, 0)};
    CHECK(scene.Covers(values, Vec2d(7.0, 7.0), lone));
    UndoSink sink;
    auto dug = scene.Dig(values, Vec2d(7.0, 7.0), false, sink);
    REQUIRE(dug);
    CHECK((dug.Value() == IntRect(IntVec2(4, 6), IntVec2(5, 7))));
    CHECK(scene.Hole(4, 6) == HoleFull && scene.Hole(7, 7) == 0);

    values.usesRegion = false;
    auto all = scene.Dig(values, Vec2d(7.0, 7.0), false, sink);
    REQUIRE(all);
    CHECK(scene.Hole(7, 7) == HoleFull);
}

// component가 없는 정점은 바뀐 것으로 세지 않는다.
TEST(Terrain_HoleStrokeMissingComponent) {
    HoleScene scene(3, 3);
    REQUIRE(scene.ready);
    REQUIRE(scene.RemoveComponent(IntVec2(1, 1)));
    TerrainSculptValues values = HoleValues();
    values.brushRadius = 200.0f;
    UndoSink sink;
    auto inside = scene.Dig(values, Vec2d(10.5, 10.5), false, sink);
    REQUIRE(inside);
    CHECK(inside.Value().IsEmpty() && sink.records.IsEmpty());
    CHECK(!scene.Subsystem().HasMergeRequests(scene.guid));
    CHECK(scene.Covers(values, Vec2d(10.5, 10.5), {}));

    // 빈 칸의 왼쪽 경계 정점은 이웃이 갖는다.
    const IntVec2 left[] = {IntVec2(0, 1)};
    CHECK(scene.Covers(values, Vec2d(8.0, 10.0), left));
    auto edge = scene.Dig(values, Vec2d(8.0, 10.0), false, sink);
    REQUIRE(edge);
    CHECK(edge.Value().min.x < 8 && edge.Value().max.x == 8);
    CHECK(scene.Hole(7, 10) == HoleFull);
    CHECK(scene.Dig(values, Vec2d(-20.0, 4.0), false, sink).Value().IsEmpty());
    CHECK(scene.logs.ToolErrors() == 0);
}

TEST(Terrain_HoleStrokeFindsComponents) {
    HoleScene scene(2, 2);
    REQUIRE(scene.ready);
    const TerrainSculptValues values = HoleValues();
    const IntVec2 all[] = {IntVec2(0, 0), IntVec2(1, 0), IntVec2(0, 1), IntVec2(1, 1)};
    CHECK(scene.Covers(values, Vec2d(7.0, 7.0), all));
    TerrainSculptValues small = values;
    small.brushRadius = 200.0f;
    CHECK(scene.Covers(small, Vec2d(3.5, 3.5), Span<const IntVec2>(all).Left(1)));
    CHECK(scene.Covers(small, Vec2d(40.0, 3.5), {}));
    // 이미 뚫었는지는 보지 않는다.
    UndoSink sink;
    REQUIRE(scene.Dig(small, Vec2d(3.5, 3.5), false, sink));
    CHECK(scene.Covers(small, Vec2d(3.5, 3.5), Span<const IntVec2>(all).Left(1)));

    const TerrainBrushPosition positions[] = {{Vec2d(3.0, 3.0), false}};
    Array<ObjectHandle> found(TerrainAllocator());
    REQUIRE(found.TryPushBack(scene.owner));
    const TerrainHoleStroke unknown(Guid{3, 4}, scene.base);
    CHECK(unknown.FindComponents(scene.GetWorld(), values, TerrainStrokeBrush{}, positions, found)
              .Error() == ErrorCode::NotFound);
    CHECK(found.IsEmpty());
}

TEST(Terrain_HoleStrokeRefuses) {
    HoleScene scene(1, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    UndoSink sink;
    const TerrainBrushPosition positions[] = {{Vec2d(3.0, 3.0), false}};
    const auto failed = [&](const Guid& terrain, const Guid& layer,
                            const TerrainSculptValues& values, ErrorCode expected) noexcept {
        auto dug = TerrainHoleStroke(terrain, layer)
                       .Apply(world, values, TerrainPaintingRestriction::None, TerrainStrokeBrush{},
                              positions, sink);
        return !dug && dug.Error() == expected && sink.records.IsEmpty() &&
               !scene.Subsystem().HasMergeRequests(scene.guid) && scene.Hole(3, 3) == 0;
    };
    TerrainSculptValues broken = HoleValues();
    broken.brushRadius = -1.0f;
    CHECK(failed(scene.guid, scene.base, broken, ErrorCode::InvalidArgument));
    CHECK(failed(Guid{3, 4}, scene.base, HoleValues(), ErrorCode::NotFound));
    CHECK(failed(scene.guid, Guid{3, 4}, HoleValues(), ErrorCode::NotFound));
    REQUIRE(SetTerrainEditLayerLocked(world, scene.owner, scene.base, true));
    CHECK(failed(scene.guid, scene.base, HoleValues(), ErrorCode::PermissionDenied));
}

} // namespace rocks::test::terrain_sculpt_world::hole_stroke_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
