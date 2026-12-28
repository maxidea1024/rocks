// 칠하기 붓의 시험이다(Docs/Design/Terrain 8.10.2절 — 에디터 데이터 빌드): Paint의 올림과 내림,
// 목표 값, 느린 시작, 배타 칠, weight의 Smooth, Flatten, Noise, 되돌리기와 병합 예약, 거부.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <TerrainTools/Brush/TerrainBrushValues.h>
#include <TerrainTools/Brush/TerrainCircleBrush.h>
#include <TerrainTools/Paint/TerrainPaint.h>
#include <TerrainTools/Sculpt/TerrainHeightGrid.h>
#include <TerrainTools/Sculpt/TerrainSculpt.h>
#include <TestSupport/Test.h>

#include "TerrainPaintWorldTestSupport.h"

namespace rocks::test::terrain_paint_world::stroke_tests_file {

namespace {

const Vec2d PaintCenter(6.6, 7.3);
constexpr uint8 PaintFull = 255;

// 붓이 지형에 주는 값이다.
bool PaintBrush(const PaintScene& scene, const TerrainPaintValues& paint, Vec2d position,
                TerrainBrushValues& out) noexcept {
    TerrainCircleBrush circle;
    circle.radius = paint.brushRadius / 100.0f;
    circle.falloff = paint.brushFalloff;
    circle.shape = scene.shared.brushShape;
    const TerrainBrushPosition pressed[] = {{position, false}};
    return circle.Evaluate(pressed, scene.whole, out).IsOk() && !out.IsEmpty();
}

float PaintBrushAt(const TerrainBrushValues& brush, int32 x, int32 y) noexcept {
    const bool isInside = x >= brush.bounds.min.x && x < brush.bounds.max.x &&
                          y >= brush.bounds.min.y && y < brush.bounds.max.y;
    return isInside ? brush.At(x, y) : 0.0f;
}

// 모든 정점의 바위 weight가 expected(x, y, 붓 값)인지다.
template <class Expected>
bool PaintMatches(PaintScene& scene, const TerrainBrushValues& brush,
                  Expected&& expected) noexcept {
    for (int32 y = 0; y < scene.whole.max.y; ++y) {
        for (int32 x = 0; x < scene.whole.max.x; ++x) {
            if (scene.LayerWeight(scene.base, OpsRock, x, y) !=
                expected(x, y, PaintBrushAt(brush, x, y))) {
                return false;
            }
        }
    }

    return true;
}

// 바위에 정점마다 다른 weight를 칠한다.
uint8 PaintPattern(int32 x, int32 y) noexcept {
    return static_cast<uint8>((x * 37 + y * 61) % 256);
}

bool PaintPatternAll(PaintScene& scene) noexcept {
    Array<uint8> weights(TerrainAllocator());
    for (int32 y = 0; y < scene.whole.max.y; ++y) {
        for (int32 x = 0; x < scene.whole.max.x; ++x) {
            if (!weights.TryPushBack(PaintPattern(x, y))) {
                return false;
            }
        }
    }

    {
        TerrainDiscardChangeSink discard;
        auto edit = TerrainWorldEdit::Open(scene.GetWorld(), scene.guid, discard);
        if (!edit ||
            !edit.Value().Data().WriteWeights(scene.base, OpsRock, scene.Whole(), weights.View())) {
            return false;
        }
    }

    return scene.Subsystem().RequestFullMerge(scene.guid, TerrainMergeKind::Weightmap).IsOk() &&
           scene.MergeWeights();
}

// 바위 weight를 담은 격자다. rect는 지형 안이다.
bool PaintGrid(PaintScene& scene, const IntRect& rect, TerrainHeightGrid& out) noexcept {
    if (!out.Reset(rect)) {
        return false;
    }

    for (int32 y = rect.min.y; y < rect.max.y; ++y) {
        for (int32 x = rect.min.x; x < rect.max.x; ++x) {
            out.At(x, y) = scene.LayerWeight(scene.base, OpsRock, x, y);
        }
    }

    return true;
}

TerrainPaintStroke PaintStrokeOf(const PaintScene& scene, TerrainPaintTool tool) noexcept {
    return TerrainPaintStroke(tool, scene.guid, scene.base, OpsRock);
}

} // namespace

// 붓 값만큼 올리고 Shift면 내린다. 다른 칠 layer와 높이는 그대로고, 되돌리면 평면도 사라진다.
TEST(Terrain_PaintStrokeRaises) {
    PaintScene scene(2, 2);
    REQUIRE(scene.ready);
    REQUIRE(scene.Fill(scene.base, OpsGrass, scene.Whole(), 90));
    const TerrainPaintValues paint = PaintValues(0.5f);
    const float strength = TerrainPaint::Strength(0.5f, TerrainPaintRules{}.strengthGamma);
    TerrainBrushValues brush;
    REQUIRE(PaintBrush(scene, paint, PaintCenter, brush));

    TerrainPaintStroke stroke = PaintStrokeOf(scene, TerrainPaintTool::Paint);
    UndoSink sink;
    auto first = scene.Paint(stroke, paint, PaintCenter, false, false, sink);
    REQUIRE(first);
    CHECK(!first.Value().IsEmpty());
    CHECK(scene.Subsystem().HasMergeRequests(scene.guid));
    CHECK(PaintMatches(scene, brush, [&](int32, int32, float amount) noexcept {
        return amount > 0.0f ? static_cast<uint8>(TerrainPaint::Amount(amount, strength)) : 0;
    }));

    auto second = scene.Paint(stroke, paint, PaintCenter, false, false, sink);
    REQUIRE(second);
    const auto twice = [&](int32, int32, float amount) noexcept {
        const int32 step = amount > 0.0f ? TerrainPaint::Amount(amount, strength) : 0;
        return static_cast<uint8>(math::Min(2 * step, TerrainPaint::MaxWeight));
    };
    CHECK(PaintMatches(scene, brush, twice));
    REQUIRE(scene.MergeWeights());
    CHECK(scene.MergedWeight(OpsRock, 6, 7) == scene.LayerWeight(scene.base, OpsRock, 6, 7));

    UndoSink lowered;
    auto third = scene.Paint(stroke, paint, PaintCenter, true, true, lowered);
    REQUIRE(third);
    CHECK(PaintMatches(scene, brush, [&](int32 x, int32 y, float amount) noexcept {
        const int32 step = amount > 0.0f ? TerrainPaint::Amount(amount, strength) : 0;
        return static_cast<uint8>(math::Max(int32{twice(x, y, amount)} - step, 0));
    }));
    CHECK(scene.LayerWeight(scene.base, OpsGrass, 6, 7) == 90);

    lowered.Undo(scene.GetWorld());
    CHECK(PaintMatches(scene, brush, twice));
    sink.Undo(scene.GetWorld());
    CHECK(!scene.HasPlane(IntVec2(0, 0), OpsRock));
    CHECK(scene.HasPlane(IntVec2(0, 0), OpsGrass));
}

// 펜 압력은 지수를 준 뒤의 세기에 곱한다. 압력이나 세기가 0이면 아무것도 하지 않는다.
TEST(Terrain_PaintStrokePressure) {
    PaintScene scene(2, 2);
    REQUIRE(scene.ready);
    const TerrainPaintValues paint = PaintValues(1.0f);
    TerrainPaintStroke stroke = PaintStrokeOf(scene, TerrainPaintTool::Paint);
    UndoSink sink;
    TerrainBrushPosition pressed[] = {{Vec2d(7.0, 7.0), false}};
    const auto apply = [&](const TerrainPaintValues& values, float pressure) noexcept {
        pressed[0].pressure = pressure;
        return stroke.Apply(scene.GetWorld(), scene.shared, values, TerrainStrokeBrush{}, pressed,
                            false, sink);
    };
    auto idle = apply(paint, 0.0f);
    CHECK(idle && idle.Value().IsEmpty());
    auto weak = apply(PaintValues(0.0f), 1.0f);
    CHECK(weak && weak.Value().IsEmpty());
    CHECK(sink.records.IsEmpty());
    CHECK(!scene.Subsystem().HasMergeRequests(scene.guid));

    auto half = apply(paint, 0.5f);
    REQUIRE(half);
    CHECK(scene.LayerWeight(scene.base, OpsRock, 7, 7) == 128);
    auto broken = apply(paint, 1.5f);
    CHECK(!broken && broken.Error() == ErrorCode::InvalidArgument);
}

// 목표 값에서 멈춘다. 지울 때는 목표 값을 보지 않는다.
TEST(Terrain_PaintStrokeTargetValue) {
    PaintScene scene(2, 2);
    REQUIRE(scene.ready);
    TerrainPaintValues paint = PaintValues(0.8f);
    paint.usesTargetValue = true;
    paint.targetValue = 0.5f;
    TerrainPaintStroke stroke = PaintStrokeOf(scene, TerrainPaintTool::Paint);
    TerrainDiscardChangeSink sink;
    for (int32 step = 0; step < TerrainPaint::MaxWeight; ++step) {
        REQUIRE(scene.Paint(stroke, paint, PaintCenter, false, false, sink));
    }

    TerrainBrushValues brush;
    REQUIRE(PaintBrush(scene, paint, PaintCenter, brush));
    CHECK(PaintMatches(scene, brush, [](int32, int32, float amount) noexcept {
        return amount > 0.0f ? TerrainPaint::TargetWeight(0.5f) : uint8{0};
    }));

    REQUIRE(scene.Paint(stroke, paint, PaintCenter, true, false, sink));
    const float strength = TerrainPaint::Strength(0.8f, TerrainPaintRules{}.strengthGamma);
    CHECK(PaintMatches(scene, brush, [&](int32, int32, float amount) noexcept {
        const int32 step = TerrainPaint::Amount(amount, strength);
        return amount > 0.0f ? static_cast<uint8>(math::Max(127 - step, 0)) : uint8{0};
    }));
}

// 같은 자리의 두 번째 적용은 누르기 전 값에서 조금만 다가간 소스에 더한다.
TEST(Terrain_PaintStrokeSlowStart) {
    PaintScene scene(2, 2);
    REQUIRE(scene.ready);
    REQUIRE(scene.Fill(scene.base, OpsRock, scene.Whole(), 20));
    const TerrainPaintValues paint = PaintValues(0.5f);
    const float strength = TerrainPaint::Strength(0.5f, TerrainPaintRules{}.strengthGamma);
    TerrainPaintStroke stroke = PaintStrokeOf(scene, TerrainPaintTool::Paint);
    stroke.SetRules(TerrainPaintRules{.slowsStart = true});
    TerrainDiscardChangeSink sink;
    float influence = 0.0f;
    int32 weight = 20;
    const int32 step = TerrainPaint::Amount(1.0f, strength);
    for (int32 apply = 0; apply < 30; ++apply) {
        REQUIRE(scene.Paint(stroke, paint, Vec2d(7.0, 7.0), false, false, sink));
        const float amount = math::Min(influence * 0.05f, 1.0f);
        const int32 source = static_cast<int32>(20.0f + amount * static_cast<float>(weight - 20));
        weight = math::Min(math::Max(source + step, weight), TerrainPaint::MaxWeight);
        influence += 1.0f;
        CHECK(scene.LayerWeight(scene.base, OpsRock, 7, 7) == weight);
    }

    CHECK(weight == TerrainPaint::MaxWeight);
}

// 느린 시작은 layer마다 센다. 함께 내리는 layer도 자기 처음 값에서 다가간다.
TEST(Terrain_PaintStrokeSlowStartPeers) {
    PaintScene scene(2, 2);
    REQUIRE(scene.ready);
    REQUIRE(scene.Fill(scene.base, OpsGrass, scene.Whole(), 200));
    const TerrainPaintValues paint = PaintValues(0.5f);
    const float strength = TerrainPaint::Strength(0.5f, TerrainPaintRules{}.strengthGamma);
    const int32 step = TerrainPaint::Amount(1.0f, strength);
    TerrainPaintStroke stroke = PaintStrokeOf(scene, TerrainPaintTool::Paint);
    stroke.SetRules(TerrainPaintRules{.slowsStart = true});
    const AssetId peers[] = {OpsGrass};
    REQUIRE(stroke.SetPeers(peers));
    TerrainDiscardChangeSink sink;
    float influence = 0.0f;
    int32 raised = 0;
    int32 lowered = 200;
    for (int32 apply = 0; apply < 30; ++apply) {
        REQUIRE(scene.Paint(stroke, paint, Vec2d(7.0, 7.0), false, true, sink));
        const float amount = math::Min(influence * 0.05f, 1.0f);
        const int32 raiseFrom = static_cast<int32>(amount * static_cast<float>(raised));
        const int32 lowerFrom =
            static_cast<int32>(200.0f + amount * static_cast<float>(lowered - 200));
        raised = math::Min(math::Max(raiseFrom + step, raised), TerrainPaint::MaxWeight);
        lowered = math::Max(math::Min(lowerFrom - step, lowered), 0);
        influence += 1.0f;
        CHECK(scene.LayerWeight(scene.base, OpsRock, 7, 7) == raised);
        CHECK(scene.LayerWeight(scene.base, OpsGrass, 7, 7) == lowered);
    }

    CHECK(lowered == 0);
}

// 배타로 칠하면 묶음의 다른 layer가 같은 양만큼 내려간다. Shift와 배타가 아닐 때는 그대로다.
TEST(Terrain_PaintStrokeExclusive) {
    PaintScene scene(2, 2);
    REQUIRE(scene.ready);
    REQUIRE(scene.Fill(scene.base, OpsGrass, scene.Whole(), 200));
    const TerrainPaintValues paint = PaintValues(0.5f);
    const float strength = TerrainPaint::Strength(0.5f, TerrainPaintRules{}.strengthGamma);
    const int32 step = TerrainPaint::Amount(1.0f, strength);
    TerrainPaintStroke stroke = PaintStrokeOf(scene, TerrainPaintTool::Paint);
    const AssetId peers[] = {OpsGrass};
    REQUIRE(stroke.SetPeers(peers));
    UndoSink sink;
    const Vec2d at(7.0, 7.0);
    REQUIRE(scene.Paint(stroke, paint, at, false, false, sink));
    CHECK(scene.LayerWeight(scene.base, OpsRock, 7, 7) == step);
    CHECK(scene.LayerWeight(scene.base, OpsGrass, 7, 7) == 200);

    REQUIRE(scene.Paint(stroke, paint, at, false, true, sink));
    CHECK(scene.LayerWeight(scene.base, OpsRock, 7, 7) == 2 * step);
    CHECK(scene.LayerWeight(scene.base, OpsGrass, 7, 7) == 200 - step);
    CHECK(scene.LayerWeight(scene.base, OpsGrass, 0, 0) == 200);

    REQUIRE(scene.Paint(stroke, paint, at, true, true, sink));
    CHECK(scene.LayerWeight(scene.base, OpsRock, 7, 7) == step);
    CHECK(scene.LayerWeight(scene.base, OpsGrass, 7, 7) == 200 - step);

    sink.Undo(scene.GetWorld());
    CHECK(!scene.HasPlane(IntVec2(1, 1), OpsRock));
    CHECK(scene.LayerWeight(scene.base, OpsGrass, 7, 7) == 200);
}

// Smooth와 Flatten은 높이와 같은 식을 고른 layer에만 쓴다. 다른 edit layer는 읽지 않는다.
TEST(Terrain_PaintStrokeSmoothAndFlatten) {
    PaintScene scene(2, 2);
    REQUIRE(scene.ready);
    REQUIRE(PaintPatternAll(scene));
    const Guid upper = scene.AddLayer(1.0f);
    REQUIRE(upper != Guid{});
    REQUIRE(scene.Fill(upper, OpsRock, scene.Whole(), PaintFull));
    const TerrainPaintValues paint = PaintValues(0.9f);
    const float strength = TerrainPaint::Strength(0.9f, TerrainPaintRules{}.strengthGamma);
    TerrainBrushValues brush;
    REQUIRE(PaintBrush(scene, paint, PaintCenter, brush));
    const auto check = [&](TerrainPaintTool tool, const TerrainHeightGrid& expected) noexcept {
        TerrainPaintStroke stroke = PaintStrokeOf(scene, tool);
        const AssetId peers[] = {OpsGrass};
        UndoSink sink;
        bool isSame = stroke.SetPeers(peers).IsOk() &&
                      scene.Paint(stroke, paint, PaintCenter, false, true, sink).IsOk();
        isSame = isSame && PaintMatches(scene, brush, [&](int32 x, int32 y, float amount) noexcept {
                     return amount > 0.0f
                                ? static_cast<uint8>(math::Min(int32{expected.At(x, y)}, 255))
                                : PaintPattern(x, y);
                 });
        sink.Undo(scene.GetWorld());
        return isSame && !scene.HasPlane(IntVec2(0, 0), OpsGrass);
    };

    TerrainHeightGrid smooth;
    REQUIRE(PaintGrid(scene, scene.whole, smooth));
    REQUIRE(TerrainSculpt::Smooth(brush, strength, scene.shared.smoothRadius, smooth));
    CHECK(check(TerrainPaintTool::Smooth, smooth));

    scene.shared.smoothsDetail = true;
    TerrainHeightGrid detail;
    const IntRect around(IntVec2(brush.bounds.min.x - 1, brush.bounds.min.y - 1),
                         IntVec2(brush.bounds.max.x + 1, brush.bounds.max.y + 1));
    REQUIRE(PaintGrid(scene, around, detail));
    REQUIRE(TerrainSculpt::SmoothDetail(brush, strength, scene.shared.detailScale, detail));
    CHECK(check(TerrainPaintTool::Smooth, detail));

    // 계단 방식이 골라져 있으면 Both로 본다.
    TerrainHeightGrid corners;
    REQUIRE(PaintGrid(scene, IntRect(IntVec2(6, 7), IntVec2(8, 9)), corners));
    const uint16 target = TerrainFlattenTarget::FromVertices(corners, PaintCenter, false).height;
    for (const TerrainFlattenMode mode : {TerrainFlattenMode::Both, TerrainFlattenMode::Raise,
                                          TerrainFlattenMode::Lower, TerrainFlattenMode::Terrace}) {
        scene.shared.flattenMode = mode;
        TerrainFlattenRule rule;
        rule.mode = mode == TerrainFlattenMode::Terrace ? TerrainFlattenMode::Both : mode;
        TerrainHeightGrid flat;
        REQUIRE(PaintGrid(scene, scene.whole, flat));
        TerrainSculpt::Flatten(brush, strength, rule, TerrainFlattenTarget::FromHeight(target),
                               flat);
        CHECK(check(TerrainPaintTool::Flatten, flat));
    }
}

// Flatten의 기준은 처음 누른 자리의 것이고, 지형 밖에서 누르면 아무것도 하지 않는다.
TEST(Terrain_PaintStrokeFlattenKeepsTarget) {
    PaintScene scene(2, 2);
    REQUIRE(scene.ready);
    REQUIRE(scene.Fill(scene.base, OpsRock, {IntVec2(0, 0), IntVec2(6, 14)}, 200));
    const TerrainPaintValues paint = PaintValues(5.0f);
    TerrainDiscardChangeSink sink;
    TerrainPaintStroke outside = PaintStrokeOf(scene, TerrainPaintTool::Flatten);
    auto none = scene.Paint(outside, paint, Vec2d(-1.0, 5.0), false, false, sink);
    CHECK(none && none.Value().IsEmpty());

    TerrainPaintStroke stroke = PaintStrokeOf(scene, TerrainPaintTool::Flatten);
    REQUIRE(scene.Paint(stroke, paint, Vec2d(2.0, 5.0), false, false, sink));
    REQUIRE(scene.Paint(stroke, paint, Vec2d(11.0, 5.0), false, false, sink));
    CHECK(scene.LayerWeight(scene.base, OpsRock, 11, 5) == 200);
}

// 잡음은 정점의 자리만으로 정해지고, 목표 값을 쓰면 지수를 주지 않은 세기로 다가간다.
TEST(Terrain_PaintStrokeNoise) {
    PaintScene scene(2, 2);
    REQUIRE(scene.ready);
    scene.shared.noiseScale = 5.0f;
    TerrainPaintValues paint = PaintValues(0.6f);
    paint.targetValue = 0.75f;
    const float strength = TerrainPaint::Strength(0.6f, TerrainPaintRules{}.strengthGamma);
    TerrainBrushValues brush;
    REQUIRE(PaintBrush(scene, paint, PaintCenter, brush));
    for (const bool usesTarget : {false, true}) {
        for (const TerrainNoiseMode mode :
             {TerrainNoiseMode::Both, TerrainNoiseMode::Add, TerrainNoiseMode::Subtract}) {
            REQUIRE(PaintPatternAll(scene));
            paint.usesTargetValue = usesTarget;
            scene.shared.noiseMode = mode;
            TerrainPaintStroke stroke = PaintStrokeOf(scene, TerrainPaintTool::Noise);
            TerrainDiscardChangeSink sink;
            REQUIRE(scene.Paint(stroke, paint, PaintCenter, false, false, sink));
            CHECK(PaintMatches(scene, brush, [&](int32 x, int32 y, float amount) noexcept {
                const uint8 before = PaintPattern(x, y);
                const float sample = TerrainSculpt::SampleNoise(x, y, 5.0f);
                if (!(amount > 0.0f)) {
                    return before;
                }

                return usesTarget
                           ? TerrainPaint::ApproachNoise(before, sample, 0.75f, amount * 0.6f, mode)
                           : TerrainPaint::AddNoise(before, sample, amount * strength * 255.0f,
                                                    mode);
            }));
        }
    }
}

// 지형 가장자리와 빈 칸 곁에서도 고른 weight는 부드럽게 해도 그대로다. 없는 정점을 0으로 읽지
// 않는다.
TEST(Terrain_PaintStrokeSmoothNearGaps) {
    PaintScene scene(3, 1);
    REQUIRE(scene.ready);
    REQUIRE(scene.Fill(scene.base, OpsRock, scene.Whole(), 100));
    REQUIRE(scene.RemoveComponent(IntVec2(1, 0)));
    const TerrainPaintValues paint = PaintValues(5.0f);
    TerrainDiscardChangeSink sink;
    for (const bool isDetail : {false, true}) {
        scene.shared.smoothsDetail = isDetail;
        TerrainPaintStroke stroke = PaintStrokeOf(scene, TerrainPaintTool::Smooth);
        REQUIRE(scene.Paint(stroke, paint, Vec2d(6.0, 2.0), false, false, sink));
        REQUIRE(scene.Paint(stroke, paint, Vec2d(15.0, 5.0), false, false, sink));
        for (int32 y = 0; y <= PartsQuads; ++y) {
            for (const int32 x : {2, 5, 7, 14, 16, 19}) {
                const int32 weight = scene.LayerWeight(scene.base, OpsRock, x, y);
                CHECK(weight >= 99 && weight <= 101);
            }
        }
    }
}

TEST(Terrain_PaintStrokeRefusals) {
    PaintScene scene(1, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    UndoSink sink;
    const TerrainBrushPosition positions[] = {{Vec2d(3.0, 3.0), false}};
    const auto failed = [&](const Guid& terrain, const Guid& layer, const AssetId& layerInfo,
                            const TerrainPaintValues& paint, ErrorCode expected) noexcept {
        TerrainPaintStroke stroke(TerrainPaintTool::Paint, terrain, layer, layerInfo);
        auto painted =
            stroke.Apply(world, scene.shared, paint, TerrainStrokeBrush{}, positions, false, sink);
        return !painted && painted.Error() == expected && sink.records.IsEmpty() &&
               !scene.Subsystem().HasMergeRequests(scene.guid) &&
               !scene.HasPlane(IntVec2(0, 0), OpsRock);
    };
    const TerrainPaintValues paint = PaintValues(1.0f);
    TerrainPaintValues broken = paint;
    broken.brushRadius = -1.0f;
    CHECK(failed(scene.guid, scene.base, OpsRock, broken, ErrorCode::InvalidArgument));
    CHECK(failed(scene.guid, scene.base, AssetId{}, paint, ErrorCode::InvalidArgument));
    CHECK(failed(Guid{3, 4}, scene.base, OpsRock, paint, ErrorCode::NotFound));
    CHECK(failed(scene.guid, Guid{3, 4}, OpsRock, paint, ErrorCode::NotFound));
    REQUIRE(SetTerrainEditLayerLocked(world, scene.owner, scene.base, true));
    REQUIRE(scene.MergeWeights());
    CHECK(failed(scene.guid, scene.base, OpsRock, paint, ErrorCode::PermissionDenied));
}

} // namespace rocks::test::terrain_paint_world::stroke_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
