// edit layer Collapse·Collapse All 시험이다(Docs/Design/Terrain 10장 TN2d2b2 — 에디터 데이터 빌드):
// 거부 질의 순서와 이유 글, Collapse 결과 항목(숨긴 layer도 켜서 합침·다른 layer 빼기·두 layer 직접
// 병합 높이·최종 정규화 뒤 weight 내림·구멍 layer·i−1 alpha와 빼기 마커 그대로·0 평면 빼기와 새
// 평면 끝에 더하기), 기록 순서와 되돌리기·다시 적용, 항목 순서가 목록 순서와 다를 때의 기록 자리,
// 예산 Warning, sink 기록·구조 함수·목록 쓰기 실패, Busy, 섞기 값 없음, Collapse All 결과(직접 최종
// 병합·숨긴 layer 버림)와 합친 뒤 병합 처리 결과.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <TerrainTools/Merge/TerrainHeightMergeLayer.h>
#include <TerrainTools/Merge/TerrainMerge.h>
#include <TestSupport/Test.h>

#include "TerrainEditLayerOpsTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::collapse_tests_file {

// Collapse 한 번의 i−1 바꿔 넣기 기록 수(Removed·Added)와 i 빼기 기록 수(Removed)다.
inline constexpr usize CollapseReplaceRecords = 2;
inline constexpr usize CollapseRemoveRecords = 1;
// Collapse가 섞는 layer 수(i−1·i)와 칠한 장면의 칠 layer 수(grass·rock·구멍)다.
inline constexpr usize CollapsePairLayers = 2;
inline constexpr usize CollapsePaintCount = 3;
// 기록 sink가 중간(둘째 component의 i−1 Removed 뒤)에서 실패하는 차례다.
inline constexpr usize CollapseFailAt = 3;
// 시험 값이다: 위 layer grass weight, 높이 alpha, weight alpha(내림과 반올림이 갈리는 값).
inline constexpr uint8 CollapseUpperGrass = 50;
inline constexpr float CollapseBaseHeightAlpha = 0.75f;
inline constexpr float CollapseUpperHeightAlpha = 0.5f;
inline constexpr float CollapseBaseWeightAlpha = 0.9f;
inline constexpr float CollapseUpperWeightAlpha = 0.316f;
// 위 값의 중간 병합 8 bit 값이다(16 bit 값 · 255 / 65535 내림 — 반올림이면 196·32).
// grass: 200 · 257 · 0.9 = 46260, + 50 · 257 · 0.316 → 50321 → 195.
// rock(alpha 1 AlphaBlend): lerp(0, 100 / 255, 0.316) · 65535 → 8121 → 31.
inline constexpr uint8 CollapseExpectedGrass = 195;
inline constexpr uint8 CollapseExpectedRock = 31;
// grass·rock이 FinalWeightBlending일 때 위 값의 중간 병합 8 bit 값이다: 50321·8121을 합으로 나눠
// 56428·9107 → 내림 219·35(반올림이면 220, 정규화가 없으면 195·31).
inline constexpr uint8 CollapseBlendedGrass = 219;
inline constexpr uint8 CollapseBlendedRock = 35;
// 다른 layer(합치지 않는 맨 위 layer)의 높이다(섞이면 결과가 달라진다).
inline constexpr uint16 CollapseOtherHeight = 40000;
// Reorder 뒤 장면의 edit layer 순서(Base·Upper·Splines) 번호와 항목 자리(Base·Splines·Upper)다.
inline constexpr usize CollapseReorderedUpperIndex = 1;
inline constexpr usize CollapseUpperEntryPosition = 2;
inline constexpr usize CollapseSplinesEntryPosition = 1;

// grass·rock을 FinalWeightBlending으로 주는 섞기 값 소스다(구멍 layer는 정규화에서 빠진다).
class CollapseBlendedTable final : public TerrainPaintLayerSource {
public:
    Result<void> Find(const AssetId& layerInfo, TerrainPaintLayerBlend& out) noexcept override {
        auto found = table.Find(layerInfo, out);
        if (found && !out.hole) {
            out.blendMethod = TerrainLayerBlendMethod::FinalWeightBlending;
        }

        return found;
    }

private:
    OpsPaintTable table;
};

// 장면의 component다(주인·region — region이 없으면 null).
void CollapseComponents(OpsScene& scene, ObjectHandle (&out)[OpsClearComponents]) noexcept {
    out[0] = scene.component;
    out[1] = scene.regionComponent;
}

bool CollapseAllZero(const Array<uint8>& weights) noexcept {
    for (const uint8 weight : weights) {
        if (weight != 0) {
            return false;
        }
    }

    return !weights.IsEmpty();
}

// component의 guid 항목을 바꾼다.
template <class Change>
void CollapseChangeEntry(World& world, ObjectHandle component, const Guid& guid,
                         Change&& change) noexcept {
    CHECK(world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        REQUIRE(value.EditData() != nullptr);
        TerrainEditLayerData* entry = value.EditData()->FindLayer(guid);
        REQUIRE(entry != nullptr);
        change(*entry);
    }));
}

// 항목의 layerInfo 평면 값을 모두 value로 바꾼다(평면이 있어야 한다).
void CollapseSetWeights(TerrainEditLayerData& entry, const AssetId& layerInfo,
                        uint8 value) noexcept {
    TerrainEditLayerWeights* weights = entry.FindWeights(layerInfo);
    REQUIRE(weights != nullptr);
    for (uint8& weight : weights->weights) {
        weight = value;
    }
}

// 평면이 있고 값이 모두 value이며 alpha 평면이 없는지다.
bool CollapseUniformPlane(const TerrainEditLayerData& entry, const AssetId& layerInfo,
                          uint8 value) noexcept {
    const TerrainEditLayerWeights* weights = entry.FindWeights(layerInfo);
    if (weights == nullptr || !weights->alpha.IsEmpty() || weights->weights.Size() != OpsVertices) {
        return false;
    }

    for (const uint8 weight : weights->weights) {
        if (weight != value) {
            return false;
        }
    }

    return true;
}

// 맨 위에 표준 layer를 만들고(기록하지 않는 sink) 모든 component의 항목 높이를 height로, 보이기를
// visible로 둔다.
Guid CollapseAddLayer(OpsScene& scene, uint16 height, bool visible) noexcept {
    World& world = scene.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    TerrainDiscardChangeSink discard;
    auto made = CreateTerrainEditLayer(world, scene.owner, ObjectTypeIdOf<TerrainStandardLayer>(),
                                       Name{}, settings, discard);
    CHECK(made);
    if (!made) {
        return Guid{};
    }

    ObjectHandle components[OpsClearComponents] = {};
    CollapseComponents(scene, components);
    for (const ObjectHandle component : components) {
        if (component.IsNull()) {
            continue;
        }

        CollapseChangeEntry(world, component, made.Value(),
                            [&](TerrainEditLayerData& entry) noexcept {
                                for (uint16& value : entry.heights) {
                                    value = height;
                                }
                            });
    }

    if (!visible) {
        CHECK(SetTerrainEditLayerVisible(world, scene.owner, made.Value(), false));
    }

    (void)scene.TakeMergeKinds();
    return made.Value();
}

// 표준 layer 둘(Base·Upper — Splines를 지운다)의 칠한 장면이다(Splines는 아래 layer가 될 수 없다).
void CollapseStandardPair(OpsScene& scene) noexcept {
    TerrainDiscardChangeSink discard;
    CHECK(DeleteTerrainEditLayer(scene.GetWorld(), scene.owner, OpsLayerGuid(OpsSplines), discard));
    (void)scene.TakeMergeKinds();
}

void CollapseCheckRecord(const OpsRecordedEntry& entry, ObjectHandle component, const Guid& guid,
                         TerrainLayerEntryChange change, usize position) noexcept {
    CHECK(entry.component == component);
    CHECK(entry.layerGuid == guid);
    CHECK(entry.change == change);
    CHECK(entry.position == position);
    CHECK(entry.hasData);
}

// 표준 layer 쌍의 위 layer grass weight와 두 layer weight alpha를 시험 값으로 둔다.
void CollapseWeightAlphas(OpsScene& scene) noexcept {
    World& world = scene.GetWorld();
    const Guid base = OpsLayerGuid(OpsBase);
    const Guid upper = OpsLayerGuid(OpsUpper);
    ObjectHandle components[OpsClearComponents] = {};
    CollapseComponents(scene, components);
    for (const ObjectHandle component : components) {
        CollapseChangeEntry(world, component, upper, [](TerrainEditLayerData& entry) noexcept {
            CollapseSetWeights(entry, OpsGrass, CollapseUpperGrass);
        });
    }

    REQUIRE(SetTerrainEditLayerAlpha(world, scene.owner, base, TerrainToolTargetType::Weightmap,
                                     CollapseBaseWeightAlpha));
    REQUIRE(SetTerrainEditLayerAlpha(world, scene.owner, upper, TerrainToolTargetType::Weightmap,
                                     CollapseUpperWeightAlpha));
    (void)scene.TakeMergeKinds();
}

// 병합 처리 높이다(지형 전체 예약 뒤 처리).
void CollapseProcessedHeights(OpsScene& scene, Array<uint16>& out) noexcept {
    World& world = scene.GetWorld();
    OpsPaintTable paintLayers;
    REQUIRE(scene.Subsystem().RequestFullMerge(OpsTerrainGuid(), TerrainMergeKind::Heightmap |
                                                                     TerrainMergeKind::Weightmap));
    REQUIRE(TerrainWorldMerge::Process(world, OpsTerrainGuid(), paintLayers, TerrainTestCollision(),
                                       world.Access()));
    TerrainDiscardChangeSink sink;
    auto edit = TerrainWorldEdit::Open(world, OpsTerrainGuid(), sink);
    REQUIRE(edit);
    REQUIRE(out.TryResize(OpsVertices));
    const TerrainVertexRect whole{IntVec2{0, 0}, IntVec2{OpsQuads, OpsQuads}};
    REQUIRE(edit.Value().Data().ReadMergedHeights(whole, out.View()));
}

// Collapse 질의는 UE CanCollapseLayer 순서(layer 수 → 첫 layer → 위 형 → 아래 형 → 위 잠김 → 아래
// 잠김), Collapse All 질의는 CanCollapseAllLayers 순서(layer 수 → 0번 형 → 잠김)이고 로그를 남기지
// 않는다. 없는 layer는 NotFound다.
TEST(Terrain_EditLayerCollapseQueries) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const auto collapse = [&](usize index) noexcept {
        return OpsRefusal(
            [&] { return CanCollapseTerrainEditLayer(world, scene.owner, OpsLayerGuid(index)); });
    };
    const auto collapseAll = [&]() noexcept {
        return OpsRefusal([&] { return CanCollapseAllTerrainEditLayers(world, scene.owner); });
    };

    CHECK(collapse(OpsBase) == TerrainEditLayerRefusal::FirstLayer);
    // spline layer는 아래 layer가 될 수 없고(위 layer를 받지 않는다) 아래로 합칠 수는 있다.
    CHECK(collapse(OpsUpper) == TerrainEditLayerRefusal::CannotBeCollapsedAway);
    CHECK(collapse(OpsSplines) == TerrainEditLayerRefusal::None);
    CHECK(collapseAll() == TerrainEditLayerRefusal::None);

    // 형 거부가 잠김보다 먼저다.
    scene.SetLocked(OpsUpper, true);
    CHECK(collapse(OpsUpper) == TerrainEditLayerRefusal::CannotBeCollapsedAway);
    CHECK(collapseAll() == TerrainEditLayerRefusal::Locked);
    scene.SetLocked(OpsUpper, false);

    scene.SetLocked(OpsSplines, true);
    scene.SetLocked(OpsBase, true);
    CHECK(collapse(OpsSplines) == TerrainEditLayerRefusal::TopLocked);
    scene.SetLocked(OpsSplines, false);
    CHECK(collapse(OpsSplines) == TerrainEditLayerRefusal::BottomLocked);
    CHECK(collapseAll() == TerrainEditLayerRefusal::Locked);
    scene.SetLocked(OpsBase, false);

    // 0번이 spline layer면 Collapse All은 형 거부다(잠김보다 먼저).
    REQUIRE(ReorderTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsSplines), 0));
    scene.SetLocked(OpsUpper, true);
    CHECK(collapseAll() == TerrainEditLayerRefusal::CannotBeCollapsedAway);
    scene.SetLocked(OpsUpper, false);

    auto missing = CanCollapseTerrainEditLayer(world, scene.owner, OpsMissingGuid());
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);

    OpsScene single(1);
    REQUIRE(single.ready);
    CHECK(OpsRefusal([&] {
              return CanCollapseTerrainEditLayer(single.GetWorld(), single.owner,
                                                 OpsLayerGuid(OpsBase));
          }) == TerrainEditLayerRefusal::NotEnoughLayers);
    CHECK(OpsRefusal([&] {
              return CanCollapseAllTerrainEditLayers(single.GetWorld(), single.owner);
          }) == TerrainEditLayerRefusal::NotEnoughLayers);
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
    CHECK(single.logs.ToolWarnings() == 0);
    CHECK(single.logs.ToolErrors() == 0);
}

// 거부는 InvalidArgument와 UE 이유 글 Warning 하나이고 아무것도 바꾸지 않는다(기록·객체·예약 없음).
// Collapse All 잠김 글은 잠긴 layer가 하나면 "is … is", 둘이면 "are … are"와 이름 목록이다.
TEST(Terrain_EditLayerCollapseRefusals) {
    OpsScene scene(OpsLayerCount, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    OpsPaintTable paintLayers;
    OpsRecordingSink sink;
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    uint32 warnings = 0;
    const auto refused = [&](const Result<void>& result, const char* prefix) noexcept {
        REQUIRE(!result);
        CHECK(result.Error() == ErrorCode::InvalidArgument);
        ++warnings;
        CHECK(scene.logs.ToolWarnings() == warnings);
        CHECK(OpsWarned(scene.logs, prefix));
        CHECK(scene.logs.ToolErrors() == 0);
        CHECK(sink.entries.IsEmpty());
        CHECK(sink.destroys == 0);
        OpsCheckUnchanged(scene, order, OpsLayerCount, 0);
    };
    const auto collapse = [&](usize index) noexcept {
        return CollapseTerrainEditLayer(world, scene.owner, OpsLayerGuid(index), paintLayers, sink);
    };
    const auto collapseAll = [&]() noexcept {
        return CollapseAllTerrainEditLayers(world, scene.owner, paintLayers, sink);
    };

    refused(collapse(OpsBase), "Cannot collapse the first layer (terrain ");
    refused(collapse(OpsUpper),
            "Cannot collapse layer 'Upper' onto layer 'Splines'. The type of layer 'Splines' "
            "(TerrainSplineLayer) doesn't support being collapsed away (terrain ");

    scene.SetLocked(OpsSplines, true);
    refused(collapse(OpsSplines),
            "Cannot collapse layer 'Splines' onto layer 'Base'. Layer 'Splines' will be deleted in "
            "the operation but it is currently locked (terrain ");
    refused(collapseAll(), "Cannot collapse all layers. 'Splines' is included in the collapse but "
                           "is locked. (terrain ");
    scene.SetLocked(OpsSplines, false);

    scene.SetLocked(OpsBase, true);
    refused(collapse(OpsSplines), "Cannot collapse layer 'Splines' onto layer 'Base'. Destination "
                                  "layer 'Base' is currently locked (terrain ");
    scene.SetLocked(OpsUpper, true);
    refused(collapseAll(), "Cannot collapse all layers. 'Base, Upper' are included in the "
                           "collapse but are locked. (terrain ");
    scene.SetLocked(OpsBase, false);
    scene.SetLocked(OpsUpper, false);

    REQUIRE(ReorderTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsSplines), 0));
    (void)scene.TakeMergeKinds();
    scene.Order(order);
    refused(collapseAll(), "Cannot collapse all layers onto layer 'Splines'. The type of layer "
                           "'TerrainSplineLayer' doesn't support being collapsed away (terrain ");

    OpsScene single(1, true);
    REQUIRE(single.ready);
    OpsRecordingSink singleSink;
    auto one = CollapseTerrainEditLayer(single.GetWorld(), single.owner, OpsLayerGuid(OpsBase),
                                        paintLayers, singleSink);
    REQUIRE(!one);
    CHECK(one.Error() == ErrorCode::InvalidArgument);
    CHECK(OpsWarned(single.logs, "Not enough layers to do collapse (terrain "));
    auto oneAll =
        CollapseAllTerrainEditLayers(single.GetWorld(), single.owner, paintLayers, singleSink);
    REQUIRE(!oneAll);
    CHECK(oneAll.Error() == ErrorCode::InvalidArgument);
    CHECK(OpsWarned(single.logs, "Not enough layers to do collapse (terrain "));
    CHECK(single.logs.ToolWarnings() == 2);
    CHECK(singleSink.entries.IsEmpty());

    // 없는 layer는 NotFound다(로그 없음).
    auto missing =
        CollapseTerrainEditLayer(world, scene.owner, OpsMissingGuid(), paintLayers, sink);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    CHECK(scene.logs.ToolWarnings() == warnings);
    CHECK(scene.logs.ToolErrors() == 0);
}

// Collapse는 i−1과 i만 섞는다: 숨긴 i도 켜고, 위의 다른 layer는 섞지 않는다. i−1 높이는 두 layer
// 직접 병합이고 weight는 최종 정규화(여기서는 대상 없음) 뒤 값의 내림(구멍 layer 포함 — 없던 평면은
// 병합 순서대로 끝에 더한다)이다.
// i−1의 alpha·빼기 마커는 그대로다. 기록은 component마다 i−1 Removed·Added, 그다음 component마다 i
// Removed이고, 되돌리면 두 항목이 byte까지 돌아오고 다시 적용하면 결과로 간다. i 객체를 없애고 전체
// 병합을 예약한다.
TEST(Terrain_EditLayerCollapse) {
    OpsScene scene(OpsLayerCount, true, true);
    REQUIRE(scene.ready);
    CollapseStandardPair(scene);
    World& world = scene.GetWorld();
    const Guid base = OpsLayerGuid(OpsBase);
    const Guid upper = OpsLayerGuid(OpsUpper);
    ObjectHandle components[OpsClearComponents] = {};
    CollapseComponents(scene, components);
    CollapseWeightAlphas(scene);
    REQUIRE(SetTerrainEditLayerAlpha(world, scene.owner, base, TerrainToolTargetType::Heightmap,
                                     CollapseBaseHeightAlpha));
    REQUIRE(SetTerrainEditLayerAlpha(world, scene.owner, upper, TerrainToolTargetType::Heightmap,
                                     CollapseUpperHeightAlpha));
    REQUIRE(SetTerrainEditLayerSubtractive(world, scene.owner, base, OpsSand, true));
    REQUIRE(SetTerrainEditLayerVisible(world, scene.owner, upper, false));
    (void)scene.TakeMergeKinds();
    const Guid other = CollapseAddLayer(scene, CollapseOtherHeight, true);
    REQUIRE(other != Guid{});

    TerrainEditLayerData beforeBase[OpsClearComponents];
    TerrainEditLayerData beforeUpper[OpsClearComponents];
    for (usize index = 0; index < OpsClearComponents; ++index) {
        beforeBase[index] = OpsEntryOf(world, components[index], base).data;
        beforeUpper[index] = OpsEntryOf(world, components[index], upper).data;
    }

    // 두 layer 직접 병합 높이다(둘 다 보이게 — 각 layer alpha 그대로).
    Array<uint16> direct(TerrainAllocator());
    REQUIRE(direct.TryResize(OpsVertices));
    TerrainHeightMergeLayer heightLayers[CollapsePairLayers] = {};
    heightLayers[0].heights = beforeBase[0].heights.View();
    heightLayers[0].alpha = CollapseBaseHeightAlpha;
    heightLayers[1].heights = beforeUpper[0].heights.View();
    heightLayers[1].alpha = CollapseUpperHeightAlpha;
    REQUIRE(TerrainMerge::MergeHeights(Span<const TerrainHeightMergeLayer>(heightLayers),
                                       direct.View()));
    CHECK(direct[0] != OpsBaseHeight);

    OpsPaintTable paintLayers;
    OpsRecordingSink sink;
    REQUIRE(CollapseTerrainEditLayer(world, scene.owner, upper, paintLayers, sink));

    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    REQUIRE(order.Size() == 2);
    CHECK(order[0] == base);
    CHECK(order[1] == other);
    TerrainEditLayerData results[OpsClearComponents];
    for (usize index = 0; index < OpsClearComponents; ++index) {
        CHECK(!OpsEntryOf(world, components[index], upper).found);
        const OpsFoundEntry found = OpsEntryOf(world, components[index], base);
        REQUIRE(found.found);
        CHECK(found.position == 0);
        results[index] = OpsCloneEntry(found.data);
        const TerrainEditLayerData& result = results[index];
        CHECK(OpsSameHeights(result.heights, direct));
        CHECK(result.heightAlpha.IsEmpty());
        // 있던 grass 평면은 제자리, 없던 rock·구멍은 병합 순서(rock·grass·구멍 — AssetId 순)대로
        // 끝에 더한다(alpha 평면 없음). 결과 순서는 병합 순서와 다르다.
        REQUIRE(result.weights.Size() == CollapsePaintCount);
        CHECK(result.weights[0].layerInfo == OpsGrass);
        CHECK(result.weights[1].layerInfo == OpsRock);
        CHECK(result.weights[2].layerInfo == EngineTerrainHoleLayerId);
        CHECK(CollapseUniformPlane(result, OpsGrass, CollapseExpectedGrass));
        CHECK(CollapseUniformPlane(result, OpsRock, CollapseExpectedRock));
        CHECK(CollapseUniformPlane(result, EngineTerrainHoleLayerId, OpsHoleWeight));
        // 다른 layer 항목은 그대로다.
        const OpsFoundEntry otherEntry = OpsEntryOf(world, components[index], other);
        REQUIRE(otherEntry.found);
        CHECK(otherEntry.position == 1);
        CHECK(OpsAllHeights(otherEntry.data, CollapseOtherHeight));
    }

    scene.ReadLayer(OpsBase, [](TerrainEditLayer& layer) noexcept {
        CHECK(layer.visible);
        CHECK(layer.heightAlpha == CollapseBaseHeightAlpha);
        CHECK(layer.weightAlpha == CollapseBaseWeightAlpha);
        REQUIRE(layer.subtractiveLayers.Size() == 1);
        CHECK(layer.subtractiveLayers[0].asset == OpsSand);
    });
    CHECK(!world.With<TerrainEditLayer>(scene.layers[OpsUpper], [](TerrainEditLayer&) noexcept {}));
    CHECK(sink.destroys == 1);
    CHECK(sink.creates == 0);
    CHECK(sink.rectChanges == 0);
    CHECK(scene.TakeFullMerge());

    // 기록 순서: component마다 i−1 Removed·Added, 그다음 component마다 i Removed.
    REQUIRE(sink.entries.Size() ==
            OpsClearComponents * (CollapseReplaceRecords + CollapseRemoveRecords));
    for (usize index = 0; index < OpsClearComponents; ++index) {
        const OpsRecordedEntry& removed = sink.entries[index * CollapseReplaceRecords];
        const OpsRecordedEntry& added = sink.entries[index * CollapseReplaceRecords + 1];
        const OpsRecordedEntry& upperRemoved =
            sink.entries[OpsClearComponents * CollapseReplaceRecords + index];
        CollapseCheckRecord(removed, components[index], base, TerrainLayerEntryChange::Removed, 0);
        CHECK(OpsSameEntry(removed.data, beforeBase[index]));
        CollapseCheckRecord(added, components[index], base, TerrainLayerEntryChange::Added, 0);
        CHECK(OpsSameEntry(added.data, results[index]));
        CollapseCheckRecord(upperRemoved, components[index], upper,
                            TerrainLayerEntryChange::Removed, 1);
        CHECK(OpsSameEntry(upperRemoved.data, beforeUpper[index]));
    }

    OpsApplyEntries(world, sink, true);
    for (usize index = 0; index < OpsClearComponents; ++index) {
        const OpsFoundEntry restoredBase = OpsEntryOf(world, components[index], base);
        const OpsFoundEntry restoredUpper = OpsEntryOf(world, components[index], upper);
        REQUIRE(restoredBase.found);
        REQUIRE(restoredUpper.found);
        CHECK(restoredBase.position == 0);
        CHECK(restoredUpper.position == 1);
        CHECK(OpsSameEntry(restoredBase.data, beforeBase[index]));
        CHECK(OpsSameEntry(restoredUpper.data, beforeUpper[index]));
    }

    OpsApplyEntries(world, sink, false);
    for (usize index = 0; index < OpsClearComponents; ++index) {
        CHECK(!OpsEntryOf(world, components[index], upper).found);
        CHECK(OpsSameEntry(OpsEntryOf(world, components[index], base).data, results[index]));
    }

    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// FinalWeightBlending 칠 layer는 Collapse에서도 정규화한다(UE 선택 렌더가 weight-blended 렌더러를
// 붙인다): 두 layer 병합 값을 합으로 나눈 16 bit 값의 내림이다. 구멍 layer는 빠진다.
TEST(Terrain_EditLayerCollapseFinalBlending) {
    OpsScene scene(OpsLayerCount, true, true);
    REQUIRE(scene.ready);
    CollapseStandardPair(scene);
    World& world = scene.GetWorld();
    CollapseWeightAlphas(scene);
    ObjectHandle components[OpsClearComponents] = {};
    CollapseComponents(scene, components);

    CollapseBlendedTable paintLayers;
    TerrainDiscardChangeSink sink;
    REQUIRE(
        CollapseTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsUpper), paintLayers, sink));
    for (const ObjectHandle component : components) {
        const OpsFoundEntry found = OpsEntryOf(world, component, OpsLayerGuid(OpsBase));
        REQUIRE(found.found);
        CHECK(CollapseUniformPlane(found.data, OpsGrass, CollapseBlendedGrass));
        CHECK(CollapseUniformPlane(found.data, OpsRock, CollapseBlendedRock));
        CHECK(CollapseUniformPlane(found.data, EngineTerrainHoleLayerId, OpsHoleWeight));
    }

    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// 항목 순서가 edit layer 순서와 다르면(Reorder는 항목을 옮기지 않는다) 기록 자리는 항목 자리이고
// 되돌리면 항목이 원래 자리로 돌아온다. Collapse All은 위 layer부터 그때 자리로 뺀다.
TEST(Terrain_EditLayerCollapseReordered) {
    const bool modes[] = {false, true};
    for (const bool all : modes) {
        OpsScene scene(OpsLayerCount, true, true);
        REQUIRE(scene.ready);
        World& world = scene.GetWorld();
        const Guid base = OpsLayerGuid(OpsBase);
        const Guid splines = OpsLayerGuid(OpsSplines);
        const Guid upper = OpsLayerGuid(OpsUpper);
        REQUIRE(ReorderTerrainEditLayer(world, scene.owner, upper, CollapseReorderedUpperIndex));
        (void)scene.TakeMergeKinds();
        ObjectHandle components[OpsClearComponents] = {};
        CollapseComponents(scene, components);
        for (const ObjectHandle component : components) {
            REQUIRE(OpsEntryOf(world, component, upper).position == CollapseUpperEntryPosition);
            REQUIRE(OpsEntryOf(world, component, splines).position == CollapseSplinesEntryPosition);
        }

        TerrainEditLayerData before[OpsClearComponents][OpsLayerCount];
        for (usize index = 0; index < OpsClearComponents; ++index) {
            for (usize layer = 0; layer < OpsLayerCount; ++layer) {
                before[index][layer] =
                    OpsEntryOf(world, components[index], OpsLayerGuid(layer)).data;
            }
        }

        OpsPaintTable paintLayers;
        OpsRecordingSink sink;
        if (all) {
            REQUIRE(CollapseAllTerrainEditLayers(world, scene.owner, paintLayers, sink));
            // 위 layer부터: Splines(항목 자리 1), 그다음 Upper(자리 2 — Splines가 빠져 1).
            REQUIRE(sink.entries.Size() ==
                    OpsClearComponents * (CollapseReplaceRecords + OpsLayerCount - 1));
            usize next = OpsClearComponents * CollapseReplaceRecords;
            for (usize index = 0; index < OpsClearComponents; ++index) {
                CollapseCheckRecord(sink.entries[next++], components[index], splines,
                                    TerrainLayerEntryChange::Removed, CollapseSplinesEntryPosition);
            }

            for (usize index = 0; index < OpsClearComponents; ++index) {
                CollapseCheckRecord(sink.entries[next++], components[index], upper,
                                    TerrainLayerEntryChange::Removed, CollapseSplinesEntryPosition);
            }
        } else {
            REQUIRE(CollapseTerrainEditLayer(world, scene.owner, upper, paintLayers, sink));
            REQUIRE(sink.entries.Size() ==
                    OpsClearComponents * (CollapseReplaceRecords + CollapseRemoveRecords));
            for (usize index = 0; index < OpsClearComponents; ++index) {
                CollapseCheckRecord(sink.entries[index * CollapseReplaceRecords], components[index],
                                    base, TerrainLayerEntryChange::Removed, 0);
                CollapseCheckRecord(
                    sink.entries[OpsClearComponents * CollapseReplaceRecords + index],
                    components[index], upper, TerrainLayerEntryChange::Removed,
                    CollapseUpperEntryPosition);
                const OpsFoundEntry kept = OpsEntryOf(world, components[index], splines);
                REQUIRE(kept.found);
                CHECK(kept.position == CollapseSplinesEntryPosition);
                CHECK(OpsSameEntry(kept.data, before[index][OpsSplines]));
            }
        }

        OpsApplyEntries(world, sink, true);
        for (usize index = 0; index < OpsClearComponents; ++index) {
            for (usize layer = 0; layer < OpsLayerCount; ++layer) {
                const OpsFoundEntry restored =
                    OpsEntryOf(world, components[index], OpsLayerGuid(layer));
                REQUIRE(restored.found);
                CHECK(restored.position == layer);
                CHECK(OpsSameEntry(restored.data, before[index][layer]));
            }
        }

        CHECK(scene.logs.ToolWarnings() == 0);
        CHECK(scene.logs.ToolErrors() == 0);
    }
}

// Collapse weight 쓰기는 UE SetAlphaData 규칙이다: 모두 0이 된 평면은 alpha 평면이 없으면 빼고
// 있으면 두며(alpha 평면 그대로), 없던 칠 layer는 0이 아닐 때만 끝에 더한다. i−1 height alpha
// 평면은 그대로다.
TEST(Terrain_EditLayerCollapsePlanes) {
    OpsScene scene(OpsLayerCount, true);
    REQUIRE(scene.ready);
    CollapseStandardPair(scene);
    World& world = scene.GetWorld();
    const Guid base = OpsLayerGuid(OpsBase);
    const Guid upper = OpsLayerGuid(OpsUpper);
    CollapseChangeEntry(world, scene.component, base, [](TerrainEditLayerData& entry) noexcept {
        OpsAddWeights(entry, OpsRock, OpsRockWeight, OpsVertices, true);
    });
    OpsSetHeightAlpha(world, scene.component, OpsBase, OpsUpperHeightAlpha);
    REQUIRE(SetTerrainEditLayerSubtractive(world, scene.owner, upper, OpsGrass, true));
    REQUIRE(SetTerrainEditLayerSubtractive(world, scene.owner, upper, OpsRock, true));
    (void)scene.TakeMergeKinds();
    const TerrainEditLayerData before = scene.Entry(scene.component, OpsBase);

    OpsPaintTable paintLayers;
    TerrainDiscardChangeSink sink;
    REQUIRE(CollapseTerrainEditLayer(world, scene.owner, upper, paintLayers, sink));
    const TerrainEditLayerData result = scene.Entry(scene.component, OpsBase);
    // grass 200 − 200 = 0(alpha 평면 없음 — 뺀다), rock 100 − 100 = 0(alpha 평면 — 둔다), 구멍
    // 255는 끝에 더한다.
    CHECK(!OpsHasWeights(result, OpsGrass));
    REQUIRE(result.weights.Size() == 2);
    CHECK(result.weights[0].layerInfo == OpsRock);
    CHECK(result.weights[1].layerInfo == EngineTerrainHoleLayerId);
    const TerrainEditLayerWeights* rock = result.FindWeights(OpsRock);
    const TerrainEditLayerWeights* rockBefore = before.FindWeights(OpsRock);
    REQUIRE(rock != nullptr);
    REQUIRE(rockBefore != nullptr);
    CHECK(CollapseAllZero(rock->weights));
    REQUIRE(rock->alpha.Size() == rockBefore->alpha.Size());
    for (usize index = 0; index < rock->alpha.Size(); ++index) {
        CHECK(rock->alpha[index] == rockBefore->alpha[index]);
    }

    CHECK(CollapseUniformPlane(result, EngineTerrainHoleLayerId, OpsHoleWeight));
    REQUIRE(result.heightAlpha.Size() == before.heightAlpha.Size());
    for (usize index = 0; index < result.heightAlpha.Size(); ++index) {
        CHECK(result.heightAlpha[index] == before.heightAlpha[index]);
    }

    CHECK(scene.TakeFullMerge());
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// Collapse All은 0번에 모든 layer의 최종 병합(숨긴 layer 버림)을 넣고 1번부터 끝까지 항목·목록·
// 객체를 뺀다. 결과는 합치기 전 병합 처리 값과 같고(0이 아닌 칠 layer 평면만), 합친 뒤 병합 처리
// 높이·weight도 합치기 전과 같다. 기록은 component마다 0번 Removed·Added, 그다음 위 layer부터
// layer마다 component마다 Removed이고 되돌리기·다시 적용이 맞는다.
TEST(Terrain_EditLayerCollapseAll) {
    OpsScene scene(OpsLayerCount, true, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid hidden = CollapseAddLayer(scene, CollapseOtherHeight, false);
    REQUIRE(hidden != Guid{});
    const Guid guids[] = {OpsLayerGuid(OpsBase), OpsLayerGuid(OpsSplines), OpsLayerGuid(OpsUpper),
                          hidden};
    constexpr usize layerCount = OpsLayerCount + 1;
    ObjectHandle components[OpsClearComponents] = {};
    CollapseComponents(scene, components);

    Array<uint16> mergedBefore(TerrainAllocator());
    CollapseProcessedHeights(scene, mergedBefore);
    const AssetId paints[] = {OpsGrass, OpsRock, EngineTerrainHoleLayerId};
    int32 weightsBefore[CollapsePaintCount] = {};
    for (usize paint = 0; paint < CollapsePaintCount; ++paint) {
        weightsBefore[paint] = OpsMergedWeight(world, paints[paint]);
        CHECK(weightsBefore[paint] > 0);
    }

    TerrainEditLayerData before[OpsClearComponents][layerCount];
    for (usize index = 0; index < OpsClearComponents; ++index) {
        for (usize layer = 0; layer < layerCount; ++layer) {
            before[index][layer] = OpsEntryOf(world, components[index], guids[layer]).data;
        }
    }

    OpsPaintTable paintLayers;
    OpsRecordingSink sink;
    REQUIRE(CollapseAllTerrainEditLayers(world, scene.owner, paintLayers, sink));
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    REQUIRE(order.Size() == 1);
    CHECK(order[0] == guids[0]);
    TerrainEditLayerData results[OpsClearComponents];
    for (usize index = 0; index < OpsClearComponents; ++index) {
        CHECK(OpsEntryCount(world, components[index]) == 1);
        const OpsFoundEntry found = OpsEntryOf(world, components[index], guids[0]);
        REQUIRE(found.found);
        results[index] = OpsCloneEntry(found.data);
        CHECK(OpsSameHeights(results[index].heights, mergedBefore));
        CHECK(results[index].heightAlpha.IsEmpty());
        REQUIRE(results[index].weights.Size() == CollapsePaintCount);
        for (usize paint = 0; paint < CollapsePaintCount; ++paint) {
            CHECK(CollapseUniformPlane(results[index], paints[paint],
                                       static_cast<uint8>(weightsBefore[paint])));
        }
    }

    CHECK(sink.destroys == layerCount - 1);
    for (usize layer = 1; layer < OpsLayerCount; ++layer) {
        CHECK(
            !world.With<TerrainEditLayer>(scene.layers[layer], [](TerrainEditLayer&) noexcept {}));
    }

    CHECK(scene.TakeFullMerge());

    // 기록: component마다 0번 Removed·Added, 그다음 위 layer부터 layer마다 component마다 Removed.
    REQUIRE(sink.entries.Size() == OpsClearComponents * (CollapseReplaceRecords + layerCount - 1));
    for (usize index = 0; index < OpsClearComponents; ++index) {
        const OpsRecordedEntry& removed = sink.entries[index * CollapseReplaceRecords];
        const OpsRecordedEntry& added = sink.entries[index * CollapseReplaceRecords + 1];
        CollapseCheckRecord(removed, components[index], guids[0], TerrainLayerEntryChange::Removed,
                            0);
        CHECK(OpsSameEntry(removed.data, before[index][0]));
        CollapseCheckRecord(added, components[index], guids[0], TerrainLayerEntryChange::Added, 0);
        CHECK(OpsSameEntry(added.data, results[index]));
    }

    usize next = OpsClearComponents * CollapseReplaceRecords;
    for (usize layer = layerCount - 1; layer > 0; --layer) {
        for (usize index = 0; index < OpsClearComponents; ++index) {
            const OpsRecordedEntry& removed = sink.entries[next++];
            CollapseCheckRecord(removed, components[index], guids[layer],
                                TerrainLayerEntryChange::Removed, layer);
            CHECK(OpsSameEntry(removed.data, before[index][layer]));
        }
    }

    OpsApplyEntries(world, sink, true);
    for (usize index = 0; index < OpsClearComponents; ++index) {
        for (usize layer = 0; layer < layerCount; ++layer) {
            const OpsFoundEntry restored = OpsEntryOf(world, components[index], guids[layer]);
            REQUIRE(restored.found);
            CHECK(restored.position == layer);
            CHECK(OpsSameEntry(restored.data, before[index][layer]));
        }
    }

    OpsApplyEntries(world, sink, false);
    for (usize index = 0; index < OpsClearComponents; ++index) {
        CHECK(OpsEntryCount(world, components[index]) == 1);
        CHECK(OpsSameEntry(OpsEntryOf(world, components[index], guids[0]).data, results[index]));
    }

    // 합친 뒤 병합 처리 결과가 합치기 전과 같다(이 장면의 칠 layer는 정규화 대상이 아니다).
    Array<uint16> mergedAfter(TerrainAllocator());
    CollapseProcessedHeights(scene, mergedAfter);
    CHECK(OpsSameHeights(mergedAfter, mergedBefore));
    for (usize paint = 0; paint < CollapsePaintCount; ++paint) {
        CHECK(OpsMergedWeight(world, paints[paint]) == weightsBefore[paint]);
    }

    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// sink 기록이 중간에 실패하면 Collapse·Collapse All은 아무것도 바꾸지 않는다(예산 Warning도 없다).
// 예산을 넘는 기록은 기록이 모두 성공한 뒤 Warning이고 조작은 한다. 객체 없애기 실패는 Error와 그
// 오류이고 목록·항목은 이미 바뀌었다(호출자 Cancel).
TEST(Terrain_EditLayerCollapseSinkFailure) {
    OpsScene scene(OpsLayerCount, true, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    OpsPaintTable paintLayers;
    const Guid splines = OpsLayerGuid(OpsSplines);
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    ObjectHandle components[OpsClearComponents] = {};
    CollapseComponents(scene, components);
    TerrainEditLayerData before[OpsClearComponents];
    for (usize index = 0; index < OpsClearComponents; ++index) {
        before[index] = OpsEntryOf(world, components[index], OpsLayerGuid(OpsBase)).data;
    }

    const auto unchanged = [&]() noexcept {
        OpsCheckUnchanged(scene, order, OpsLayerCount, OpsLayerCount);
        for (usize index = 0; index < OpsClearComponents; ++index) {
            CHECK(OpsSameEntry(OpsEntryOf(world, components[index], OpsLayerGuid(OpsBase)).data,
                               before[index]));
        }

        CHECK(world.With<TerrainEditLayer>(scene.layers[OpsSplines],
                                           [](TerrainEditLayer&) noexcept {}));
    };

    OpsRecordingSink failing;
    failing.failAt = CollapseFailAt;
    failing.budget = 1;
    auto collapsed = CollapseTerrainEditLayer(world, scene.owner, splines, paintLayers, failing);
    REQUIRE(!collapsed);
    CHECK(collapsed.Error() == ErrorCode::Cancelled);
    CHECK(failing.entries.Size() == CollapseFailAt);
    CHECK(failing.destroys == 0);
    unchanged();
    CHECK(scene.logs.ToolErrors() == 1);

    OpsRecordingSink failingAll;
    failingAll.failAt = CollapseFailAt;
    failingAll.budget = 1;
    auto collapsedAll = CollapseAllTerrainEditLayers(world, scene.owner, paintLayers, failingAll);
    REQUIRE(!collapsedAll);
    CHECK(collapsedAll.Error() == ErrorCode::Cancelled);
    CHECK(failingAll.destroys == 0);
    unchanged();
    CHECK(scene.logs.ToolErrors() == 2);
    CHECK(scene.logs.ToolWarnings() == 0);

    // 예산 Warning(기록이 모두 성공한 뒤)과 객체 없애기 실패.
    OpsRecordingSink keeps;
    keeps.budget = 1;
    keeps.failDestroy = true;
    auto kept = CollapseTerrainEditLayer(world, scene.owner, splines, paintLayers, keeps);
    REQUIRE(!kept);
    CHECK(kept.Error() == ErrorCode::Cancelled);
    CHECK(keeps.destroys == 1);
    CHECK(keeps.entries.Size() ==
          OpsClearComponents * (CollapseReplaceRecords + CollapseRemoveRecords));
    CHECK(scene.logs.ToolWarnings() == 1);
    CHECK(scene.logs.LastToolWarning().Contains(StringView("more than the undo budget of 1 bytes"),
                                                StringComparison::CaseSensitive));
    CHECK(scene.logs.ToolErrors() == 3);
    Array<Guid> now(TerrainAllocator());
    scene.Order(now);
    CHECK(now.Size() == OpsLayerCount - 1);
    CHECK(!OpsEntryOf(world, scene.component, splines).found);
    CHECK(
        world.With<TerrainEditLayer>(scene.layers[OpsSplines], [](TerrainEditLayer&) noexcept {}));
    CHECK(!scene.HasMerge());
}

// 목록 쓰기(EditObjects)가 실패하면 Collapse·Collapse All은 아무것도 바꾸지 않는다(맞바꾸기는 목록
// 뒤다). 남은 기록은 되돌려도 결과가 같다. 실패 주입은 마지막 기록 뒤 시작한
// InteractiveEdit(Busy)다.
TEST(Terrain_EditLayerCollapseListFailure) {
    OpsScene scene(OpsLayerCount, true, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    OpsPaintTable paintLayers;
    const Guid heightAlphaField = OpsLayerField("heightAlpha");
    REQUIRE(heightAlphaField != Guid{});
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    ObjectHandle components[OpsClearComponents] = {};
    CollapseComponents(scene, components);
    TerrainEditLayerData before[OpsClearComponents][OpsLayerCount];
    for (usize index = 0; index < OpsClearComponents; ++index) {
        for (usize layer = 0; layer < OpsLayerCount; ++layer) {
            before[index][layer] = OpsEntryOf(world, components[index], OpsLayerGuid(layer)).data;
        }
    }

    const auto unchanged = [&]() noexcept {
        OpsCheckUnchanged(scene, order, OpsLayerCount, OpsLayerCount);
        for (usize index = 0; index < OpsClearComponents; ++index) {
            for (usize layer = 0; layer < OpsLayerCount; ++layer) {
                const OpsFoundEntry found =
                    OpsEntryOf(world, components[index], OpsLayerGuid(layer));
                REQUIRE(found.found);
                CHECK(found.position == layer);
                CHECK(OpsSameEntry(found.data, before[index][layer]));
            }
        }
    };
    const auto prepare = [&](OpsRecordingSink& sink, usize records) noexcept {
        sink.busyAfter = records - 1;
        sink.busyWorld = &world;
        sink.busyTarget = scene.layers[OpsUpper];
        sink.busyField = heightAlphaField;
    };

    OpsRecordingSink collapsing;
    prepare(collapsing, OpsClearComponents * (CollapseReplaceRecords + CollapseRemoveRecords));
    auto collapsed = CollapseTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsSplines),
                                              paintLayers, collapsing);
    REQUIRE(!collapsed);
    CHECK(collapsed.Error() == ErrorCode::Busy);
    REQUIRE(collapsing.busy.Cancel());
    CHECK(collapsing.destroys == 0);
    unchanged();
    CHECK(scene.logs.ToolErrors() == 1);
    OpsApplyEntries(world, collapsing, true);
    unchanged();

    OpsRecordingSink collapsingAll;
    prepare(collapsingAll, OpsClearComponents * (CollapseReplaceRecords + OpsLayerCount - 1));
    auto collapsedAll =
        CollapseAllTerrainEditLayers(world, scene.owner, paintLayers, collapsingAll);
    REQUIRE(!collapsedAll);
    CHECK(collapsedAll.Error() == ErrorCode::Busy);
    REQUIRE(collapsingAll.busy.Cancel());
    CHECK(collapsingAll.destroys == 0);
    unchanged();
    CHECK(scene.logs.ToolErrors() == 2);
    OpsApplyEntries(world, collapsingAll, true);
    unchanged();
    CHECK(scene.logs.ToolWarnings() == 0);
}

// 진행 중 InteractiveEdit가 있으면 Collapse·Collapse All은 아무것도 바꾸기 전에 Busy다(로그·기록
// 없음). 섞기 값 소스가 칠 layer를 모르면 원인 Error와 NotFound이고 아무것도 바꾸지 않는다.
TEST(Terrain_EditLayerCollapseBusyAndMissingBlend) {
    OpsScene scene(OpsLayerCount, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    OpsPaintTable paintLayers;
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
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
    auto collapsed =
        CollapseTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsSplines), paintLayers, sink);
    REQUIRE(!collapsed);
    CHECK(collapsed.Error() == ErrorCode::Busy);
    auto collapsedAll = CollapseAllTerrainEditLayers(world, scene.owner, paintLayers, sink);
    REQUIRE(!collapsedAll);
    CHECK(collapsedAll.Error() == ErrorCode::Busy);
    REQUIRE(edit.Value().Cancel());
    CHECK(sink.entries.IsEmpty());
    CHECK(sink.destroys == 0);
    OpsCheckUnchanged(scene, order, OpsLayerCount, 0);
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);

    OpsNoPaintLayers noPaint;
    auto unblended =
        CollapseTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsSplines), noPaint, sink);
    REQUIRE(!unblended);
    CHECK(unblended.Error() == ErrorCode::NotFound);
    const uint32 errors = scene.logs.ToolErrors();
    CHECK(errors > 0);
    auto unblendedAll = CollapseAllTerrainEditLayers(world, scene.owner, noPaint, sink);
    REQUIRE(!unblendedAll);
    CHECK(unblendedAll.Error() == ErrorCode::NotFound);
    CHECK(scene.logs.ToolErrors() == errors * 2);
    CHECK(sink.entries.IsEmpty());
    CHECK(sink.destroys == 0);
    OpsCheckUnchanged(scene, order, OpsLayerCount, 0);
    CHECK(scene.logs.ToolWarnings() == 0);
}

} // namespace rocks::test::terrain_edit_layer_ops::collapse_tests_file
#endif
