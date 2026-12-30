// edit layer Clear 시험이다(Docs/Design/Terrain 10장 TN2d2b1 — 에디터 데이터 빌드): 거부와 이유 글,
// 대상 마커마다 지운 항목, 주인·region component, 항목 바꿔 넣기 기록과 되돌리기·다시 적용, sink
// 실패, 예산 Warning, 병합 예약 종류, 처리한 병합 weight, 변화 없는 길의 Busy.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <TestSupport/Test.h>

#include "TerrainEditLayerOpsTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::clear_tests_file {

// Clear 질의는 UE CanEditLayer 순서(숨김, 잠김, spline 전용, 편집 도구 미지원)이고, 칠 layer
// 하나는 그 뒤 layer info를 본다. 로그가 없다.
TEST(Terrain_EditLayerOpsClearQueries) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle terrain = scene.owner;
    const Guid splines = OpsLayerGuid(OpsSplines);
    const Guid upper = OpsLayerGuid(OpsUpper);
    const auto clear = [&](const Guid& layer) noexcept {
        return OpsRefusal([&] { return CanClearTerrainEditLayer(world, terrain, layer); });
    };
    const auto clearPaint = [&](const Guid& layer, const AssetId& paint) noexcept {
        return OpsRefusal(
            [&] { return CanClearTerrainEditLayerPaintLayer(world, terrain, layer, paint); });
    };

    CHECK(clear(upper) == TerrainEditLayerRefusal::None);
    CHECK(clearPaint(upper, OpsGrass) == TerrainEditLayerRefusal::None);
    CHECK(clearPaint(upper, EngineTerrainHoleLayerId) == TerrainEditLayerRefusal::None);
    CHECK(clearPaint(upper, AssetId{}) == TerrainEditLayerRefusal::NoLayerInfo);
    CHECK(clear(splines) == TerrainEditLayerRefusal::ReservedForSplines);
    // layer 쪽 거부가 layer info보다 먼저다.
    CHECK(clearPaint(splines, AssetId{}) == TerrainEditLayerRefusal::ReservedForSplines);

    scene.SetLocked(OpsUpper, true);
    CHECK(clear(upper) == TerrainEditLayerRefusal::Locked);
    // 숨김이 잠금보다 먼저다.
    scene.ChangeLayer(OpsUpper, [](TerrainEditLayer& layer) noexcept { layer.visible = false; });
    CHECK(clear(upper) == TerrainEditLayerRefusal::Hidden);
    CHECK(clearPaint(upper, OpsGrass) == TerrainEditLayerRefusal::Hidden);
    scene.SetLocked(OpsSplines, true);
    CHECK(clear(splines) == TerrainEditLayerRefusal::Locked);

    auto missing = CanClearTerrainEditLayer(world, terrain, OpsMissingGuid());
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// Clear 거부는 Warning 하나(UE 이유 글)와 InvalidArgument, 빈·모르는 대상 마커는 Error다. 아무것도
// 바꾸지 않고 기록·예약도 없다.
TEST(Terrain_EditLayerOpsClearRefusals) {
    OpsScene scene(OpsLayerCount, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle terrain = scene.owner;
    const Guid splines = OpsLayerGuid(OpsSplines);
    const Guid upper = OpsLayerGuid(OpsUpper);
    const TerrainEditLayerData before = scene.Entry(scene.component, OpsUpper);
    OpsRecordingSink sink;
    uint32 warnings = 0;
    uint32 errors = 0;
    const auto refused = [&](const Result<bool>& result, const char* reason) noexcept {
        REQUIRE(!result);
        CHECK(result.Error() == ErrorCode::InvalidArgument);
        const bool warning = reason != nullptr;
        warnings += warning ? 1 : 0;
        errors += warning ? 0 : 1;
        CHECK(scene.logs.ToolWarnings() == warnings);
        CHECK(scene.logs.ToolErrors() == errors);
        if (warning) {
            CHECK(OpsWarned(scene.logs, reason));
        }
    };

    refused(ClearTerrainEditLayer(world, terrain, splines, TerrainEditLayerClearTargets::Heightmap,
                                  sink),
            "This layer is reserved for terrain splines. (terrain ");
    refused(ClearTerrainEditLayerPaintLayer(world, terrain, upper, AssetId{}, sink),
            "This layer has no layer info assigned yet. You must create or assign a layer info "
            "before you can paint this layer. (terrain ");
    refused(ClearTerrainEditLayer(world, terrain, upper, TerrainEditLayerClearTargets::None, sink),
            nullptr);
    refused(ClearTerrainEditLayer(world, terrain, upper,
                                  static_cast<TerrainEditLayerClearTargets>(OpsUnknownClearTarget),
                                  sink),
            nullptr);

    scene.SetLocked(OpsUpper, true);
    refused(
        ClearTerrainEditLayer(world, terrain, upper, TerrainEditLayerClearTargets::Weightmap, sink),
        "This layer is locked. You must unlock it before you can work on this layer. (terrain ");
    scene.ChangeLayer(OpsUpper, [](TerrainEditLayer& layer) noexcept { layer.visible = false; });
    refused(ClearTerrainEditLayerPaintLayer(world, terrain, upper, OpsGrass, sink),
            "Painting or sculpting in a hidden layer is not allowed. (terrain ");

    CHECK(OpsSameEntry(scene.Entry(scene.component, OpsUpper), before));
    CHECK(sink.entries.IsEmpty());
    CHECK(!scene.HasMerge());
}

// 대상 마커마다 지운 항목: 칠 layer 하나는 그 평면만(alpha 평면 포함, 구멍 layer도), Weightmap은
// 구멍 아닌 평면, Heightmap은 높이만 32768, Visibility는 구멍 평면만. 높이·height alpha·남은 평면은
// byte 그대로고, 주인·region component 모두 바뀌며 다른 layer와 빼기 마커는 그대로다. 이미
// 지워졌으면 변화·기록·예약이 없다.
TEST(Terrain_EditLayerOpsClearTargets) {
    OpsScene scene(OpsLayerCount, true, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle terrain = scene.owner;
    const Guid upper = OpsLayerGuid(OpsUpper);
    const ObjectHandle components[OpsClearComponents] = {scene.component, scene.regionComponent};
    for (const ObjectHandle target : components) {
        OpsSetHeightAlpha(world, target, OpsUpper, OpsUpperHeightAlpha);
    }

    const TerrainEditLayerData baseBefore[OpsClearComponents] = {
        scene.Entry(scene.component, OpsBase), scene.Entry(scene.regionComponent, OpsBase)};
    TerrainEditLayerData expected[OpsClearComponents] = {
        scene.Entry(scene.component, OpsUpper), scene.Entry(scene.regionComponent, OpsUpper)};
    const auto matches = [&]() noexcept {
        for (usize index = 0; index < OpsClearComponents; ++index) {
            CHECK(OpsSameEntry(scene.Entry(components[index], OpsUpper), expected[index]));
        }
    };

    REQUIRE(SetTerrainEditLayerSubtractive(world, terrain, upper, OpsRock, true));
    CHECK(scene.TakeFullMerge());

    // 칠 layer 하나(alpha 평면이 있는 rock): 그 평면만 빼고 weight 병합만 예약한다. 없는 평면이면
    // 변화 없음.
    OpsRecordingSink sink;
    auto rock = ClearTerrainEditLayerPaintLayer(world, terrain, upper, OpsRock, sink);
    REQUIRE(rock);
    CHECK(rock.Value());
    CHECK(scene.TakeMergeKinds() == TerrainMergeKind::Weightmap);
    for (TerrainEditLayerData& entry : expected) {
        entry = OpsWithoutWeights(entry, OpsRock);
    }

    matches();
    auto absent = ClearTerrainEditLayerPaintLayer(world, terrain, upper, OpsSand, sink);
    REQUIRE(absent);
    CHECK(!absent.Value());
    CHECK(!scene.HasMerge());

    // Weightmap: 구멍이 아닌 평면(grass)을 뺀다. 높이·height alpha·구멍 평면은 그대로다.
    auto weights =
        ClearTerrainEditLayer(world, terrain, upper, TerrainEditLayerClearTargets::Weightmap, sink);
    REQUIRE(weights);
    CHECK(weights.Value());
    CHECK(scene.TakeFullMerge());
    for (TerrainEditLayerData& entry : expected) {
        entry = OpsWithoutWeights(entry, OpsGrass);
        CHECK(OpsHasWeights(entry, EngineTerrainHoleLayerId));
        CHECK(OpsAllHeights(entry, OpsUpperHeight));
    }

    matches();

    // Heightmap: 높이만 32768이다.
    const usize recorded = sink.entries.Size();
    auto heights =
        ClearTerrainEditLayer(world, terrain, upper, TerrainEditLayerClearTargets::Heightmap, sink);
    REQUIRE(heights);
    CHECK(heights.Value());
    CHECK(scene.TakeMergeKinds() == (TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap));
    for (TerrainEditLayerData& entry : expected) {
        entry = OpsWithHeights(entry, TerrainHeightCodec::DefaultHeight);
    }

    matches();

    // 기록: component마다 Removed(원래)·Added(지운 항목), 같은 자리, 칸 순서(주인 (0, 0) 먼저).
    const usize pairs = OpsClearComponents * OpsRecordsPerComponent;
    REQUIRE(sink.entries.Size() == recorded + pairs);
    for (usize index = 0; index < pairs; ++index) {
        const OpsRecordedEntry& entry = sink.entries[recorded + index];
        const usize component = index / OpsRecordsPerComponent;
        CHECK(entry.component == components[component]);
        CHECK(entry.layerGuid == upper);
        CHECK(entry.position == OpsUpper);
        REQUIRE(entry.hasData);
        if (index % OpsRecordsPerComponent == 0) {
            CHECK(entry.change == TerrainLayerEntryChange::Removed);
            CHECK(OpsAllHeights(entry.data, OpsUpperHeight));
        } else {
            CHECK(entry.change == TerrainLayerEntryChange::Added);
            CHECK(OpsSameEntry(entry.data, expected[component]));
        }
    }

    CHECK(sink.rectChanges == 0);
    auto again =
        ClearTerrainEditLayer(world, terrain, upper, TerrainEditLayerClearTargets::Heightmap, sink);
    REQUIRE(again);
    CHECK(!again.Value());
    CHECK(sink.entries.Size() == recorded + pairs);
    CHECK(!scene.HasMerge());

    // 칠 layer 하나로 구멍 layer를 뺀다(UE ClearPaintLayer는 visibility layer도 받는다). 그 뒤
    // Visibility는 변화 없음이다.
    auto hole =
        ClearTerrainEditLayerPaintLayer(world, terrain, upper, EngineTerrainHoleLayerId, sink);
    REQUIRE(hole);
    CHECK(hole.Value());
    CHECK(scene.TakeMergeKinds() == TerrainMergeKind::Weightmap);
    for (TerrainEditLayerData& entry : expected) {
        entry = OpsWithoutWeights(entry, EngineTerrainHoleLayerId);
        CHECK(entry.weights.IsEmpty());
        CHECK(entry.heightAlpha.Size() == OpsVertices);
    }

    matches();
    auto visibility = ClearTerrainEditLayer(world, terrain, upper,
                                            TerrainEditLayerClearTargets::Visibility, sink);
    REQUIRE(visibility);
    CHECK(!visibility.Value());
    CHECK(!scene.HasMerge());

    // 다른 layer(Base)는 주인·region 모두 byte 그대로다.
    for (usize index = 0; index < OpsClearComponents; ++index) {
        CHECK(OpsSameEntry(scene.Entry(components[index], OpsBase), baseBefore[index]));
    }

    // layer 객체의 빼기 마커는 그대로다(UE WeightmapLayerAllocationBlend도 남는다).
    scene.ReadLayer(OpsUpper, [](TerrainEditLayer& layer) noexcept {
        REQUIRE(layer.subtractiveLayers.Size() == 1);
        CHECK(layer.subtractiveLayers[0].asset == OpsRock);
    });
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// 바꿔 넣기 기록을 멱등 규칙으로 되돌리면 원래 항목, 다시 적용하면 지운 항목이다(두 대상 한 번에).
TEST(Terrain_EditLayerOpsClearUndoRedo) {
    OpsScene scene(OpsLayerCount, true, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle components[OpsClearComponents] = {scene.component, scene.regionComponent};
    const TerrainEditLayerData before[OpsClearComponents] = {
        scene.Entry(scene.component, OpsUpper), scene.Entry(scene.regionComponent, OpsUpper)};

    OpsRecordingSink sink;
    REQUIRE(ClearTerrainEditLayer(
        world, scene.owner, OpsLayerGuid(OpsUpper),
        TerrainEditLayerClearTargets::Heightmap | TerrainEditLayerClearTargets::Visibility, sink));
    const TerrainEditLayerData after[] = {scene.Entry(scene.component, OpsUpper),
                                          scene.Entry(scene.regionComponent, OpsUpper)};
    for (const TerrainEditLayerData& entry : after) {
        CHECK(OpsAllHeights(entry, TerrainHeightCodec::DefaultHeight));
        CHECK(!OpsHasWeights(entry, EngineTerrainHoleLayerId));
        CHECK(OpsHasWeights(entry, OpsGrass));
    }

    OpsApplyEntries(world, sink, true);
    for (usize index = 0; index < OpsClearComponents; ++index) {
        CHECK(OpsSameEntry(scene.Entry(components[index], OpsUpper), before[index]));
    }

    OpsApplyEntries(world, sink, false);
    for (usize index = 0; index < OpsClearComponents; ++index) {
        CHECK(OpsSameEntry(scene.Entry(components[index], OpsUpper), after[index]));
    }

    // 자리도 그대로다(Upper는 맨 위).
    CHECK(world.With<TerrainComponent>(scene.regionComponent, [](TerrainComponent& value) noexcept {
        REQUIRE(value.EditData() != nullptr);
        auto position = value.EditData()->FindLayerIndex(OpsLayerGuid(OpsUpper));
        REQUIRE(position);
        CHECK(position.Value() == OpsUpper);
    }));
}

// 두 번째 component의 기록이 실패하면 그 오류이고 아무 component도 바뀌지 않는다(Error 하나, 예약
// 없음). 예산을 넘는 기록은 Warning이다.
TEST(Terrain_EditLayerOpsClearSinkFailureAndBudget) {
    OpsScene scene(OpsLayerCount, true, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid upper = OpsLayerGuid(OpsUpper);
    const TerrainEditLayerData before[] = {scene.Entry(scene.component, OpsUpper),
                                           scene.Entry(scene.regionComponent, OpsUpper)};

    OpsRecordingSink failing;
    failing.failAt = 2;
    auto failed = ClearTerrainEditLayer(world, scene.owner, upper,
                                        TerrainEditLayerClearTargets::Heightmap, failing);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::Cancelled);
    // 주인 component의 한 쌍만 기록됐다.
    CHECK(failing.entries.Size() == OpsRecordsPerComponent);
    CHECK(OpsSameEntry(scene.Entry(scene.component, OpsUpper), before[0]));
    CHECK(OpsSameEntry(scene.Entry(scene.regionComponent, OpsUpper), before[1]));
    CHECK(scene.logs.ToolErrors() == 1);
    CHECK(!scene.HasMerge());

    OpsRecordingSink small;
    small.budget = 1;
    auto cleared = ClearTerrainEditLayer(world, scene.owner, upper,
                                         TerrainEditLayerClearTargets::Heightmap, small);
    REQUIRE(cleared);
    CHECK(cleared.Value());
    CHECK(scene.logs.ToolWarnings() == 1);
    CHECK(scene.logs.LastToolWarning().Contains(StringView("more than the undo budget of 1 bytes"),
                                                StringComparison::CaseSensitive));
    CHECK(scene.logs.ToolErrors() == 1);
}

// 진행 중 InteractiveEdit가 있으면 Clear는 Busy이고 아무것도 기록하지 않는다. 이미 지운 대상(변화
// 없는 길)도 Busy다(개정 45).
TEST(Terrain_EditLayerOpsClearBusy) {
    OpsScene scene(OpsLayerCount, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainDiscardChangeSink discard;
    REQUIRE(ClearTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsUpper),
                                  TerrainEditLayerClearTargets::Heightmap, discard));
    CHECK(scene.TakeFullMerge());
    const Guid heightAlphaField = OpsLayerField("heightAlpha");
    REQUIRE(heightAlphaField != Guid{});
    const PathStep steps[] = {{heightAlphaField}};
    const ObjectHandle targets[] = {scene.layers[OpsUpper]};
    const EditItem items[] = {
        {PropertyPath{Span<const PathStep>(steps)}, EditChangeKind::Interactive}};
    auto edit =
        InteractiveEdit::Begin(world.Objects(), world.Access(), {targets, items, EditOrigin::Tool});
    REQUIRE(edit);

    OpsRecordingSink sink;
    auto busy = ClearTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsUpper),
                                      TerrainEditLayerClearTargets::Heightmap, sink);
    REQUIRE(!busy);
    CHECK(busy.Error() == ErrorCode::Busy);
    auto busyPaint =
        ClearTerrainEditLayerPaintLayer(world, scene.owner, OpsLayerGuid(OpsUpper), OpsGrass, sink);
    REQUIRE(!busyPaint);
    CHECK(busyPaint.Error() == ErrorCode::Busy);
    REQUIRE(edit.Value().Cancel());
    CHECK(sink.entries.IsEmpty());
    CHECK(!scene.HasMerge());
    const TerrainEditLayerData upper = scene.Entry(scene.component, OpsUpper);
    CHECK(OpsAllHeights(upper, TerrainHeightCodec::DefaultHeight));
    CHECK(OpsHasWeights(upper, OpsGrass));
}

// Weightmap·Visibility Clear 뒤 처리한 병합 weight는 남은 layer만의 값이다(처리 결과 = 직접
// 병합 — weight 쪽: Base grass만 남고 Upper의 rock·구멍은 빠진다).
TEST(Terrain_EditLayerOpsClearWeightsMerge) {
    OpsScene scene(OpsLayerCount, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    OpsPaintTable paintLayers;
    const Guid upper = OpsLayerGuid(OpsUpper);
    TerrainDiscardChangeSink discard;
    REQUIRE(ClearTerrainEditLayer(world, scene.owner, upper,
                                  TerrainEditLayerClearTargets::Weightmap, discard));
    REQUIRE(TerrainWorldMerge::Process(world, OpsTerrainGuid(), paintLayers, TerrainTestCollision(),
                                       world.Access()));
    CHECK(!scene.HasMerge());
    CHECK(OpsMergedWeight(world, OpsGrass) == OpsGrassWeight);
    CHECK(OpsMergedWeight(world, OpsRock) == 0);
    CHECK(OpsMergedWeight(world, EngineTerrainHoleLayerId) == OpsHoleWeight);

    REQUIRE(ClearTerrainEditLayer(world, scene.owner, upper,
                                  TerrainEditLayerClearTargets::Visibility, discard));
    REQUIRE(TerrainWorldMerge::Process(world, OpsTerrainGuid(), paintLayers, TerrainTestCollision(),
                                       world.Access()));
    CHECK(OpsMergedWeight(world, OpsGrass) == OpsGrassWeight);
    CHECK(OpsMergedWeight(world, EngineTerrainHoleLayerId) == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

} // namespace rocks::test::terrain_edit_layer_ops::clear_tests_file
#endif
