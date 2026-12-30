// 스크립트 brush의 단과 결과 행의 시험이다(Docs/Design/Terrain 18.5절 — 에디터 데이터 빌드): 단
// 모으기, 결과 적기, 행 맞추기, 저장된 결과와 임시 값을 병합 입력으로 펴기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/ScriptBrush/TerrainBrushStageInputs.h"
#include "../Private/World/TerrainWorldEditLayers.h"

#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/Merge/TerrainMerge.h>
#include <TerrainTools/Merge/TerrainWeightBlendMode.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageSet.h>
#include <TestSupport/Test.h>

#include "TerrainBrushStageTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::brush_stage_tests_file {

namespace {

constexpr TerrainMergeKind StageHeights = TerrainMergeKind::Heightmap;
constexpr TerrainMergeKind StageWeights = TerrainMergeKind::Weightmap;

// 지금 World의 단이다.
TerrainBrushStageSet StageCollect(BrushStageScene& stages) noexcept {
    World& world = stages.GetWorld();
    const TerrainInfo* const info = stages.scene.Subsystem().FindInfo(OpsTerrainGuid());
    Array<TerrainWorldEditLayer> layers(TerrainAllocator());
    CHECK(info != nullptr && ReadTerrainWorldEditLayers(world, *info, layers));
    if (info == nullptr) {
        return {};
    }

    auto set = TerrainBrushStageSet::Collect(world, *info, layers.View());
    CHECK(set);
    return set ? Move(set.Value()) : TerrainBrushStageSet{};
}

template <typename T, usize Count>
Array<T> StagePlane(const T (&values)[Count]) noexcept {
    Array<T> plane(TerrainAllocator());
    CHECK(plane.TryAppend(Span<const T>(values)));
    return plane;
}

template <typename T, usize Count>
bool StageSame(Span<const T> plane, const T (&values)[Count]) noexcept {
    bool isSame = plane.Size() == Count;
    for (usize index = 0; isSame && index < Count; ++index) {
        isSame = plane[index] == values[index];
    }

    return isSame;
}

} // namespace

// 단은 보이는 layer에서 무엇인가를 바꾸는 보이는 brush가 있을 때만 있다. 칠 layer는 brush들의
// 합이고 지형에 없는 이름은 건너뛴다.
TEST(TerrainTools_BrushStageCollect) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    CHECK(StageCollect(stages).Stages().IsEmpty());
    const ObjectHandle paint = stages.Attach(OpsBase, false, 2);
    const ObjectHandle height = stages.Attach(OpsBase, true, 1);
    const ObjectHandle hole = stages.Attach(OpsUpper, false);
    const auto changeLayer = [&](usize layer, auto&& change) noexcept {
        stages.scene.ChangeLayer(layer, change);
    };
    {
        // 바꾸는 것이 없는 brush는 들지 않는다.
        const TerrainBrushStageSet set = StageCollect(stages);
        REQUIRE(set.Stages().Size() == 1);
        REQUIRE(set.Stages()[0].brushes.Size() == 1);
        CHECK(set.Stages()[0].brushes[0] == height);
    }

    stages.Paint(paint, {"Grass", "Nowhere", "Sand", "Grass"});
    stages.Change(
        hole, [](TestTerrainBrush& brush) noexcept { CHECK(brush.SetAffectsVisibility(true)); });
    {
        const TerrainBrushStageSet set = StageCollect(stages);
        REQUIRE(set.Stages().Size() == 2);
        const TerrainBrushStage& base = set.Stages()[0];
        CHECK(base.layer == OpsLayerGuid(OpsBase) && base.changesHeights);
        REQUIRE(base.brushes.Size() == 2);
        CHECK(base.brushes[0] == height && base.brushes[1] == paint);
        REQUIRE(base.paintLayers.Size() == 2);
        CHECK(base.paintLayers[0] == OpsGrass && base.paintLayers[1] == OpsSand);
        const TerrainBrushStage* const upper = set.Find(OpsLayerGuid(OpsUpper));
        REQUIRE(upper != nullptr);
        CHECK(!upper->changesHeights && upper->paintLayers.Size() == 1);
        CHECK(upper->paintLayers[0] == EngineTerrainHoleLayerId);
        CHECK(set.Find(OpsLayerGuid(OpsSplines)) == nullptr);
    }

    // alpha 0은 그 종류의 brush를 끈다. 구멍은 weight alpha를 보지 않는다.
    changeLayer(OpsBase, [](TerrainEditLayer& layer) noexcept { layer.heightAlpha = 0.0f; });
    changeLayer(OpsUpper, [](TerrainEditLayer& layer) noexcept { layer.weightAlpha = 0.0f; });
    {
        const TerrainBrushStageSet set = StageCollect(stages);
        REQUIRE(set.Stages().Size() == 2);
        CHECK(!set.Stages()[0].changesHeights && set.Stages()[0].paintLayers.Size() == 2);
        CHECK(set.Stages()[0].brushes.Size() == 1);
        CHECK(set.Stages()[1].paintLayers.Size() == 1);
    }

    changeLayer(OpsBase, [](TerrainEditLayer& layer) noexcept { layer.weightAlpha = 0.0f; });
    CHECK(StageCollect(stages).Find(OpsLayerGuid(OpsBase)) == nullptr);
    changeLayer(OpsBase, [](TerrainEditLayer& layer) noexcept {
        // 0이 아닌 alpha는 크기를 보지 않는다.
        layer.heightAlpha = -0.25f;
        layer.weightAlpha = 0.25f;
    });
    CHECK(StageCollect(stages).Stages().Size() == 2);

    // 숨긴 layer와 숨긴 brush다.
    changeLayer(OpsBase, [](TerrainEditLayer& layer) noexcept { layer.visible = false; });
    CHECK(StageCollect(stages).Stages().Size() == 1);
    stages.Change(hole,
                  [](TestTerrainBrush& brush) noexcept { CHECK(brush.SetBrushVisible(false)); });
    CHECK(StageCollect(stages).Stages().IsEmpty());
}

// 높이의 결과를 적는다. 입력과 같으면 평면을 두지 않고, 병합이 쓰는 값이 달라질 때만 참이다.
TEST(TerrainTools_BrushStageStoresHeights) {
    const Guid low = OpsLayerGuid(OpsBase);
    const Guid high = OpsLayerGuid(OpsUpper);
    const uint16 first[] = {10, 20, 30};
    const uint16 second[] = {10, 25, 30};
    Array<TerrainBrushStageData> rows(TerrainAllocator());
    const auto store = [&](const Guid& layer, uint8 state, Array<uint16>&& input,
                           Array<uint16>&& output) noexcept {
        auto stored = StoreTerrainBrushHeights(rows, layer, BrushStageState(state), Move(input),
                                               Move(output));
        CHECK(stored);
        return stored && stored.Value();
    };
    CHECK(store(high, 1, StagePlane(first), StagePlane(second)));
    CHECK(store(low, 2, StagePlane(first), StagePlane(first)));
    REQUIRE(rows.Size() == 2);
    CHECK(rows[0].layer == low && rows[1].layer == high);
    CHECK(rows[0].heights.IsEmpty() && rows[0].inputHeights.IsEmpty());
    CHECK(rows[0].heightState == BrushStageState(2));
    CHECK(rows[0].heightInput == rows[1].heightInput);
    CHECK(StageSame<uint16>(rows[1].heights.View(), second));
    CHECK(StageSame<uint16>(rows[1].inputHeights.View(), first));

    // 같은 값이면 상태만 바뀐다. 낡아 있었으면 병합이 다시 적어야 한다.
    CHECK(!store(high, 3, StagePlane(first), StagePlane(second)));
    CHECK(rows[1].heightState == BrushStageState(3));
    rows[1].staleInputs = StageHeights | StageWeights;
    rows[1].staleStates = StageHeights;
    CHECK(store(high, 3, StagePlane(first), StagePlane(second)));
    CHECK(rows[1].staleInputs == StageWeights);
    CHECK(rows[1].staleStates == TerrainMergeKind::None);
    CHECK(store(high, 3, StagePlane(second), StagePlane(second)));
    CHECK(rows[1].heights.IsEmpty());

    const auto refuses = [&](const Guid& layer, uint8 state, Array<uint16>&& input,
                             Array<uint16>&& output) noexcept {
        auto stored = StoreTerrainBrushHeights(rows, layer, BrushStageState(state), Move(input),
                                               Move(output));
        return !stored && stored.Error() == ErrorCode::InvalidArgument && rows.Size() == 2;
    };
    const uint16 shorter[] = {1, 2};
    CHECK(refuses(Guid{}, 1, StagePlane(first), StagePlane(second)));
    CHECK(refuses(low, 0, StagePlane(first), StagePlane(second)));
    CHECK(refuses(low, 1, StagePlane(first), StagePlane(shorter)));
    CHECK(refuses(low, 1, Array<uint16>(TerrainAllocator()), Array<uint16>(TerrainAllocator())));
}

// weight의 결과를 적는다. 없는 칠 layer의 앞 결과는 지운다.
TEST(TerrainTools_BrushStageStoresWeights) {
    const Guid layer = OpsLayerGuid(OpsBase);
    Array<TerrainBrushStageData> rows(TerrainAllocator());
    const auto store = [&](uint8 state, Array<TerrainBrushStagePaintResult>&& results) noexcept {
        return StoreTerrainBrushWeights(rows, layer, BrushStageState(state), Move(results));
    };
    const auto list = [](const AssetId& first, uint8 firstOutput, const AssetId& second,
                         uint8 secondOutput) noexcept {
        Array<TerrainBrushStagePaintResult> results(TerrainAllocator());
        CHECK(results.TryPushBack(BrushStagePaint(first, 5, firstOutput)));
        CHECK(results.TryPushBack(BrushStagePaint(second, 5, secondOutput)));
        return results;
    };
    auto stored = store(1, list(OpsGrass, 9, OpsRock, 5));
    REQUIRE(stored && stored.Value());
    REQUIRE(rows.Size() == 1 && rows[0].weights.Size() == 2);
    const TerrainBrushStageWeights* const grass = rows[0].FindWeights(OpsGrass);
    const TerrainBrushStageWeights* const rock = rows[0].FindWeights(OpsRock);
    REQUIRE(grass != nullptr && rock != nullptr);
    CHECK(grass->weights.Size() == OpsVertices && grass->weights[7] == 9);
    CHECK(grass->inputWeights.Size() == OpsVertices && grass->inputWeights[7] == 5);
    CHECK(rock->weights.IsEmpty() && rock->inputWeights.IsEmpty());
    CHECK(rock->input == grass->input);

    stored = store(2, list(OpsGrass, 9, OpsRock, 5));
    CHECK(stored && !stored.Value() && rows[0].weightState == BrushStageState(2));
    stored = store(2, list(OpsGrass, 9, OpsSand, 6));
    CHECK(stored && stored.Value());
    CHECK(rows[0].FindWeights(OpsRock) == nullptr && rows[0].FindWeights(OpsSand) != nullptr);

    stored = store(2, list(OpsGrass, 9, OpsGrass, 6));
    CHECK(!stored && stored.Error() == ErrorCode::InvalidArgument);
    stored = store(2, list(OpsGrass, 9, AssetId{}, 6));
    CHECK(!stored && stored.Error() == ErrorCode::InvalidArgument);
    stored = store(0, list(OpsGrass, 9, OpsRock, 6));
    CHECK(!stored && stored.Error() == ErrorCode::InvalidArgument);
    CHECK(rows[0].FindWeights(OpsSand) != nullptr);
}

// 단이 생기고 없어지는 것을 행과 견주고, 병합 뒤에 행을 맞춘다. 높이와 weight는 따로다.
TEST(TerrainTools_BrushStageFollowsRows) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    const ObjectHandle brush = stages.Attach(OpsBase, true);
    stages.Paint(brush, {"Grass"});
    const Guid base = OpsLayerGuid(OpsBase);
    const TerrainBrushStageSet both = StageCollect(stages);
    Array<TerrainBrushStageData> rows(TerrainAllocator());
    CHECK(both.CompareRows(rows.View()) == (StageHeights | StageWeights));
    CHECK(!both.AreRowsCurrent(rows.View()));

    const TerrainBrushStageUse waiting{base, true};
    const TerrainBrushStageUse done{base, false};
    const auto update = [&](const TerrainBrushStageSet& set, TerrainMergeKind kind,
                            Span<const TerrainBrushStageUse> uses) noexcept {
        CHECK(set.UpdateRows(kind, uses, rows));
    };
    update(both, StageHeights, {&waiting, 1});
    REQUIRE(rows.Size() == 1);
    CHECK(rows[0].layer == base && rows[0].staleInputs == StageHeights);
    CHECK(both.CompareRows(rows.View()) == StageWeights);
    update(both, StageWeights, {&waiting, 1});
    CHECK(rows[0].staleInputs == (StageHeights | StageWeights));
    CHECK(both.CompareRows(rows.View()) == TerrainMergeKind::None);
    CHECK(!both.AreRowsCurrent(rows.View()));

    const uint16 flat[] = {1, 2};
    const uint16 raised[] = {3, 4};
    CHECK(StoreTerrainBrushHeights(rows, base, BrushStageState(1), StagePlane(flat),
                                   StagePlane(raised)));
    CHECK(!both.AreRowsCurrent(rows.View()));
    Array<TerrainBrushStagePaintResult> painted(TerrainAllocator());
    REQUIRE(painted.TryPushBack(BrushStagePaint(OpsGrass, 1, 2)));
    CHECK(StoreTerrainBrushWeights(rows, base, BrushStageState(2), Move(painted)));
    CHECK(both.AreRowsCurrent(rows.View()));
    update(both, StageHeights, {&waiting, 1});
    CHECK(!both.AreRowsCurrent(rows.View()));
    CHECK(rows[0].heights.Size() == 2);
    update(both, StageHeights, {&done, 1});
    CHECK(both.AreRowsCurrent(rows.View()));

    // 에디터가 적은 낡음은 병합이 풀지 않는다.
    rows[0].staleStates = StageHeights;
    update(both, StageHeights, {&done, 1});
    CHECK(rows[0].staleStates == StageHeights && !both.AreRowsCurrent(rows.View()));
    rows[0].staleStates = TerrainMergeKind::None;

    // brush가 weight만 바꾸게 되면 높이만 지운다. 떼면 행이 없어진다.
    stages.Change(brush,
                  [](TestTerrainBrush& value) noexcept { CHECK(value.SetAffectsHeight(false)); });
    const TerrainBrushStageSet paintOnly = StageCollect(stages);
    CHECK(paintOnly.CompareRows(rows.View()) == StageHeights);
    update(paintOnly, StageHeights, {});
    REQUIRE(rows.Size() == 1);
    CHECK(rows[0].heightState == ContentHash{} && rows[0].heightInput == ContentHash{});
    CHECK(rows[0].heights.IsEmpty() && rows[0].inputHeights.IsEmpty());
    CHECK(rows[0].FindWeights(OpsGrass) != nullptr);
    CHECK(paintOnly.AreRowsCurrent(rows.View()));
    const TerrainBrushStageSet none;
    CHECK(none.CompareRows(rows.View()) == StageWeights);
    CHECK(none.AreRowsCurrent(rows.View()));
    update(none, StageHeights, {});
    CHECK(rows.Size() == 1);
    update(none, StageWeights, {});
    CHECK(rows.IsEmpty());
}

// 결과를 만든 입력이면 저장된 높이 그대로이고, 아니면 입력이 달라진 만큼 옮겨 0–65535로 자른다.
// 그때의 입력을 모르면 저장된 높이다.
TEST(TerrainTools_BrushStageHeightInputs) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    REQUIRE(!stages.Attach(OpsBase, true).IsNull());
    const TerrainBrushStageSet set = StageCollect(stages);
    const Guid base = OpsLayerGuid(OpsBase);
    constexpr usize Count = 4;
    const uint16 before[Count] = {200, 64000, 32768, 40000};
    const uint16 output[Count] = {150, 65500, 33000, 40000};
    const uint16 moved[Count] = {20, 65000, 32768, 40100};
    const uint16 provisional[Count] = {0, 65535, 33000, 40100};
    Array<TerrainBrushStageData> rows(TerrainAllocator());
    TerrainBrushStageInputs brushes(&set);
    // 입력 하나를 병합에 넣고 단을 지난 뒤의 값이다.
    const auto expects = [&](const Guid& layer, const uint16(&input)[Count],
                             const uint16(&expected)[Count], usize uses, bool isStale) noexcept {
        Array<TerrainHeightMergeLayer> layers(TerrainAllocator());
        TerrainHeightMergeLayer source;
        source.heights = Span<const uint16>(input);
        uint16 merged[Count] = {};
        brushes.Begin(rows.View(), Count);
        const bool isMerged = layers.TryPushBack(source) && brushes.AddHeights(layer, layers) &&
                              TerrainMerge::MergeHeights(layers.View(), merged);
        return isMerged && StageSame<uint16>(merged, expected) &&
               brushes.HeightUses().Size() == uses && brushes.UsedStale() == isStale;
    };
    // 행이 없으면 입력 그대로다. 단이 없는 layer는 아무 일도 하지 않는다.
    CHECK(expects(base, before, before, 1, true));
    CHECK(expects(OpsLayerGuid(OpsUpper), before, before, 0, false));
    REQUIRE(StoreTerrainBrushHeights(rows, base, BrushStageState(1), StagePlane(before),
                                     StagePlane(output)));
    CHECK(expects(base, before, output, 1, false));
    CHECK(expects(base, moved, provisional, 1, true));
    rows[0].inputHeights.Clear();
    CHECK(expects(base, before, output, 1, false));
    CHECK(expects(base, moved, output, 1, true));

    // 입력과 같은 결과는 늘 입력이다.
    REQUIRE(StoreTerrainBrushHeights(rows, base, BrushStageState(1), StagePlane(before),
                                     StagePlane(before)));
    CHECK(expects(base, before, before, 1, false));
    CHECK(expects(base, moved, moved, 1, true));

    TerrainBrushStageInputs empty(nullptr);
    Array<TerrainHeightMergeLayer> layers(TerrainAllocator());
    empty.Begin(rows.View(), Count);
    CHECK(empty.AddHeights(base, layers) && layers.IsEmpty() && empty.HeightUses().IsEmpty());
}

// 칠 layer마다 저장된 weight나 임시 값을 Replace로 더한다. 결과가 없는 칠 layer는 그대로이고
// 낡았다.
TEST(TerrainTools_BrushStageWeightInputs) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    const ObjectHandle brush = stages.Attach(OpsBase, false);
    stages.Paint(brush, {"Grass", "Sand"});
    const TerrainBrushStageSet set = StageCollect(stages);
    const Guid base = OpsLayerGuid(OpsBase);
    constexpr usize Count = 2;
    const uint8 grassBefore[Count] = {100, 250};
    const uint8 grassOutput[Count] = {40, 253};
    const uint8 grassMoved[Count] = {50, 255};
    const uint8 rock[Count] = {7, 8};
    const AssetId ids[] = {OpsRock, OpsGrass, OpsSand};
    constexpr usize PaintCount = 3;
    TerrainPaintLayerBlend blends[PaintCount];
    for (usize paint = 0; paint < PaintCount; ++paint) {
        blends[paint].layerInfo = ids[paint];
    }

    Array<TerrainBrushStageData> rows(TerrainAllocator());
    TerrainBrushStageInputs brushes(&set);
    uint8 merged[PaintCount * Count] = {};
    const auto merge = [&](const uint8(&grass)[Count], usize idCount) noexcept {
        TerrainWeightMergePlane planes[PaintCount];
        planes[0].weights = Span<const uint8>(rock);
        planes[1].weights = Span<const uint8>(grass);
        TerrainWeightMergeLayer source;
        source.planes = Span<const TerrainWeightMergePlane>(planes, idCount);
        Array<TerrainWeightMergeLayer> layers(TerrainAllocator());
        brushes.Begin(rows.View(), Count);
        CHECK(layers.TryPushBack(source));
        const Span<const TerrainPaintLayerBlend> used(blends, idCount);
        auto added = brushes.AddWeights(base, used, Span<const AssetId>(ids, idCount), layers);
        if (!added) {
            return added.Error();
        }

        CHECK(TerrainMerge::MergeWeights(used, layers.View(), Count,
                                         Span<uint8>(merged, idCount * Count)));
        return ErrorCode::None;
    };
    const auto isMerged = [&](uint8 grass0, uint8 grass1, uint8 sand0, uint8 sand1) noexcept {
        return merged[0] == rock[0] && merged[1] == rock[1] && merged[2] == grass0 &&
               merged[3] == grass1 && merged[4] == sand0 && merged[5] == sand1;
    };
    Array<AssetId> paints(TerrainAllocator());
    CHECK(brushes.AddPaintLayers(base, paints) && paints.IsEmpty());
    REQUIRE(merge(grassBefore, PaintCount) == ErrorCode::None);
    CHECK(isMerged(100, 250, 0, 0) && brushes.UsedStale());
    REQUIRE(brushes.WeightUses().Size() == 1);

    // sand의 결과는 아직 없다.
    const auto store = [&](bool hasSand) noexcept {
        Array<TerrainBrushStagePaintResult> results(TerrainAllocator());
        TerrainBrushStagePaintResult grass;
        grass.layerInfo = OpsGrass;
        grass.input = StagePlane(grassBefore);
        grass.output = StagePlane(grassOutput);
        CHECK(results.TryPushBack(Move(grass)));
        if (hasSand) {
            const uint8 none[Count] = {0, 0};
            const uint8 some[Count] = {0, 60};
            TerrainBrushStagePaintResult sand;
            sand.layerInfo = OpsSand;
            sand.input = StagePlane(none);
            sand.output = StagePlane(some);
            CHECK(results.TryPushBack(Move(sand)));
        }

        CHECK(StoreTerrainBrushWeights(rows, base, BrushStageState(1), Move(results)));
    };
    store(false);
    REQUIRE(merge(grassBefore, PaintCount) == ErrorCode::None);
    CHECK(isMerged(40, 253, 0, 0) && brushes.UsedStale());
    store(true);
    brushes.Begin(rows.View(), Count);
    CHECK(paints.TryPushBack(OpsSand));
    CHECK(brushes.AddPaintLayers(base, paints));
    REQUIRE(paints.Size() == 2);
    CHECK(paints[0] == OpsSand && paints[1] == OpsGrass);
    REQUIRE(merge(grassBefore, PaintCount) == ErrorCode::None);
    CHECK(isMerged(40, 253, 0, 60) && !brushes.UsedStale());
    REQUIRE(merge(grassMoved, PaintCount) == ErrorCode::None);
    CHECK(isMerged(0, 255, 0, 60) && brushes.UsedStale());
    for (TerrainBrushStageWeights& entry : rows[0].weights) {
        entry.inputWeights.Clear();
    }

    REQUIRE(merge(grassMoved, PaintCount) == ErrorCode::None);
    CHECK(isMerged(40, 253, 0, 60) && brushes.UsedStale());
    // 결과가 있는 sand가 ids에서 빠졌다.
    CHECK(merge(grassBefore, PaintCount - 1) == ErrorCode::InvalidArgument);
}

} // namespace rocks::test::terrain_edit_layer_ops::brush_stage_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
