// 기록 맞바꾸기·layer 항목 적용 시험이다(Docs/Design/Terrain 5.7절 TN2d4a1 — 에디터 데이터 빌드):
// 쓰기가 넘긴 기록(component handle·평면 자리)을 거꾸로 맞바꾸면 쓰기 전 편집 원천과 byte가 같고
// 다시 맞바꾸면 쓰기 뒤와 같다(같은 평면 여러 번, HeightAlpha 평면 만들기, 가운데 weight 평면
// 빼기와 그 자리 되살리기, 0만 쓴 평면 없음). 거부는 아무것도 바꾸지 않는다. 항목 적용은 멱등이다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/Edit/TerrainChangeSwap.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TestSupport/Test.h>

#include "TerrainEditLayerOpsTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::change_swap_tests_file {

// component 하나(7 quad — 정점 8 × 8)와 그 layer(alpha 섞기)다.
inline constexpr int32 SwapQuads = 7;
inline constexpr int32 SwapLast = SwapQuads;
inline constexpr Guid SwapLayer{21, 1};
inline constexpr Guid SwapTopLayer{21, 2};
inline constexpr AssetId SwapGrass{Guid{22, 1}};
inline constexpr AssetId SwapRock{Guid{22, 2}};
inline constexpr AssetId SwapSand{Guid{22, 3}};
inline constexpr AssetId SwapMoss{Guid{22, 4}};
// 기록이 싣는 component handle이다(World 없는 묶음이라 값만 본다).
inline constexpr ObjectHandle SwapHandle{1, 3, 1};
// 시험 값이다.
inline constexpr uint16 SwapHeightBase = 100;
inline constexpr uint16 SwapHeightSecond = 200;
inline constexpr uint16 SwapAlphaValue = 5000;
inline constexpr uint8 SwapWeightValue = 10;
// 가운데 weight 평면(Rock)의 자리다.
inline constexpr usize SwapMiddlePlane = 1;

// 쓰기 기록을 사본으로 쥐는 sink다(쥔 값·쥔 평면 있음 — 에디터 단계가 쥐는 것과 같다).
struct SwapHeld {
    TerrainChangeRecord where;
    Array<uint16> held16{TerrainAllocator()};
    Array<uint8> held8{TerrainAllocator()};
    bool exists = true;
};

class SwapSink final : public TerrainChangeSink {
public:
    Result<void> RecordChange(const TerrainChangeRecord& change) noexcept override {
        SwapHeld held;
        held.where = change;
        held.where.before16 = {};
        held.where.before8 = {};
        held.exists = change.planeExisted;
        if (auto appended = held.held16.TryAppend(change.before16); !appended) {
            return appended;
        }

        if (auto appended = held.held8.TryAppend(change.before8); !appended) {
            return appended;
        }

        return records.TryPushBack(Move(held));
    }

    Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept override {
        (void)entry;
        return Result<void>::Success();
    }

    Array<SwapHeld> records{TerrainAllocator()};
};

// component 하나와 layer 하나(SwapLayer)의 묶음이다.
struct SwapScene {
    TerrainComponentEditData data;
    TerrainEditComponent components[1];
    TerrainEditLayerState layers[1];
    SwapSink sink;
    bool ready = false;

    SwapScene() noexcept {
        auto created = TerrainComponentEditData::TryCreate(SwapQuads);
        if (!created) {
            return;
        }

        data = Move(created.Value());
        if (!data.TryAddLayer(SwapLayer)) {
            return;
        }

        components[0] = TerrainEditComponent{IntVec2(0, 0), &data, SwapHandle};
        layers[0].layerGuid = SwapLayer;
        // alpha 섞기 layer만 HeightAlpha를 쓴다(5.2절).
        layers[0].heightBlendMode = TerrainHeightBlendMode::AlphaBlend;
        ready = true;
    }

    Result<TerrainEditData> Open() noexcept {
        return TerrainEditData::Create(SwapQuads, Span<const TerrainEditComponent>(components),
                                       Span<const TerrainEditLayerState>(layers), sink);
    }

    TerrainEditLayerData& Layer() noexcept {
        return *data.FindLayer(SwapLayer);
    }
};

TerrainEditLayerData SwapClone(const TerrainEditLayerData& layer) noexcept {
    auto cloned = layer.TryClone();
    if (!cloned) {
        platform::Fatal("Terrain change swap test layer could not be cloned");
    }

    return Move(cloned.Value());
}

// 사각형 정점 수다.
usize SwapRectCount(const TerrainVertexRect& rect) noexcept {
    return static_cast<usize>(rect.max.x - rect.min.x + 1) *
           static_cast<usize>(rect.max.y - rect.min.y + 1);
}

// 기록 first부터 끝까지를 거꾸로(undo) 또는 차례로(redo) 맞바꾼다.
void SwapRecords(SwapScene& scene, usize first, bool undo) noexcept {
    const usize count = scene.sink.records.Size() - first;
    for (usize step = 0; step < count; ++step) {
        SwapHeld& held = scene.sink.records[first + (undo ? count - 1 - step : step)];
        CHECK(TerrainSwapChangeRect(scene.data, held.where, held.held16.View(), held.held8.View(),
                                    held.exists));
    }
}

void SwapFill(Array<uint16>& out, const TerrainVertexRect& rect, uint16 base) noexcept {
    const usize count = SwapRectCount(rect);
    REQUIRE(out.TryResize(count));
    for (usize index = 0; index < count; ++index) {
        out[index] = static_cast<uint16>(base + index);
    }
}

// rect에 layerInfo weight value를 쓴다(0이면 평면이 모두 0이 될 때 빠진다).
void SwapPaint(TerrainEditData& edit, const AssetId& layerInfo, const TerrainVertexRect& rect,
               uint8 value) noexcept {
    Array<uint8> values(TerrainAllocator());
    REQUIRE(values.TryResize(SwapRectCount(rect)));
    for (uint8& weight : values) {
        weight = value;
    }

    REQUIRE(edit.WriteWeights(SwapLayer, layerInfo, rect, values.View()));
}

// 높이 두 번(겹친 사각형)과 HeightAlpha 평면 만들기: 기록에 component handle이 실리고, 거꾸로
// 맞바꾸면 쓰기 전(alpha 평면 없음), 다시 맞바꾸면 쓰기 뒤와 byte가 같다.
TEST(Terrain_ChangeSwapHeightsAndAlpha) {
    SwapScene scene;
    REQUIRE(scene.ready);
    auto edit = scene.Open();
    REQUIRE(edit);
    const TerrainEditLayerData before = SwapClone(scene.Layer());

    const TerrainVertexRect first{IntVec2(1, 1), IntVec2(3, 2)};
    const TerrainVertexRect second{IntVec2(2, 2), IntVec2(4, 4)};
    const TerrainVertexRect alphaRect{IntVec2(0, 0), IntVec2(2, 2)};
    const TerrainVertexRect alphaSecond{IntVec2(4, 4), IntVec2(SwapLast, SwapLast)};
    Array<uint16> values(TerrainAllocator());
    SwapFill(values, first, SwapHeightBase);
    REQUIRE(edit.Value().WriteHeights(SwapLayer, first, values.View()));
    SwapFill(values, second, SwapHeightSecond);
    REQUIRE(edit.Value().WriteHeights(SwapLayer, second, values.View()));
    SwapFill(values, alphaRect, SwapAlphaValue);
    REQUIRE(edit.Value().WriteHeightAlpha(SwapLayer, alphaRect, values.View()));
    SwapFill(values, alphaSecond, SwapAlphaValue);
    REQUIRE(edit.Value().WriteHeightAlpha(SwapLayer, alphaSecond, values.View()));
    const TerrainEditLayerData after = SwapClone(scene.Layer());
    CHECK(!after.heightAlpha.IsEmpty());

    REQUIRE(scene.sink.records.Size() == 4);
    for (const SwapHeld& held : scene.sink.records) {
        CHECK(held.where.component == SwapHandle);
        CHECK(held.where.planeIndex == 0);
    }

    CHECK(scene.sink.records[1].exists);
    CHECK(!scene.sink.records[2].exists);
    CHECK(scene.sink.records[3].exists);

    SwapRecords(scene, 0, true);
    CHECK(OpsSameEntry(scene.Layer(), before));
    CHECK(scene.Layer().heightAlpha.IsEmpty());
    SwapRecords(scene, 0, false);
    CHECK(OpsSameEntry(scene.Layer(), after));
    SwapRecords(scene, 0, true);
    CHECK(OpsSameEntry(scene.Layer(), before));
}

// 처음 칠할 평면 셋(Grass 전체, Rock 일부, Sand 전체)과 그 뒤 쓰기의 평면 자리다.
inline constexpr usize SwapPaintedPlanes = 3;
// Rock을 뺀 뒤 Moss가 붙는 자리와 그 뒤 0만 쓴 Clay의 자리(목록 길이)다.
inline constexpr usize SwapMossPlane = 2;
inline constexpr usize SwapClayPlane = 3;
inline constexpr AssetId SwapClay{Guid{22, 5}};

// weight 평면 Grass·Rock(일부 사각형)·Sand를 칠한 뒤 Rock을 같은 사각형에 0으로 쓰면 그 자리(1)에서
// 빠지고, 이어 Moss를 일부 사각형에 칠하면 끝(2)에 붙고, 평면 없는 Clay에 0만 쓰면 평면이 없다(쥔
// 쪽·지금 쪽 모두 없음). 빼기 뒤 기록만 거꾸로 맞바꾸면 Rock이 같은 자리로 돌아오고, 모든 기록을
// 거꾸로 맞바꾸면 평면이 없던 처음과 byte가 같으며, 다시 맞바꾸면 쓰기 뒤와 같다.
TEST(Terrain_ChangeSwapWeightPlaneOrder) {
    SwapScene scene;
    REQUIRE(scene.ready);
    auto edit = scene.Open();
    REQUIRE(edit);
    const TerrainVertexRect whole{IntVec2(0, 0), IntVec2(SwapLast, SwapLast)};
    const TerrainVertexRect patch{IntVec2(1, 1), IntVec2(3, 3)};
    const TerrainVertexRect mossPatch{IntVec2(2, 2), IntVec2(4, 4)};
    const TerrainEditLayerData empty = SwapClone(scene.Layer());

    SwapPaint(edit.Value(), SwapGrass, whole, SwapWeightValue);
    SwapPaint(edit.Value(), SwapRock, patch, SwapWeightValue);
    SwapPaint(edit.Value(), SwapSand, whole, SwapWeightValue);
    REQUIRE(scene.Layer().weights.Size() == SwapPaintedPlanes);
    const usize firstRemoval = scene.sink.records.Size();
    const TerrainEditLayerData painted = SwapClone(scene.Layer());

    SwapPaint(edit.Value(), SwapRock, patch, 0);
    SwapPaint(edit.Value(), SwapMoss, mossPatch, SwapWeightValue);
    SwapPaint(edit.Value(), SwapClay, whole, 0);
    REQUIRE(scene.Layer().weights.Size() == SwapPaintedPlanes);
    CHECK(scene.Layer().weights[SwapMiddlePlane].layerInfo == SwapSand);
    CHECK(scene.Layer().weights[SwapMossPlane].layerInfo == SwapMoss);
    const TerrainEditLayerData after = SwapClone(scene.Layer());

    REQUIRE(scene.sink.records.Size() == firstRemoval + 3);
    const SwapHeld& rock = scene.sink.records[firstRemoval];
    CHECK(rock.where.planeIndex == SwapMiddlePlane);
    CHECK(rock.exists);
    const SwapHeld& moss = scene.sink.records[firstRemoval + 1];
    CHECK(moss.where.planeIndex == SwapMossPlane);
    CHECK(!moss.exists);
    const SwapHeld& clay = scene.sink.records[firstRemoval + 2];
    CHECK(clay.where.planeIndex == SwapClayPlane);
    CHECK(!clay.exists);

    SwapRecords(scene, firstRemoval, true);
    CHECK(OpsSameEntry(scene.Layer(), painted));
    CHECK(scene.Layer().weights[SwapMiddlePlane].layerInfo == SwapRock);
    SwapRecords(scene, firstRemoval, false);
    CHECK(OpsSameEntry(scene.Layer(), after));

    SwapRecords(scene, 0, true);
    CHECK(OpsSameEntry(scene.Layer(), empty));
    CHECK(scene.Layer().weights.IsEmpty());
    SwapRecords(scene, 0, false);
    CHECK(OpsSameEntry(scene.Layer(), after));
}

// 거부 하나를 본다: 그 오류이고 편집 원천·쥔 값·쥔 평면 있음이 그대로다.
void SwapRefused(SwapScene& scene, const TerrainChangeRecord& where, Span<uint16> held16,
                 Span<uint8> held8, bool exists, ErrorCode expected) noexcept {
    const TerrainEditLayerData before = SwapClone(scene.Layer());
    Array<uint16> kept16(TerrainAllocator());
    REQUIRE(kept16.TryAppend(Span<const uint16>(held16)));
    Array<uint8> kept8(TerrainAllocator());
    REQUIRE(kept8.TryAppend(Span<const uint8>(held8)));
    bool flag = exists;
    auto swapped = TerrainSwapChangeRect(scene.data, where, held16, held8, flag);
    REQUIRE(!swapped);
    CHECK(swapped.Error() == expected);
    CHECK(flag == exists);
    CHECK(OpsSameEntry(scene.Layer(), before));
    for (usize index = 0; index < held16.Size(); ++index) {
        CHECK(held16[index] == kept16[index]);
    }

    for (usize index = 0; index < held8.Size(); ++index) {
        CHECK(held8[index] == kept8[index]);
    }
}

// 거부 시험의 사각형(2 × 2)과 그 정점 수다.
inline constexpr usize SwapSmallCount = 4;
// 그 밖에 남겨 둔 값이다(뺄 평면이 모두 0이 아닌 경우).
inline constexpr uint8 SwapStrayWeight = 7;
inline constexpr uint16 SwapStrayAlpha = 9;

// 거부는 아무것도 바꾸지 않는다: 없는 layer NotFound, component 밖·뒤집힌 사각형과 쥔 값 길이
// 틀림(높이·weight)·null layerInfo·평면 자리가 목록 길이를 넘음 InvalidArgument, 뺄 평면의 사각형
// 밖이 0이 아니거나 alpha 평면이 있거나 쥔 값이 0이 아니면 CorruptData(HeightAlpha·Weights). 둘 다
// 없는 기록은 아무것도 하지 않고 쥔 값·표지도 그대로다.
TEST(Terrain_ChangeSwapRefusals) {
    SwapScene scene;
    REQUIRE(scene.ready);
    Array<uint16> held16(TerrainAllocator());
    REQUIRE(held16.TryResize(SwapSmallCount));
    Array<uint8> held8(TerrainAllocator());
    REQUIRE(held8.TryResize(SwapSmallCount));
    const TerrainVertexRect small{IntVec2(0, 0), IntVec2(1, 1)};

    TerrainChangeRecord where;
    where.layerGuid = SwapTopLayer;
    where.plane = TerrainChangePlane::Heights;
    where.localRect = small;
    SwapRefused(scene, where, held16.View(), {}, true, ErrorCode::NotFound);

    where.layerGuid = SwapLayer;
    where.localRect = {IntVec2(SwapLast, 0), IntVec2(SwapLast + 1, 1)};
    SwapRefused(scene, where, held16.View(), {}, true, ErrorCode::InvalidArgument);
    where.localRect = {IntVec2(1, 1), IntVec2(0, 0)};
    SwapRefused(scene, where, held16.View(), {}, true, ErrorCode::InvalidArgument);
    where.localRect = {IntVec2(0, 0), IntVec2(2, 1)};
    SwapRefused(scene, where, held16.View(), {}, true, ErrorCode::InvalidArgument);

    where.plane = TerrainChangePlane::Weights;
    where.layerInfo = SwapGrass;
    where.localRect = {IntVec2(0, 0), IntVec2(2, 1)};
    SwapRefused(scene, where, {}, held8.View(), true, ErrorCode::InvalidArgument);
    where.localRect = small;
    where.layerInfo = AssetId{};
    SwapRefused(scene, where, {}, held8.View(), true, ErrorCode::InvalidArgument);
    where.layerInfo = SwapGrass;
    where.planeIndex = 1;
    SwapRefused(scene, where, {}, held8.View(), true, ErrorCode::InvalidArgument);

    // 둘 다 없음: 아무것도 하지 않는다(쥔 값·표지 그대로).
    where.planeIndex = 0;
    held8[0] = SwapStrayWeight;
    bool absent = false;
    REQUIRE(TerrainSwapChangeRect(scene.data, where, {}, held8.View(), absent));
    CHECK(!absent);
    CHECK(held8[0] == SwapStrayWeight);
    CHECK(scene.Layer().weights.IsEmpty());
    held8[0] = 0;

    // 뺄 weight 평면: 사각형 밖에 값이 있거나, alpha 평면이 있거나, 쥔 값이 0이 아니면 CorruptData.
    auto added = scene.Layer().TryAddWeights(SwapGrass, scene.data.VertexCount());
    REQUIRE(added);
    TerrainEditLayerWeights& grass = *added.Value();
    grass.weights[grass.weights.Size() - 1] = SwapStrayWeight;
    SwapRefused(scene, where, {}, held8.View(), false, ErrorCode::CorruptData);
    grass.weights[grass.weights.Size() - 1] = 0;
    REQUIRE(grass.alpha.TryResize(scene.data.VertexCount()));
    SwapRefused(scene, where, {}, held8.View(), false, ErrorCode::CorruptData);
    grass.alpha.Reset();
    held8[0] = SwapStrayWeight;
    SwapRefused(scene, where, {}, held8.View(), false, ErrorCode::CorruptData);
    held8[0] = 0;
    bool removable = false;
    REQUIRE(TerrainSwapChangeRect(scene.data, where, {}, held8.View(), removable));
    CHECK(removable);
    CHECK(scene.Layer().weights.IsEmpty());

    // 뺄 HeightAlpha 평면: 사각형 밖에 값이 있으면 CorruptData.
    where.plane = TerrainChangePlane::HeightAlpha;
    where.layerInfo = AssetId{};
    REQUIRE(scene.Layer().heightAlpha.TryResize(scene.data.VertexCount()));
    scene.Layer().heightAlpha[scene.Layer().heightAlpha.Size() - 1] = SwapStrayAlpha;
    SwapRefused(scene, where, held16.View(), {}, false, ErrorCode::CorruptData);
}

TerrainLayerEntryRecord SwapEntry(const Guid& layerGuid, TerrainLayerEntryChange change,
                                  usize position) noexcept {
    TerrainLayerEntryRecord entry;
    entry.component = SwapHandle;
    entry.layerGuid = layerGuid;
    entry.change = change;
    entry.position = position;
    return entry;
}

// 항목 적용은 같은 방향을 두 번 해도 같다(멱등).
inline constexpr usize SwapRounds = 2;

// 항목 적용: Added(null)는 redo가 중립 항목을 넣고 undo가 뺀다. Removed는 redo가 빼고 undo가 같은
// 자리에 그 내용을 넣는다. Added(내용)는 redo가 그 사본을 넣고 undo가 뺀다. 두 번 적용해도
// 같다(멱등). 거부: 넣을 Removed 내용이 null, 자리가 목록 길이를 넘음, 내용 GUID가 다름 — 모두
// InvalidArgument이고 아무것도 바꾸지 않는다.
TEST(Terrain_ApplyLayerEntry) {
    SwapScene scene;
    REQUIRE(scene.ready);
    TerrainComponentEditData& data = scene.data;
    const TerrainLayerEntryRecord added =
        SwapEntry(SwapTopLayer, TerrainLayerEntryChange::Added, 1);
    for (usize round = 0; round < SwapRounds; ++round) {
        REQUIRE(TerrainApplyLayerEntry(data, added, TerrainRecordDirection::Redo));
        REQUIRE(data.layers.Size() == 2);
        CHECK(data.layers[1].layerGuid == SwapTopLayer);
        CHECK(OpsAllHeights(data.layers[1], TerrainHeightCodec::DefaultHeight));
        CHECK(data.layers[1].heightAlpha.IsEmpty());
        CHECK(data.layers[1].weights.IsEmpty());
    }

    for (usize round = 0; round < SwapRounds; ++round) {
        REQUIRE(TerrainApplyLayerEntry(data, added, TerrainRecordDirection::Undo));
        REQUIRE(data.layers.Size() == 1);
    }

    const TerrainVertexRect whole{IntVec2(0, 0), IntVec2(SwapLast, SwapLast)};
    Array<uint16> values(TerrainAllocator());
    SwapFill(values, whole, SwapHeightBase);
    for (usize index = 0; index < values.Size(); ++index) {
        scene.Layer().heights[index] = values[index];
    }

    const TerrainEditLayerData kept = SwapClone(scene.Layer());
    TerrainLayerEntryRecord removed = SwapEntry(SwapLayer, TerrainLayerEntryChange::Removed, 0);
    removed.removed = &kept;
    for (usize round = 0; round < SwapRounds; ++round) {
        REQUIRE(TerrainApplyLayerEntry(data, removed, TerrainRecordDirection::Redo));
        CHECK(data.layers.IsEmpty());
    }

    TerrainLayerEntryRecord orphan = removed;
    orphan.removed = nullptr;
    auto noContent = TerrainApplyLayerEntry(data, orphan, TerrainRecordDirection::Undo);
    REQUIRE(!noContent);
    CHECK(noContent.Error() == ErrorCode::InvalidArgument);
    TerrainLayerEntryRecord far = removed;
    far.position = 1;
    auto pastEnd = TerrainApplyLayerEntry(data, far, TerrainRecordDirection::Undo);
    REQUIRE(!pastEnd);
    CHECK(pastEnd.Error() == ErrorCode::InvalidArgument);
    TerrainLayerEntryRecord other = removed;
    other.layerGuid = SwapTopLayer;
    auto mismatch = TerrainApplyLayerEntry(data, other, TerrainRecordDirection::Undo);
    REQUIRE(!mismatch);
    CHECK(mismatch.Error() == ErrorCode::InvalidArgument);
    CHECK(data.layers.IsEmpty());

    for (usize round = 0; round < SwapRounds; ++round) {
        REQUIRE(TerrainApplyLayerEntry(data, removed, TerrainRecordDirection::Undo));
        REQUIRE(data.layers.Size() == 1);
        CHECK(OpsSameEntry(data.layers[0], kept));
    }

    TerrainEditLayerData content = SwapClone(kept);
    content.layerGuid = SwapTopLayer;
    TerrainLayerEntryRecord replaced = SwapEntry(SwapTopLayer, TerrainLayerEntryChange::Added, 0);
    replaced.added = &content;
    for (usize round = 0; round < SwapRounds; ++round) {
        REQUIRE(TerrainApplyLayerEntry(data, replaced, TerrainRecordDirection::Redo));
        REQUIRE(data.layers.Size() == 2);
        CHECK(OpsSameEntry(data.layers[0], content));
        CHECK(OpsSameEntry(data.layers[1], kept));
    }

    for (usize round = 0; round < SwapRounds; ++round) {
        REQUIRE(TerrainApplyLayerEntry(data, replaced, TerrainRecordDirection::Undo));
        REQUIRE(data.layers.Size() == 1);
        CHECK(OpsSameEntry(data.layers[0], kept));
    }
}

// weight 평면 기록의 적용이다: 주인 바꾸기, 빼기와 있던 자리에 다시 넣기, 멱등, 거부.
TEST(Terrain_ApplyWeightPlane) {
    SwapScene scene;
    REQUIRE(scene.ready);
    TerrainComponentEditData& data = scene.data;
    TerrainEditLayerData& layer = scene.Layer();
    const usize count = data.VertexCount();
    for (const AssetId& info : {SwapGrass, SwapRock, SwapSand}) {
        TerrainEditLayerWeights plane;
        plane.layerInfo = info;
        REQUIRE(plane.weights.TryResize(count));
        plane.weights[0] = SwapWeightValue;
        REQUIRE(layer.weights.TryPushBack(Move(plane)));
    }

    REQUIRE(layer.weights[SwapMiddlePlane].alpha.TryResize(count));
    layer.weights[SwapMiddlePlane].alpha[1] = SwapAlphaValue;
    const TerrainEditLayerData before = SwapClone(layer);

    TerrainWeightPlaneRecord moved;
    moved.layerGuid = SwapLayer;
    moved.planeIndex = SwapMiddlePlane;
    moved.layerInfo = SwapRock;
    moved.replacement = SwapMoss;
    for (usize round = 0; round < SwapRounds; ++round) {
        REQUIRE(TerrainApplyWeightPlane(data, moved, TerrainRecordDirection::Redo));
        CHECK(layer.weights[SwapMiddlePlane].layerInfo == SwapMoss);
    }

    for (usize round = 0; round < SwapRounds; ++round) {
        REQUIRE(TerrainApplyWeightPlane(data, moved, TerrainRecordDirection::Undo));
        CHECK(OpsSameEntry(layer, before));
    }

    TerrainWeightPlaneRecord removed = moved;
    removed.replacement = AssetId{};
    removed.removed = &before.weights[SwapMiddlePlane];
    for (usize round = 0; round < SwapRounds; ++round) {
        REQUIRE(TerrainApplyWeightPlane(data, removed, TerrainRecordDirection::Redo));
        CHECK(layer.weights.Size() == 2 && layer.FindWeights(SwapRock) == nullptr);
    }

    const auto failed = [&](const TerrainWeightPlaneRecord& record, TerrainRecordDirection where,
                            ErrorCode expected) noexcept {
        auto applied = TerrainApplyWeightPlane(data, record, where);
        return !applied && applied.Error() == expected && layer.weights.Size() == 2;
    };
    TerrainWeightPlaneRecord orphan = removed;
    orphan.removed = nullptr;
    CHECK(failed(orphan, TerrainRecordDirection::Undo, ErrorCode::InvalidArgument));
    TerrainWeightPlaneRecord far = removed;
    far.planeIndex = 3;
    CHECK(failed(far, TerrainRecordDirection::Undo, ErrorCode::InvalidArgument));
    TerrainWeightPlaneRecord other = removed;
    other.layerGuid = SwapTopLayer;
    CHECK(failed(other, TerrainRecordDirection::Undo, ErrorCode::NotFound));
    TerrainWeightPlaneRecord same = moved;
    same.replacement = SwapRock;
    CHECK(failed(same, TerrainRecordDirection::Redo, ErrorCode::InvalidArgument));
    // 두 주인의 평면이 모두 없거나 모두 있으면 순서를 벗어난 기록이다.
    CHECK(failed(moved, TerrainRecordDirection::Redo, ErrorCode::CorruptData));
    TerrainWeightPlaneRecord both = moved;
    both.layerInfo = SwapGrass;
    both.replacement = SwapSand;
    CHECK(failed(both, TerrainRecordDirection::Redo, ErrorCode::CorruptData));

    for (usize round = 0; round < SwapRounds; ++round) {
        REQUIRE(TerrainApplyWeightPlane(data, removed, TerrainRecordDirection::Undo));
        CHECK(OpsSameEntry(layer, before));
    }
}

// 두 component(주인 (0, 0)·region (63, 0))에 걸친 쓰기의 기록마다 component handle이
// TerrainWorldEdit::Open의 그 입력 handle(ComponentAt)이고 두 component가 모두 나온다.
TEST(Terrain_ChangeRecordComponentHandles) {
    OpsScene scene(OpsLayerCount, false, true);
    REQUIRE(scene.ready);
    SwapSink sink;
    auto edit = TerrainWorldEdit::Open(scene.GetWorld(), OpsTerrainGuid(), sink);
    REQUIRE(edit);
    const TerrainVertexRect across{IntVec2(OpsQuads - 2, 1), IntVec2(OpsQuads + 2, 3)};
    Array<uint16> values(TerrainAllocator());
    SwapFill(values, across, SwapHeightBase);
    REQUIRE(edit.Value().Data().WriteHeights(OpsLayerGuid(OpsBase), across, values.View()));
    REQUIRE(sink.records.Size() == 2);
    bool sawOwner = false;
    bool sawRegion = false;
    for (const SwapHeld& held : sink.records) {
        const usize index = static_cast<usize>(held.where.componentIndex);
        REQUIRE(index < edit.Value().ComponentCount());
        CHECK(held.where.component == edit.Value().ComponentAt(index));
        sawOwner = sawOwner || held.where.component == scene.component;
        sawRegion = sawRegion || held.where.component == scene.regionComponent;
    }

    CHECK(sawOwner);
    CHECK(sawRegion);
}

} // namespace rocks::test::terrain_edit_layer_ops::change_swap_tests_file
#endif
