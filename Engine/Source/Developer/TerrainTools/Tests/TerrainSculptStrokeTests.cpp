// 붓 도구의 적용 시험이다(Docs/Design/Terrain 8.9.2절과 8.9.5절 — 에디터 데이터 빌드): 일곱 도구가
// World의 layer와 병합 결과를 바꾸는지, 되돌리기, 병합 예약, 선택 영역, Flatten의 기준 높이, 칠
// layer의 단단함, 거부.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Math/MathUtility.h>
#include <Terrain/World/TerrainSelection.h>
#include <TerrainTools/Brush/TerrainBrushPosition.h>
#include <TerrainTools/World/TerrainLayerHardnessSource.h>
#include <TerrainTools/World/TerrainSculptStroke.h>
#include <TerrainTools/World/TerrainSculptTool.h>
#include <TerrainTools/World/TerrainSculptValues.h>
#include <TerrainTools/World/TerrainStrokeBrush.h>
#include <TerrainTools/World/TerrainToolLayer.h>
#include <TestSupport/Test.h>

#include "TerrainSculptWorldTestSupport.h"

namespace rocks::test::terrain_sculpt_world::sculpt_stroke_tests_file {

namespace {

constexpr uint16 StrokeNeutral = TerrainHeightCodec::DefaultHeight;
constexpr double StrokeSeconds = 0.05;
// 반경 400cm는 scale 100에서 네 정점이다.
constexpr float StrokeRadius = 400.0f;

TerrainSculptValues StrokeValues() noexcept {
    TerrainSculptValues values;
    values.brushRadius = StrokeRadius;
    values.strength = 1.0f;
    return values;
}

// 한 자리에 한 번 적용한다.
Result<IntRect> StrokeOnce(SculptScene& scene, TerrainSculptStroke& stroke,
                           const TerrainSculptValues& values, Vec2d position, bool isInverted,
                           TerrainChangeSink& sink) noexcept {
    const TerrainBrushPosition positions[] = {{position, isInverted}};
    return stroke.Apply(scene.GetWorld(), values, TerrainStrokeBrush{}, positions, StrokeSeconds,
                        sink);
}

// 바위 하나의 단단함만 아는 소스다.
class StrokeHardness final : public TerrainLayerHardnessSource {
public:
    Result<float> FindHardness(const AssetId& layerInfo) noexcept override {
        ++asked;
        return layerInfo == OpsRock && isKnown ? Result<float>::Success(1.0f)
                                               : Result<float>::Failure(ErrorCode::NotFound);
    }

    int32 asked = 0;
    bool isKnown = true;
};

// layer의 모든 정점을 바위로 칠하고 병합한다.
bool StrokePaintRock(SculptScene& scene, const Guid& layer, int32 lastVertex) noexcept {
    World& world = scene.GetWorld();
    Array<uint8> weights(TerrainAllocator());
    const usize width = static_cast<usize>(lastVertex) + 1;
    if (!weights.TryResize(width * width)) {
        return false;
    }

    for (uint8& weight : weights) {
        weight = 255;
    }

    {
        TerrainDiscardChangeSink discard;
        auto edit = TerrainWorldEdit::Open(world, scene.guid, discard);
        if (!edit ||
            !edit.Value().Data().WriteWeights(
                layer, OpsRock, {IntVec2(0, 0), IntVec2(lastVertex, lastVertex)}, weights.View())) {
            return false;
        }
    }

    OpsPaintTable paint;
    return scene.Subsystem().RequestFullMerge(scene.guid, TerrainMergeKind::Weightmap).IsOk() &&
           TerrainWorldMerge::Process(world, scene.guid, paint, TerrainTestCollision(),
                                      world.Access())
               .IsOk();
}

} // namespace

// 경계 정점 (7, 7) 위의 붓이 네 component를 함께 올린다. 바뀐 component만 높이 병합을 예약한다.
TEST(Terrain_SculptStrokeRaises) {
    SculptScene scene(3, 3, false);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    Array<PartsValues> before(TerrainAllocator());
    REQUIRE(PartsRead(world, scene.guid, before));
    UndoSink sink;
    TerrainSculptStroke stroke(TerrainSculptTool::Sculpt, scene.guid, scene.base);
    auto applied = StrokeOnce(scene, stroke, StrokeValues(), Vec2d(7.0, 7.0), false, sink);
    REQUIRE(applied);
    CHECK(!applied.Value().IsEmpty());
    CHECK(applied.Value().Contains(IntVec2(7, 7)));
    CHECK(applied.Value().min.x > 2 && applied.Value().max.x < 13);
    // 세기 1 × 400·128/100 × 0.05초 × 3 = 76.8이다.
    CHECK(scene.LayerHeight(scene.base, 7, 7) == StrokeNeutral + 77);
    CHECK(scene.LayerHeight(scene.base, 9, 7) > StrokeNeutral);
    CHECK(scene.LayerHeight(scene.base, 12, 7) == StrokeNeutral);
    Array<ObjectHandle> requested(TerrainAllocator());
    REQUIRE(PartsTakeRequests(world, scene.guid, TerrainMergeKind::Heightmap, requested));
    CHECK(requested.Size() == 4);
    for (const ObjectHandle component : requested) {
        CHECK((component == PartsComponent(world, scene.guid, IntVec2(0, 0)) ||
               component == PartsComponent(world, scene.guid, IntVec2(1, 0)) ||
               component == PartsComponent(world, scene.guid, IntVec2(0, 1)) ||
               component == PartsComponent(world, scene.guid, IntVec2(1, 1))));
        REQUIRE(scene.Subsystem().RequestMerge(scene.guid, component, TerrainMergeKind::Heightmap));
    }

    REQUIRE(PartsMerge(world, scene.guid));
    CHECK(scene.MergedHeight(7, 7) == StrokeNeutral + 77);

    // Shift를 누른 자리가 마지막이면 내린다.
    REQUIRE(StrokeOnce(scene, stroke, StrokeValues(), Vec2d(7.0, 7.0), true, sink));
    CHECK(scene.LayerHeight(scene.base, 7, 7) == StrokeNeutral);
    REQUIRE(StrokeOnce(scene, stroke, StrokeValues(), Vec2d(7.0, 7.0), true, sink));
    CHECK(scene.LayerHeight(scene.base, 7, 7) == StrokeNeutral - 77);

    sink.Undo(world);
    REQUIRE(scene.Subsystem().RequestFullMerge(scene.guid, TerrainMergeKind::Heightmap));
    REQUIRE(PartsMerge(world, scene.guid));
    Array<PartsValues> after(TerrainAllocator());
    REQUIRE(PartsRead(world, scene.guid, after));
    CHECK(PartsSame(before, after, true));
    CHECK(scene.logs.ToolErrors() == 0);
}

// 일곱 도구가 붓 안만 바꾸고 되돌리면 처음과 같다.
TEST(Terrain_SculptStrokeEveryTool) {
    SculptScene scene(3, 3, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    Array<PartsValues> before(TerrainAllocator());
    REQUIRE(PartsRead(world, scene.guid, before));
    struct Case {
        TerrainSculptTool tool;
        bool usesClay;
        bool smoothsDetail;
    };

    const Case cases[] = {
        {TerrainSculptTool::Sculpt, false, false},       {TerrainSculptTool::Sculpt, true, false},
        {TerrainSculptTool::Erase, false, false},        {TerrainSculptTool::Smooth, false, false},
        {TerrainSculptTool::Smooth, false, true},        {TerrainSculptTool::Flatten, false, false},
        {TerrainSculptTool::Noise, false, false},        {TerrainSculptTool::Erosion, false, false},
        {TerrainSculptTool::HydroErosion, false, false},
    };
    for (const Case& entry : cases) {
        TerrainSculptValues values = StrokeValues();
        values.usesClay = entry.usesClay;
        values.smoothsDetail = entry.smoothsDetail;
        // 작은 붓의 잡음도 높이 단위로 보이게 한다.
        values.noiseScale = 5.0f;
        values.erosionThreshold = 10;
        values.rainAmount = 512;
        values.rainMode = TerrainRainMode::Everywhere;
        values.strength = entry.tool == TerrainSculptTool::Noise ? 10.0f : 1.0f;
        UndoSink sink;
        TerrainSculptStroke stroke(entry.tool, scene.guid, scene.base);
        auto applied = StrokeOnce(scene, stroke, values, Vec2d(10.4, 10.7), false, sink);
        REQUIRE(applied);
        const IntRect changed = applied.Value();
        CHECK(!changed.IsEmpty());
        CHECK(!sink.records.IsEmpty());
        bool hasChange = false;
        for (int32 y = 0; y <= 3 * PartsQuads; ++y) {
            for (int32 x = 0; x <= 3 * PartsQuads; ++x) {
                const uint16 old = PartsHeight(static_cast<usize>(x), static_cast<usize>(y));
                const bool isSame = scene.LayerHeight(scene.base, x, y) == old;
                hasChange = hasChange || !isSame;
                CHECK((isSame || changed.Contains(IntVec2(x, y))));
            }
        }

        CHECK(hasChange);
        sink.Undo(world);
        REQUIRE(PartsMerge(world, scene.guid));
        Array<PartsValues> after(TerrainAllocator());
        REQUIRE(PartsRead(world, scene.guid, after));
        CHECK(PartsSame(before, after, true));
    }

    CHECK(scene.logs.ToolErrors() == 0);
}

// 기준 높이는 누름의 첫 자리에서 한 번 읽는다. picksEachTime이면 적용마다 읽는다.
TEST(Terrain_SculptStrokeFlattenTarget) {
    SculptScene scene(3, 3, true);
    REQUIRE(scene.ready);
    TerrainDiscardChangeSink sink;
    TerrainSculptValues values = StrokeValues();
    values.brushRadius = 100.0f;
    values.brushFalloff = 0.0f;
    const uint16 first = PartsHeight(3, 3);
    const uint16 second = PartsHeight(16, 5);
    REQUIRE(first != second);
    TerrainSculptStroke stroke(TerrainSculptTool::Flatten, scene.guid, scene.base);
    REQUIRE(StrokeOnce(scene, stroke, values, Vec2d(3.0, 3.0), false, sink));
    CHECK(scene.LayerHeight(scene.base, 3, 3) == first);
    REQUIRE(StrokeOnce(scene, stroke, values, Vec2d(16.0, 5.0), false, sink));
    CHECK(scene.LayerHeight(scene.base, 16, 5) == first);

    values.picksEachTime = true;
    const uint16 third = PartsHeight(10, 18);
    REQUIRE(StrokeOnce(scene, stroke, values, Vec2d(10.0, 18.0), false, sink));
    CHECK(scene.LayerHeight(scene.base, 10, 18) == third);

    // 정한 World 높이 150cm는 지형 원점 50cm 위 100cm이고 scale 100에서 128이다.
    values.usesFlattenHeight = true;
    values.flattenHeight = 150.0f;
    REQUIRE(StrokeOnce(scene, stroke, values, Vec2d(18.0, 18.0), false, sink));
    CHECK(scene.LayerHeight(scene.base, 18, 18) == StrokeNeutral + 128);

    // 지형의 마지막 정점과 빈 칸의 왼쪽 경계에서도 기준을 읽는다.
    values.usesFlattenHeight = false;
    values.brushRadius = 150.0f;
    auto edge = StrokeOnce(scene, stroke, values, Vec2d(21.0, 21.0), false, sink);
    REQUIRE(edge);
    CHECK(scene.LayerHeight(scene.base, 21, 21) == PartsHeight(21, 21));
    CHECK(scene.LayerHeight(scene.base, 20, 21) == PartsHeight(21, 21));
    REQUIRE(PartsMerge(scene.GetWorld(), scene.guid));
    REQUIRE(scene.RemoveComponent(IntVec2(1, 1)));
    REQUIRE(StrokeOnce(scene, stroke, values, Vec2d(7.0, 10.0), false, sink));
    CHECK(scene.LayerHeight(scene.base, 6, 10) == PartsHeight(7, 10));

    // 지형 밖에서는 읽을 높이가 없어 아무것도 바꾸지 않는다.
    UndoSink records;
    auto outside = StrokeOnce(scene, stroke, values, Vec2d(-0.5, 4.0), false, records);
    REQUIRE(outside);
    CHECK(outside.Value().IsEmpty());
    CHECK(records.records.IsEmpty());

    // 다른 자리가 지형에 닿아도 첫 자리가 아주 멀면 읽을 높이가 없다.
    const TerrainBrushPosition far[] = {{Vec2d(1.0e18, 0.0), false}, {Vec2d(10.0, 10.0), false}};
    TerrainSculptStroke farStroke(TerrainSculptTool::Flatten, scene.guid, scene.base);
    auto farOutside = farStroke.Apply(scene.GetWorld(), values, TerrainStrokeBrush{}, far,
                                      StrokeSeconds, records);
    REQUIRE(farOutside);
    CHECK(farOutside.Value().IsEmpty());
    CHECK(records.records.IsEmpty());
}

// 위 layer의 Smooth는 아래까지 합성한 모양을 매끈하게 한다. 끄면 이 layer만 본다.
TEST(Terrain_SculptStrokeCombinesLayers) {
    SculptScene scene(2, 2, true);
    REQUIRE(scene.ready);
    const Guid upper = scene.AddLayer(1.0f);
    REQUIRE(upper != Guid{});
    TerrainSculptValues values = StrokeValues();
    UndoSink sink;
    TerrainSculptStroke stroke(TerrainSculptTool::Smooth, scene.guid, upper);
    values.combinesLayers = false;
    auto alone = StrokeOnce(scene, stroke, values, Vec2d(7.0, 7.0), false, sink);
    REQUIRE(alone);
    CHECK(alone.Value().IsEmpty());
    CHECK(sink.records.IsEmpty());
    CHECK(!scene.Subsystem().HasMergeRequests(scene.guid));

    values.combinesLayers = true;
    auto combined = StrokeOnce(scene, stroke, values, Vec2d(7.0, 7.0), false, sink);
    REQUIRE(combined);
    CHECK(!combined.Value().IsEmpty());
    const uint16 old = PartsHeight(7, 7);
    CHECK(scene.LayerHeight(scene.base, 7, 7) == old);
    const int32 moved = static_cast<int32>(scene.LayerHeight(upper, 7, 7)) - StrokeNeutral;
    CHECK(moved != 0);
    REQUIRE(PartsMerge(scene.GetWorld(), scene.guid));
    CHECK(scene.MergedHeight(7, 7) == old + moved);
}

// Erosion은 칠 layer가 단단한 곳을 깎지 않는다. 합쳐 계산하면 다른 edit layer의 칠도 본다.
TEST(Terrain_SculptStrokeLayerHardness) {
    SculptScene scene(2, 2, true);
    REQUIRE(scene.ready);
    const Guid upper = scene.AddLayer(1.0f);
    REQUIRE(upper != Guid{});
    REQUIRE(StrokePaintRock(scene, upper, 2 * PartsQuads));
    TerrainSculptValues values = StrokeValues();
    values.usesLayerHardness = true;
    // 문턱이 0이면 뒤에 더하는 잡음도 0이다.
    values.erosionThreshold = 0;
    StrokeHardness hardness;
    TerrainSculptStroke stroke(TerrainSculptTool::Erosion, scene.guid, scene.base);
    UndoSink sink;
    auto without = StrokeOnce(scene, stroke, values, Vec2d(7.0, 7.0), false, sink);
    REQUIRE(!without);
    CHECK(without.Error() == ErrorCode::InvalidArgument);

    stroke.SetHardnessSource(&hardness);
    auto hard = StrokeOnce(scene, stroke, values, Vec2d(7.0, 7.0), false, sink);
    REQUIRE(hard);
    CHECK(hard.Value().IsEmpty());
    CHECK(sink.records.IsEmpty());
    CHECK(hardness.asked == 1);

    // 이 layer에는 칠이 없으므로 묻지 않고 깎는다.
    values.combinesLayers = false;
    auto alone = StrokeOnce(scene, stroke, values, Vec2d(7.0, 7.0), false, sink);
    REQUIRE(alone);
    CHECK(!alone.Value().IsEmpty());
    CHECK(hardness.asked == 1);
    sink.Undo(scene.GetWorld());

    values.combinesLayers = true;
    CHECK(scene.logs.ToolErrors() == 0);
    hardness.isKnown = false;
    auto unknown = StrokeOnce(scene, stroke, values, Vec2d(7.0, 7.0), false, sink);
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::NotFound);
    CHECK(sink.records.IsEmpty());
    CHECK(scene.logs.ToolErrors() == 1);

    // 단단함을 쓰지 않으면 묻지 않는다.
    values.usesLayerHardness = false;
    const int32 asked = hardness.asked;
    auto ignored = StrokeOnce(scene, stroke, values, Vec2d(7.0, 7.0), false, sink);
    REQUIRE(ignored);
    CHECK(!ignored.Value().IsEmpty());
    CHECK(hardness.asked == asked);
}

// 붓 아래에 없는 layer는 단단함을 읽지 못해도 침식을 막지 않는다.
TEST(Terrain_SculptStrokeSkipsFarLayers) {
    SculptScene scene(2, 2, true);
    REQUIRE(scene.ready);
    REQUIRE(StrokePaintRock(scene, scene.base, 3));
    TerrainSculptValues values = StrokeValues();
    values.usesLayerHardness = true;
    values.erosionThreshold = 0;
    StrokeHardness hardness;
    hardness.isKnown = false;
    TerrainSculptStroke stroke(TerrainSculptTool::Erosion, scene.guid, scene.base);
    stroke.SetHardnessSource(&hardness);
    UndoSink sink;
    auto away = StrokeOnce(scene, stroke, values, Vec2d(10.0, 10.0), false, sink);
    REQUIRE(away);
    CHECK(!away.Value().IsEmpty());
    CHECK(hardness.asked == 0);
    auto above = StrokeOnce(scene, stroke, values, Vec2d(3.0, 3.0), false, sink);
    REQUIRE(!above);
    CHECK(above.Error() == ErrorCode::NotFound);
    CHECK(hardness.asked == 1);
}

// 선택 영역 안만 바꾸고, 뒤집으면 밖만 바꾼다. usesRegion이 거짓이면 영역을 보지 않는다.
TEST(Terrain_SculptStrokeRegion) {
    SculptScene scene(2, 2, false);
    REQUIRE(scene.ready);
    TerrainSelection* selection = scene.Subsystem().FindSelection(scene.guid);
    REQUIRE(selection != nullptr);
    const float whole[] = {1.0f};
    REQUIRE(selection->WriteRegion(IntVec2(7, 7), IntVec2(7, 7), whole));
    TerrainSculptValues values = StrokeValues();
    TerrainSculptStroke stroke(TerrainSculptTool::Sculpt, scene.guid, scene.base);
    const auto apply = [&]() noexcept {
        UndoSink sink;
        auto applied = StrokeOnce(scene, stroke, values, Vec2d(7.0, 7.0), false, sink);
        CHECK(applied);
        const IntVec2 inside(7, 7);
        const IntVec2 outside(8, 7);
        const bool changesInside =
            scene.LayerHeight(scene.base, inside.x, inside.y) != StrokeNeutral;
        const bool changesOutside =
            scene.LayerHeight(scene.base, outside.x, outside.y) != StrokeNeutral;
        sink.Undo(scene.GetWorld());
        return (changesInside ? 1 : 0) + (changesOutside ? 2 : 0);
    };
    values.invertsRegion = false;
    CHECK(apply() == 1);
    values.invertsRegion = true;
    CHECK(apply() == 2);
    values.usesRegion = false;
    CHECK(apply() == 3);
}

// 침식과 Ramp의 설정도 범위로 자른다. 기본값은 이미 범위 안이다.
TEST(Terrain_SculptValuesClampErosion) {
    const TerrainSculptValues defaults;
    CHECK(defaults.IsValid());
    CHECK(defaults.Clamped() == defaults);
    TerrainSculptValues values;
    values.erosionThreshold = -1;
    values.erosionIterations = 0;
    values.erosionNoiseScale = 0.0f;
    values.rainAmount = 1000;
    values.sedimentCapacity = 0.0f;
    values.hydroIterations = 301;
    values.rainScale = 513.0f;
    values.hydroDetailScale = 1.0f;
    values.rampWidth = 0.0f;
    values.rampSideFalloff = 1.5f;
    CHECK(!values.IsValid());
    const TerrainSculptValues clamped = values.Clamped();
    CHECK(clamped.IsValid());
    CHECK(clamped.erosionThreshold == 0);
    CHECK(clamped.erosionIterations == 1);
    CHECK(clamped.erosionNoiseScale == 1.0f);
    CHECK(clamped.rainAmount == 512);
    CHECK(clamped.sedimentCapacity == 0.1f);
    CHECK(clamped.hydroIterations == 300);
    CHECK(clamped.rainScale == 512.0f);
    CHECK(clamped.hydroDetailScale == 0.99f);
    CHECK(clamped.rampWidth == 1.0f);
    CHECK(clamped.rampSideFalloff == 1.0f);
}

// World의 다른 편집이 진행 중이면 아무것도 바꾸지 않는다.
TEST(Terrain_SculptStrokeBusy) {
    SculptScene scene(1, 1, false);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid field = OpsLayerField("heightAlpha");
    REQUIRE(field != Guid{});
    const PathStep steps[] = {{field}};
    const ObjectHandle targets[] = {OpsFindLayer(world, scene.owner, scene.base)};
    REQUIRE(!targets[0].IsNull());
    const EditItem items[] = {
        {PropertyPath{Span<const PathStep>(steps)}, EditChangeKind::Interactive}};
    auto edit =
        InteractiveEdit::Begin(world.Objects(), world.Access(), {targets, items, EditOrigin::Tool});
    REQUIRE(edit);

    UndoSink sink;
    TerrainSculptStroke stroke(TerrainSculptTool::Sculpt, scene.guid, scene.base);
    auto busy = StrokeOnce(scene, stroke, StrokeValues(), Vec2d(3.0, 3.0), false, sink);
    REQUIRE(!busy);
    CHECK(busy.Error() == ErrorCode::Busy);
    CHECK(sink.records.IsEmpty());
    REQUIRE(edit.Value().Cancel());
    CHECK(scene.LayerHeight(scene.base, 3, 3) == StrokeNeutral);
    CHECK(StrokeOnce(scene, stroke, StrokeValues(), Vec2d(3.0, 3.0), false, sink));
}

// 잘못된 값, 없는 지형과 layer, 고칠 수 없는 layer는 아무것도 바꾸지 않는다.
TEST(Terrain_SculptStrokeRefuses) {
    SculptScene scene(1, 1, false);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    UndoSink sink;
    const auto failed = [&](TerrainSculptStroke stroke, const TerrainSculptValues& values,
                            ErrorCode expected) noexcept {
        auto applied = StrokeOnce(scene, stroke, values, Vec2d(3.0, 3.0), false, sink);
        return !applied && applied.Error() == expected && sink.records.IsEmpty() &&
               !scene.Subsystem().HasMergeRequests(scene.guid);
    };
    const TerrainSculptTool tool = TerrainSculptTool::Sculpt;
    TerrainSculptValues broken = StrokeValues();
    broken.brushRadius = 0.0f;
    CHECK(failed(TerrainSculptStroke(tool, scene.guid, scene.base), broken,
                 ErrorCode::InvalidArgument));
    broken = StrokeValues();
    broken.strength = math::Sqrt(-1.0f);
    CHECK(failed(TerrainSculptStroke(tool, scene.guid, scene.base), broken,
                 ErrorCode::InvalidArgument));
    broken = StrokeValues();
    broken.noiseScale = 0.5f;
    CHECK(failed(TerrainSculptStroke(tool, scene.guid, scene.base), broken,
                 ErrorCode::InvalidArgument));
    broken = StrokeValues();
    broken.rainScale = 0.0f;
    CHECK(failed(TerrainSculptStroke(tool, scene.guid, scene.base), broken,
                 ErrorCode::InvalidArgument));
    CHECK(failed(TerrainSculptStroke(tool, Guid{3, 4}, scene.base), StrokeValues(),
                 ErrorCode::NotFound));
    CHECK(failed(TerrainSculptStroke(tool, scene.guid, Guid{3, 4}), StrokeValues(),
                 ErrorCode::NotFound));

    const auto refusal = [&]() noexcept {
        auto checked = CheckTerrainToolLayer(world, scene.guid, scene.base);
        return checked ? checked.Value() : TerrainEditLayerRefusal::NoLayerInfo;
    };
    CHECK(refusal() == TerrainEditLayerRefusal::None);
    REQUIRE(SetTerrainEditLayerLocked(world, scene.owner, scene.base, true));
    CHECK(refusal() == TerrainEditLayerRefusal::Locked);
    CHECK(failed(TerrainSculptStroke(tool, scene.guid, scene.base), StrokeValues(),
                 ErrorCode::PermissionDenied));
    REQUIRE(SetTerrainEditLayerLocked(world, scene.owner, scene.base, false));
    REQUIRE(SetTerrainEditLayerVisible(world, scene.owner, scene.base, false));
    REQUIRE(PartsMerge(world, scene.guid));
    CHECK(refusal() == TerrainEditLayerRefusal::Hidden);
    CHECK(failed(TerrainSculptStroke(tool, scene.guid, scene.base), StrokeValues(),
                 ErrorCode::PermissionDenied));
    CHECK(scene.LayerHeight(scene.base, 3, 3) == StrokeNeutral);

    // 누르는 동안 다시 고칠 수 있게 되면 같은 누름이 이어진다.
    REQUIRE(SetTerrainEditLayerVisible(world, scene.owner, scene.base, true));
    TerrainSculptStroke stroke(tool, scene.guid, scene.base);
    REQUIRE(StrokeOnce(scene, stroke, StrokeValues(), Vec2d(3.0, 3.0), false, sink));
    CHECK(scene.LayerHeight(scene.base, 3, 3) > StrokeNeutral);
    CHECK(scene.logs.ToolErrors() == 0);
}

} // namespace rocks::test::terrain_sculpt_world::sculpt_stroke_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
