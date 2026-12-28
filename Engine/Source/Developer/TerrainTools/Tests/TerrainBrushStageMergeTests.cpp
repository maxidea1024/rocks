// 스크립트 brush의 결과를 넣은 병합과 읽기의 시험이다(Docs/Design/Terrain 18.5절, 18.9절 — 에디터
// 데이터 빌드): 저장된 결과와 낡은 결과, brush를 끄거나 떼기, weight, 합성 읽기와 조각, 패치,
// Collapse와 크기 바꾸기의 거절. 그리는 일은 StoreHeights와 StoreWeights가 대신한다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/Patch/TerrainPatchBase.h"

#include <Base/InitializerList.h>
#include <Core/Math/Rect.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainTools/Patch/TerrainPatch.h>
#include <TerrainTools/Sculpt/TerrainLayerHeights.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TerrainTools/World/TerrainResize.h>
#include <TerrainTools/World/TerrainResizeMode.h>
#include <TerrainTools/World/TerrainResizeOps.h>
#include <TestSupport/Test.h>

#include "TerrainBrushStageTestSupport.h"
#include "TerrainPatchTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::brush_stage_merge_tests_file {

namespace {

constexpr TerrainMergeKind StageHeights = TerrainMergeKind::Heightmap;

// brush의 모양이다: 정점마다 다르고 앞 값에 더한다.
uint16 StageRaise(usize vertex, uint16 input) noexcept {
    return static_cast<uint16>(input + 40 + vertex % 7);
}

// heights가 Base의 높이에 StageRaise와 offset을 더한 것인지다.
bool StageIsRaised(const Array<uint16>& heights, int32 offset) noexcept {
    bool isSame = heights.Size() == OpsVertices;
    for (usize index = 0; isSame && index < heights.Size(); ++index) {
        isSame = static_cast<int32>(heights[index]) ==
                 static_cast<int32>(StageRaise(index, OpsBaseHeight)) + offset;
    }

    return isSame;
}

bool StageIsFlat(const Array<uint16>& heights, int32 height) noexcept {
    bool isSame = heights.Size() == OpsVertices;
    for (usize index = 0; isSame && index < heights.Size(); ++index) {
        isSame = static_cast<int32>(heights[index]) == height;
    }

    return isSame;
}

TerrainEditLayerRefusal StageCollapseAll(BrushStageScene& stages) noexcept {
    return OpsRefusal(
        [&] { return CanCollapseAllTerrainEditLayers(stages.GetWorld(), stages.scene.owner); });
}

} // namespace

// 결과가 없으면 입력 그대로이고 낡았다고 적는다. 결과를 적으면 그 layer 바로 뒤에 들어가고 위
// layer가 그 위에 섞인다.
TEST(TerrainTools_BrushStageMergesResult) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    REQUIRE(!stages.Attach(OpsBase, true).IsNull());
    CHECK(StageCollapseAll(stages) == TerrainEditLayerRefusal::BrushesUpdating);
    stages.Process();
    CHECK(StageIsFlat(stages.Merged(), OpsBaseHeight + BrushStageUpperOffset));
    CHECK(stages.HasOneRow(OpsBase, StageHeights));
    CHECK(StageCollapseAll(stages) == TerrainEditLayerRefusal::BrushesUpdating);

    CHECK(stages.StoreHeights(OpsBase, 1, StageRaise));
    stages.Process();
    CHECK(StageIsRaised(stages.Merged(), BrushStageUpperOffset));
    CHECK(stages.HasOneRow(OpsBase, TerrainMergeKind::None));
    CHECK(StageCollapseAll(stages) == TerrainEditLayerRefusal::None);
    CHECK(!stages.StoreHeights(OpsBase, 1, StageRaise));

    // 위 layer는 이 brush의 입력이 아니다.
    stages.SetHeight(OpsUpper, 3, TerrainHeightCodec::DefaultHeight);
    stages.Process();
    CHECK(stages.HasOneRow(OpsBase, TerrainMergeKind::None));
    CHECK(stages.Merged()[3] == StageRaise(3, OpsBaseHeight));
    stages.SetHeight(OpsUpper, 3, OpsUpperHeight);

    // 입력이 바뀌면 다시 그릴 때까지 결과를 옮겨 쓴다. 더하는 모양이므로 맞는 값과 같다.
    stages.SetHeight(OpsBase, 3, OpsBaseHeight + 11);
    stages.Process();
    CHECK(stages.HasOneRow(OpsBase, StageHeights));
    CHECK(stages.Merged()[3] ==
          StageRaise(3, OpsBaseHeight + 11) + static_cast<uint16>(BrushStageUpperOffset));
    CHECK(StageCollapseAll(stages) == TerrainEditLayerRefusal::BrushesUpdating);

    // 되돌리면 저장된 결과가 다시 맞는다.
    stages.SetHeight(OpsBase, 3, OpsBaseHeight);
    stages.Process();
    CHECK(StageIsRaised(stages.Merged(), BrushStageUpperOffset));
    CHECK(stages.HasOneRow(OpsBase, TerrainMergeKind::None));
}

// 레벨을 다시 열면 결과를 만든 입력을 모른다. 입력이 바뀌면 저장된 결과를 그대로 쓴다.
TEST(TerrainTools_BrushStageMergesReopened) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    REQUIRE(!stages.Attach(OpsBase, true).IsNull());
    REQUIRE(stages.StoreHeights(OpsBase, 1, StageRaise));
    stages.Rows(stages.scene.component, [](Array<TerrainBrushStageData>& rows) noexcept {
        REQUIRE(rows.Size() == 1);
        rows[0].inputHeights.Clear();
    });
    stages.Process();
    CHECK(StageIsRaised(stages.Merged(), BrushStageUpperOffset));
    CHECK(stages.HasOneRow(OpsBase, TerrainMergeKind::None));
    stages.SetHeight(OpsBase, 3, OpsBaseHeight + 11);
    stages.Process();
    CHECK(StageIsRaised(stages.Merged(), BrushStageUpperOffset));
    CHECK(stages.HasOneRow(OpsBase, StageHeights));
}

// brush나 layer를 숨기거나 alpha를 0으로 하거나 brush를 없애면 결과가 빠지고 행이 없어진다.
TEST(TerrainTools_BrushStageMergeDropsResult) {
    for (usize way = 0; way < 4; ++way) {
        BrushStageScene stages;
        REQUIRE(stages.scene.ready);
        const ObjectHandle brush = stages.Attach(OpsBase, true);
        REQUIRE(stages.StoreHeights(OpsBase, 1, StageRaise));
        stages.Process();
        REQUIRE(StageIsRaised(stages.Merged(), BrushStageUpperOffset));
        int32 expected = OpsBaseHeight + BrushStageUpperOffset;
        if (way == 0) {
            stages.Change(brush, [](TestTerrainBrush& value) noexcept {
                CHECK(value.SetBrushVisible(false));
            });
        } else if (way == 1) {
            stages.scene.ChangeLayer(
                OpsBase, [](TerrainEditLayer& layer) noexcept { layer.visible = false; });
            expected = OpsUpperHeight;
        } else if (way == 2) {
            stages.scene.ChangeLayer(
                OpsBase, [](TerrainEditLayer& layer) noexcept { layer.heightAlpha = 0.0f; });
            expected = OpsUpperHeight;
        } else {
            REQUIRE(stages.GetWorld().DestroyActor(brush));
            REQUIRE(stages.GetWorld().Settle());
        }

        stages.Process();
        CHECK(StageIsFlat(stages.Merged(), expected));
        CHECK(stages.RowCount() == 0);
        CHECK(StageCollapseAll(stages) == TerrainEditLayerRefusal::None);
    }
}

// 결과의 weight가 그 layer까지의 값을 바꾸고 위 layer가 더한다. 데이터에 없던 칠 layer도 생기고,
// 바꾸지 않은 칠 layer와 구멍은 그대로다.
TEST(TerrainTools_BrushStageMergesWeights) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    World& world = stages.GetWorld();
    stages.Process();
    const int32 rock = OpsMergedWeight(world, OpsRock);
    const int32 hole = OpsMergedWeight(world, EngineTerrainHoleLayerId);
    CHECK(rock > 0 && hole == OpsHoleWeight);
    CHECK(OpsMergedWeight(world, OpsGrass) == 255);
    const ObjectHandle brush = stages.Attach(OpsBase, false);
    stages.Paint(brush, {"Grass", "Sand"});
    stages.Process();
    CHECK(stages.HasOneRow(OpsBase, TerrainMergeKind::Weightmap));
    CHECK(OpsMergedWeight(world, OpsGrass) == 255 && OpsMergedWeight(world, OpsSand) == 0);

    REQUIRE(stages.StoreWeights(
        OpsBase, 1,
        {BrushStagePaint(OpsGrass, OpsGrassWeight, 20), BrushStagePaint(OpsSand, 0, 30)}));
    stages.Process();
    CHECK(stages.HasOneRow(OpsBase, TerrainMergeKind::None));
    CHECK(OpsMergedWeight(world, OpsGrass) == 20 + OpsGrassWeight);
    CHECK(OpsMergedWeight(world, OpsSand) == 30);
    CHECK(OpsMergedWeight(world, OpsRock) == rock);
    CHECK(OpsMergedWeight(world, EngineTerrainHoleLayerId) == hole);
    CHECK(StageIsFlat(stages.Merged(), OpsBaseHeight + BrushStageUpperOffset));

    // 입력이 10 줄었다.
    stages.ChangeData(OpsBase, [](TerrainEditLayerData& data) noexcept {
        REQUIRE(data.weights.Size() == 1);
        for (uint8& value : data.weights[0].weights) {
            value = OpsGrassWeight - 10;
        }
    });
    stages.Process();
    CHECK(OpsMergedWeight(world, OpsGrass) == 10 + OpsGrassWeight);
    CHECK(stages.HasOneRow(OpsBase, TerrainMergeKind::Weightmap));

    // 구멍은 늘 더하기로 섞이지만 결과는 바꾼다. Upper의 구멍을 메운다.
    stages.Change(brush, [](TestTerrainBrush& value) noexcept {
        CHECK(value.SetAffectsWeights(false));
        CHECK(value.SetAffectsVisibility(true));
        CHECK(value.SetEditLayer(OpsLayerGuid(OpsUpper)));
    });
    REQUIRE(stages.StoreWeights(OpsUpper, 1,
                                {BrushStagePaint(EngineTerrainHoleLayerId, OpsHoleWeight, 0)}));
    stages.Process();
    CHECK(stages.HasOneRow(OpsUpper, TerrainMergeKind::None));
    CHECK(OpsMergedWeight(world, EngineTerrainHoleLayerId) == 0);
    CHECK(OpsMergedWeight(world, OpsSand) == 0);
}

// component마다 따로다. region의 component는 제 결과를 쓴다.
TEST(TerrainTools_BrushStageRowsPerComponent) {
    BrushStageScene stages(true);
    REQUIRE(stages.scene.ready);
    REQUIRE(!stages.Attach(OpsBase, true).IsNull());
    stages.Process();
    REQUIRE(stages.StoreHeights(OpsBase, 1, StageRaise));
    stages.Process();
    CHECK(StageIsRaised(stages.Merged(), BrushStageUpperOffset));
    // 다른 component가 아직이다.
    CHECK(StageCollapseAll(stages) == TerrainEditLayerRefusal::BrushesUpdating);
    stages.Rows(stages.scene.regionComponent, [](Array<TerrainBrushStageData>& rows) noexcept {
        REQUIRE(rows.Size() == 1);
        CHECK(rows[0].heightState == ContentHash{} && rows[0].staleInputs == StageHeights);
    });
}

// 합성 읽기의 끝: 그 layer를 고치는 도구는 brush 앞의 값을, 위 layer는 brush 뒤의 값을 본다.
TEST(TerrainTools_BrushStageCombinedReads) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    REQUIRE(!stages.Attach(OpsBase, true).IsNull());
    REQUIRE(stages.StoreHeights(OpsBase, 1, StageRaise));
    CHECK(StageIsFlat(stages.Combined(OpsBase), OpsBaseHeight));
    CHECK(StageIsRaised(stages.Combined(OpsBase, TerrainCombinedEnd::LayerResult), 0));
    CHECK(StageIsRaised(stages.Combined(OpsSplines), 0));
    CHECK(StageIsRaised(stages.Combined(OpsUpper), BrushStageUpperOffset));
    CHECK(StageIsRaised(stages.Combined(OpsUpper, TerrainCombinedEnd::LayerResult),
                        BrushStageUpperOffset));
}

// brush가 있는 지형을 합성으로 조각한다. 고친 만큼만 layer에 남고 되풀이해도 밀리지 않는다.
TEST(TerrainTools_BrushStageSculptKeepsBrush) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    REQUIRE(!stages.Attach(OpsBase, true).IsNull());
    REQUIRE(stages.StoreHeights(OpsBase, 1, StageRaise));
    const IntRect rect(IntVec2(0, 0), IntVec2(6, 4));
    const IntVec2 vertex(3, 2);
    constexpr usize Vertex = static_cast<usize>(2) * OpsSide + 3;
    TerrainDiscardChangeSink sink;
    for (const usize layer : {OpsUpper, OpsBase}) {
        const TerrainEditLayerData before = stages.scene.Entry(stages.scene.component, layer);
        for (int32 round = 0; round < 3; ++round) {
            auto edit = TerrainWorldEdit::Open(stages.GetWorld(), OpsTerrainGuid(), sink);
            REQUIRE(edit);
            auto heights = TerrainLayerHeights::Read(edit.Value(), OpsLayerGuid(layer), rect, true);
            REQUIRE(heights);
            uint16& height = heights.Value().Grid().At(vertex.x, vertex.y);
            height = static_cast<uint16>(height + 50);
            REQUIRE(heights.Value().Write(edit.Value()));
        }

        const TerrainEditLayerData after = stages.scene.Entry(stages.scene.component, layer);
        usize changed = 0;
        for (usize index = 0; index < OpsVertices; ++index) {
            changed += before.heights[index] != after.heights[index] ? 1 : 0;
        }

        CHECK(changed == 1);
        CHECK(after.heights[Vertex] == before.heights[Vertex] + 150);
    }
}

// 위의 패치 layer는 brush의 결과 위에 섞이고, 패치에 담는 땅도 그 결과다.
TEST(TerrainTools_BrushStageUnderPatches) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    PatchPlacer patches(stages.scene);
    REQUIRE(patches.Prepare());
    const ObjectHandle brush = stages.Attach(OpsBase, true);
    stages.Paint(brush, {"Grass"});
    REQUIRE(stages.StoreHeights(OpsBase, 1, StageRaise));
    REQUIRE(stages.StoreWeights(OpsBase, 1, {BrushStagePaint(OpsGrass, OpsGrassWeight, 20)}));
    TerrainPatch place;
    place.layer = patches.layer;
    constexpr int32 Side = 4;
    // texel의 가운데가 정점이다.
    const TerrainPatchBaseRequest request{
        .place = place,
        .uv = {Vec2d(0.125, 0.125), Vec2d(0.25, 0.0), Vec2d(0.0, 0.25)},
        .size = IntVec2(Side, Side),
        .readsHeights = true,
        .paintLayers = Span<const AssetId>(&OpsGrass, 1)};
    OpsPaintTable paintLayers;
    auto base = ReadTerrainPatchBase(stages.GetWorld(), OpsTerrainGuid(), request, paintLayers);
    REQUIRE(base && base.Value().weights.Size() == 1);
    for (int32 y = 0; y < Side; ++y) {
        for (int32 x = 0; x < Side; ++x) {
            const usize texel = static_cast<usize>(y * Side + x);
            const usize vertex = static_cast<usize>(y * OpsSide + x);
            CHECK(base.Value().heights[texel] ==
                  static_cast<float>(StageRaise(vertex, OpsBaseHeight) + BrushStageUpperOffset));
            CHECK(base.Value().weights[0][texel] == 20 + OpsGrassWeight);
        }
    }

    REQUIRE(!patches.Add(PatchPlan{}).IsNull());
    stages.Process();
    const Array<uint16> merged = stages.Merged();
    const usize center = static_cast<usize>(20) * OpsSide + 20;
    CHECK(PatchNear(merged[center], PatchHigh));
    CHECK(merged[0] == StageRaise(0, OpsBaseHeight) + static_cast<uint16>(BrushStageUpperOffset));
}

// brush가 붙은 layer는 합치지 못한다(숨긴 brush도). 잠김이 먼저다.
TEST(TerrainTools_BrushStageRefusesCollapse) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    World& world = stages.GetWorld();
    TerrainDiscardChangeSink sink;
    REQUIRE(DeleteTerrainEditLayer(world, stages.scene.owner, OpsLayerGuid(OpsSplines), sink));
    const Guid upper = OpsLayerGuid(OpsUpper);
    const auto refusal = [&]() noexcept {
        return OpsRefusal(
            [&] { return CanCollapseTerrainEditLayer(world, stages.scene.owner, upper); });
    };
    CHECK(refusal() == TerrainEditLayerRefusal::None);
    const ObjectHandle low = stages.Attach(OpsBase, true);
    CHECK(refusal() == TerrainEditLayerRefusal::BottomHasBrushes);
    const ObjectHandle high = stages.Attach(OpsUpper, true);
    CHECK(refusal() == TerrainEditLayerRefusal::TopHasBrushes);
    stages.Change(high,
                  [](TestTerrainBrush& value) noexcept { CHECK(value.SetBrushVisible(false)); });
    CHECK(refusal() == TerrainEditLayerRefusal::TopHasBrushes);
    stages.scene.SetLocked(OpsBase, true);
    CHECK(refusal() == TerrainEditLayerRefusal::BottomLocked);
    stages.scene.SetLocked(OpsBase, false);
    CHECK(stages.scene.logs.ToolWarnings() == 0);

    OpsPaintTable paintLayers;
    const TerrainEditLayerData before = stages.scene.Entry(stages.scene.component, OpsBase);
    for (usize step = 0; step < 2; ++step) {
        auto collapsed =
            CollapseTerrainEditLayer(world, stages.scene.owner, upper, paintLayers, sink);
        CHECK(!collapsed && collapsed.Error() == ErrorCode::InvalidArgument);
        CHECK(stages.scene.logs.ToolWarnings() == step + 1);
        CHECK(OpsSameEntry(stages.scene.Entry(stages.scene.component, OpsBase), before));
        REQUIRE(TerrainScriptBrushBinding::Detach(world, high));
    }

    REQUIRE(TerrainScriptBrushBinding::Detach(world, low));
    CHECK(refusal() == TerrainEditLayerRefusal::None);
    CHECK(CollapseTerrainEditLayer(world, stages.scene.owner, upper, paintLayers, sink));
}

// Collapse All은 맞는 결과를 남는 layer에 굽고 brush를 뗀다. 결과가 낡으면 거절한다: 병합 전이라
// 행이 아직 모르는 낡음도 본다.
TEST(TerrainTools_BrushStageCollapseAll) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    World& world = stages.GetWorld();
    const ObjectHandle brush = stages.Attach(OpsBase, true);
    stages.Paint(brush, {"Grass", "Sand"});
    const ObjectHandle hidden = stages.Attach(OpsUpper, true);
    stages.Change(hidden,
                  [](TestTerrainBrush& value) noexcept { CHECK(value.SetBrushVisible(false)); });
    REQUIRE(stages.StoreHeights(OpsBase, 1, StageRaise));
    REQUIRE(stages.StoreWeights(
        OpsBase, 1,
        {BrushStagePaint(OpsGrass, OpsGrassWeight, 20), BrushStagePaint(OpsSand, 0, 30)}));
    stages.Process();
    REQUIRE(StageCollapseAll(stages) == TerrainEditLayerRefusal::None);

    OpsPaintTable paintLayers;
    TerrainDiscardChangeSink sink;
    stages.SetHeight(OpsBase, 3, OpsBaseHeight + 11);
    CHECK(StageCollapseAll(stages) == TerrainEditLayerRefusal::None);
    for (usize step = 0; step < 2; ++step) {
        auto refused = CollapseAllTerrainEditLayers(world, stages.scene.owner, paintLayers, sink);
        CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
        CHECK(stages.scene.logs.ToolWarnings() == step + 1);
        CHECK(stages.Problem(brush) == TerrainScriptBrushProblem::None);
        CHECK(stages.scene.Entry(stages.scene.component, OpsBase).heights[3] == OpsBaseHeight + 11);
        stages.Process();
        CHECK(StageCollapseAll(stages) == TerrainEditLayerRefusal::BrushesUpdating);
    }

    stages.SetHeight(OpsBase, 3, OpsBaseHeight);
    stages.Process();
    const Array<uint16> before = stages.Merged();
    REQUIRE(StageIsRaised(before, BrushStageUpperOffset));
    REQUIRE(CollapseAllTerrainEditLayers(world, stages.scene.owner, paintLayers, sink));
    CHECK(stages.Problem(brush) == TerrainScriptBrushProblem::Unbound);
    // 숨긴 brush는 떼여도 알리지 않는다.
    CHECK((stages.TerrainOf(hidden).IsNull() && stages.LayerOf(hidden) == Guid{}));
    CHECK(OpsSameHeights(stages.scene.Entry(stages.scene.component, OpsBase).heights, before));
    // 한 번 더 넣지 않는다.
    stages.Process();
    CHECK(OpsSameHeights(stages.Merged(), before));
    CHECK(OpsMergedWeight(world, OpsGrass) == 20 + OpsGrassWeight);
    CHECK(OpsMergedWeight(world, OpsSand) == 30);
    CHECK(stages.RowCount() == 0);
}

// 크기 바꾸기는 brush가 다 그려질 때까지 거절한다. 아무것도 바꾸지 않는다.
TEST(TerrainTools_BrushStageRefusesResize) {
    BrushStageScene stages;
    REQUIRE(stages.scene.ready);
    const TerrainResize resize{
        .subsectionSizeQuads = 31, .numSubsections = 1, .mode = TerrainResizeMode::Expand};
    const auto refusal = [&]() noexcept {
        auto checked = CheckTerrainResize(stages.GetWorld(), OpsTerrainGuid(), resize);
        CHECK(checked);
        return checked ? checked.Value() : TerrainResizeRefusal::Empty;
    };
    CHECK(refusal() == TerrainResizeRefusal::None);
    REQUIRE(!stages.Attach(OpsBase, true).IsNull());
    CHECK(refusal() == TerrainResizeRefusal::BrushesUpdating);
    TerrainDiscardChangeSink sink;
    CHECK(!ResizeTerrain(stages.GetWorld(), OpsTerrainGuid(), resize, sink));
    CHECK(stages.scene.Subsystem().FindInfo(OpsTerrainGuid()) != nullptr);
    REQUIRE(stages.StoreHeights(OpsBase, 1, StageRaise));
    CHECK(refusal() == TerrainResizeRefusal::None);
}

} // namespace rocks::test::terrain_edit_layer_ops::brush_stage_merge_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
