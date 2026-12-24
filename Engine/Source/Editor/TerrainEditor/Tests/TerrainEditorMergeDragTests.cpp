// 지형 병합 처리기의 끄는 동안 병합과 프레임 처리 지점 시험이다(Docs/Design/Terrain 5.7절 TN2d4c2 —
// 에디터 데이터 빌드): 설정 끔(문맥 없음·미등록)이면 끄는 동안 예약하지 않고 놓을 때(changed가 아닌
// Commit 포함) 한 번, 끄는 중 설정 바꾸기, 켬이면 갱신마다 예약하고 Tick이 높이를 병합하며 경계는
// 놓을 때 그 Transaction에 쓰고 undo가 되돌림(충돌은 미루는 동안 그대로·놓기·undo·redo 뒤 다시
// 만듦), 켬 Cancel은 원래대로·기록 0, 칠 layer 집합이 바뀌는 weight는 놓을 때 배치와 함께, 지형
// 이동은 설정을 따르고 켬이면 높이만 예약해 Tick이 법선을 병합, 끄는 동안 지속 실패는 Warning 한
// 번(떼었다 달면 풀림)·Transaction 없이 끈 실패는 놓은 뒤 Tick이 다시, Transaction 없는 끌기 뒤
// Tick이 미룬 쓰기를 마저 함, Tick 규칙(뗀 뒤·마커 없음·열린 Transaction·기록 없는 구간 Busy·기록
// 없는 구간 밖 편집).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/TerrainModule.h>
#include <Terrain/TerrainSettings.generated.h>
#include <Terrain/TerrainSettings.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>

#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::merge_drag_tests_file {

using editor::TransactionScope;

namespace {

constexpr TerrainMergeKind DragAllKinds = TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap;

// 끄는 동안 병합을 켜는 Engine 층이다.
constexpr const char* DragEnabledText =
    R"({ "Terrain": { "updateEditLayersDuringInteractiveChanges": true } })";

// 위 layer를 끌어 바꾸는 높이 alpha 값이다(시작 값 1과 다르다).
constexpr float DragAlphaLow = 0.0f;
constexpr float DragAlphaMid = 0.5f;
constexpr float DragAlphaQuarter = 0.25f;

// 지형 이동 시험의 Z scale 값이다(기본 1과 다르다).
constexpr double DragScaleZ = 2.0;
constexpr double DragScaleZAgain = 3.0;

// 법선 시험의 아래 layer 경사다(x 한 칸마다 더하는 16 bit 높이).
constexpr uint16 DragSlopeStep = 8;

// 지형 프로젝트 설정을 등록한 설정 문맥이다(enabled면 끄는 동안 병합을 켠 층을 얹는다).
struct DragSettings {
    explicit DragSettings(bool enabled) noexcept {
        rocks::config::ConfigContext& context = fixture.Context();
        ready = RegisterTerrainTypes(fixture.registration).IsOk() &&
                context.RegisterSettings<TerrainSettings>().IsOk() && (!enabled || Enable().IsOk());
    }

    // 끄는 동안 병합을 켠다(층을 얹고 Sync).
    Result<void> Enable() noexcept {
        rocks::config::ConfigContext& context = fixture.Context();
        if (auto added = context.AddLayerText(rocks::config::ConfigLayer::Engine, "Engine.json5",
                                              "Engine", "<engine>", StringView(DragEnabledText));
            !added) {
            return added;
        }

        return context.Sync();
    }

    rocks::config::ConfigContext* Context() noexcept {
        return &fixture.Context();
    }

    rocks::test::config::ConfigFixture fixture;
    bool ready = false;
};

// 칠 layer 섞기 값 소스다: 부른 수를 세고 fail이면 NotFound다.
class DragPaint final : public TerrainPaintLayerSource {
public:
    Result<void> Find(const AssetId& layerInfo, TerrainPaintLayerBlend& out) noexcept override {
        ++calls;
        if (fail) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        return table.Find(layerInfo, out);
    }

    OpsPaintTable table;
    uint32 calls = 0;
    bool fail = false;
};

// edit layer alpha 끌기 쓰기다(weight면 weightAlpha, 아니면 heightAlpha — 값이 같으면 changed가
// 아니다).
struct DragAlphaWrite {
    World* world = nullptr;
    float value = 0.0f;
    bool weight = false;
};

EditWrite DragWriteAlpha(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    auto& write = *static_cast<DragAlphaWrite*>(user);
    EditWrite result;
    auto written =
        write.world->With<TerrainEditLayer>(object, [&](TerrainEditLayer& layer) noexcept {
            float& alpha = write.weight ? layer.weightAlpha : layer.heightAlpha;
            result.changed = alpha != write.value;
            alpha = write.value;
            result.state = EditWriteState::Written;
        });
    if (!written) {
        result.state = EditWriteState::NotWritten;
        result.error = written.Error();
    }

    return result;
}

// type의 필드 text를 path에 읽는다.
bool DragParsePath(World& world, TypeId type, const char* text, PropertyPathBuffer& path) noexcept {
    auto lease = world.Objects().Types().Acquire(type);
    return lease && ParsePropertyPath(lease.Value(), StringView(text), path);
}

// 위 layer alpha 필드(field — heightAlpha·weightAlpha)의 Interactive 끌기를 연다.
Result<InteractiveEdit> DragBeginAlpha(EditorScene& editor, PropertyPathBuffer& path,
                                       const char* field = "heightAlpha") noexcept {
    World& world = editor.GetWorld();
    if (!DragParsePath(world, ObjectTypeIdOf<TerrainStandardLayer>(), field, path)) {
        return Result<InteractiveEdit>::Failure(ErrorCode::InvalidArgument);
    }

    const ObjectHandle objects[] = {editor.scene.layers[OpsUpper]};
    const EditItem items[] = {{path.View(), EditChangeKind::Interactive}};
    return InteractiveEdit::Begin(world.Objects(), world.Access(),
                                  {objects, items, EditOrigin::Tool});
}

// 경로 double 값 끌기 쓰기다(PathWrite — setter 경유, EditCommands 끌기와 같다).
struct DragPathWrite {
    World* world = nullptr;
    const PropertyPathBuffer* path = nullptr;
    double value = 0.0;
};

EditWrite DragWritePath(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    auto& write = *static_cast<DragPathWrite*>(user);
    SystemAllocator allocator;
    FieldValue field(allocator);
    field.kind = ValueKind::Float64;
    field.float64 = write.value;
    if (auto written = PathWrite(write.world->Objects(), write.world->Access(), object,
                                 write.path->View(), field);
        !written) {
        return EditWrite{EditWriteState::NotWritten, false, written.Error()};
    }

    return EditWrite{EditWriteState::Written, true, ErrorCode::None};
}

// object의 double 필드(path)를 kind로 쓰는 편집이다(출처 Tool).
Result<EditOutcome> DragEditDouble(World& world, ObjectHandle object,
                                   const PropertyPathBuffer& path, double value,
                                   EditChangeKind kind) noexcept {
    SystemAllocator allocator;
    FieldValue field(allocator);
    field.kind = ValueKind::Float64;
    field.float64 = value;
    const ObjectHandle objects[] = {object};
    return EditField(world.Objects(), world.Access(), objects, path.View(), field, kind,
                     EditOrigin::Tool);
}

// component의 병합 높이다.
Array<uint16> DragHeights(World& world, ObjectHandle component) noexcept {
    Array<uint16> heights(TerrainAllocator());
    CHECK(world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        REQUIRE(value.EditData() != nullptr);
        CHECK(heights.TryAppend(value.EditData()->merged.heights.View()));
    }));
    return heights;
}

bool DragSameHeights(const Array<uint16>& left, const Array<uint16>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 장면 component((0, 0) 칸) 충돌 짝의 높이다(데이터가 없으면 빈 배열).
Array<uint16> DragCollisionHeights(OpsScene& scene) noexcept {
    Array<uint16> heights(TerrainAllocator());
    const TerrainInfo* info = scene.Subsystem().FindInfo(OpsTerrainGuid());
    CHECK(info != nullptr);
    const ObjectHandle pair =
        info != nullptr ? info->FindCollisionComponent(IntVec2{0, 0}) : ObjectHandle{};
    CHECK(!pair.IsNull());
    if (pair.IsNull()) {
        return heights;
    }

    CHECK(scene.GetWorld().With<TerrainCollisionComponent>(
        pair, [&](TerrainCollisionComponent& value) noexcept {
            if (value.CollisionData() != nullptr) {
                CHECK(heights.TryAppend(value.CollisionData()->heights.View()));
            }
        }));
    return heights;
}

// component의 병합 법선 X byte다.
Array<uint8> DragNormals(World& world, ObjectHandle component) noexcept {
    Array<uint8> normals(TerrainAllocator());
    CHECK(world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        REQUIRE(value.EditData() != nullptr);
        CHECK(normals.TryAppend(value.EditData()->merged.normalX.View()));
    }));
    return normals;
}

bool DragSameNormals(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 아래 layer 높이에 x 방향 경사를 넣는다(평평하면 scale이 법선을 바꾸지 않는다).
void DragSlope(World& world, ObjectHandle component) noexcept {
    CHECK(world.With<TerrainComponent>(component, [](TerrainComponent& value) noexcept {
        REQUIRE(value.EditData() != nullptr);
        TerrainEditLayerData* base = value.EditData()->FindLayer(OpsLayerGuid(OpsBase));
        REQUIRE(base != nullptr);
        for (usize index = 0; index < base->heights.Size(); ++index) {
            const usize column = index % static_cast<usize>(OpsSide);
            base->heights[index] = static_cast<uint16>(OpsBaseHeight + column * DragSlopeStep);
        }
    }));
}

// component의 칠 layer 배치 수다.
usize DragAllocations(World& world, ObjectHandle component) noexcept {
    auto count = world.With<TerrainComponent>(component, [](TerrainComponent& value) noexcept {
        return value.weightmapLayerAllocations.Size();
    });
    CHECK(count);
    return count ? count.Value() : 0;
}

// component의 병합 weight 평면 수다.
usize DragWeightPlanes(World& world, ObjectHandle component) noexcept {
    auto count = world.With<TerrainComponent>(component, [](TerrainComponent& value) noexcept {
        return value.EditData() != nullptr ? value.EditData()->merged.weights.Size() : 0;
    });
    CHECK(count);
    return count ? count.Value() : 0;
}

// component의 병합 경계 상자다.
Box<double> DragBox(World& world, ObjectHandle component) noexcept {
    auto box = world.With<TerrainComponent>(
        component, [](TerrainComponent& value) noexcept { return value.cachedLocalBox; });
    CHECK(box);
    return box ? box.Value() : Box<double>{};
}

bool DragSameBox(const Box<double>& left, const Box<double>& right) noexcept {
    return left.min == right.min && left.max == right.max;
}

// 예약을 모두 기록 없는 구간에서 처리해 장면을 맞춘다.
void DragSettle(EditorScene& editor, TerrainEditorMerge& merge) noexcept {
    REQUIRE(editor.scene.Subsystem().RequestFullMerge(OpsTerrainGuid(), DragAllKinds));
    auto scope = editor.History().BeginUnrecorded();
    REQUIRE(scope);
    REQUIRE(merge.ProcessPending());
}

// actor의 root component다.
ObjectHandle DragRootOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    CHECK(root);
    return root ? root.Value() : ObjectHandle{};
}

} // namespace

// 설정 문맥이 없으면 끔이다: 끄는 동안 갱신은 예약하지 않고 Tick도 처리하지 않는다. 놓을 때 마지막
// 갱신과 같은 값이라 changed가 아닌 Commit도 예약해 닫기가 경계를 쓴다.
TEST(TerrainEditor_MergeDragSettingOff) {
    EditorScene editor;
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation());
    REQUIRE(merge.Attach());
    DragSettle(editor, merge);
    const Box<double> shown = DragBox(world, scene.component);
    const Array<uint16> heights = DragHeights(world, scene.component);
    PropertyPathBuffer alpha;
    {
        TransactionScope scope(editor.History(), "Drag Alpha");
        auto drag = DragBeginAlpha(editor, alpha);
        REQUIRE(drag);
        DragAlphaWrite write{&world, DragAlphaLow};
        REQUIRE(drag.Value().Update(&DragWriteAlpha, &write));
        CHECK(!scene.HasMerge());
        CHECK(!merge.HasNewRequests());
        merge.Tick();
        CHECK(DragSameHeights(heights, DragHeights(world, scene.component)));
        REQUIRE(drag.Value().Commit(&DragWriteAlpha, &write));
        CHECK(scene.HasMerge());
    }

    CHECK(!scene.HasMerge());
    CHECK(!DragSameBox(shown, DragBox(world, scene.component)));
    CHECK(!DragSameHeights(heights, DragHeights(world, scene.component)));
    CHECK(editor.BackendWarnings() == 0);
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// 설정 문맥은 있지만 TerrainSettings를 등록하지 않았으면 끔이다(UE 기본값): 끄는 동안 갱신은
// 예약하지 않고 Cancel은 예약한다.
TEST(TerrainEditor_MergeDragSettingUnregistered) {
    rocks::test::config::ConfigFixture settings;
    EditorScene editor(OpsLayerCount, false, false, &settings.Context());
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation());
    REQUIRE(merge.Attach());
    PropertyPathBuffer alpha;
    {
        TransactionScope scope(editor.History(), "Drag Alpha");
        auto drag = DragBeginAlpha(editor, alpha);
        REQUIRE(drag);
        DragAlphaWrite write{&world, DragAlphaMid};
        REQUIRE(drag.Value().Update(&DragWriteAlpha, &write));
        CHECK(!scene.HasMerge());
        CHECK(!merge.HasNewRequests());
        REQUIRE(drag.Value().Cancel());
        CHECK(scene.TakeMergeKinds() == DragAllKinds);
    }

    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// 끄는 중 설정을 켜면 다음 갱신부터 예약한다(설정은 쓸 때마다 읽는다).
TEST(TerrainEditor_MergeDragSettingToggle) {
    DragSettings settings(false);
    REQUIRE(settings.ready);
    EditorScene editor(OpsLayerCount, false, false, settings.Context());
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation());
    REQUIRE(merge.Attach());
    PropertyPathBuffer alpha;
    {
        TransactionScope scope(editor.History(), "Drag Alpha");
        auto drag = DragBeginAlpha(editor, alpha);
        REQUIRE(drag);
        DragAlphaWrite write{&world, DragAlphaMid};
        REQUIRE(drag.Value().Update(&DragWriteAlpha, &write));
        CHECK(!scene.HasMerge());
        REQUIRE(settings.Enable());
        write.value = DragAlphaLow;
        REQUIRE(drag.Value().Update(&DragWriteAlpha, &write));
        CHECK(scene.TakeMergeKinds() == DragAllKinds);
        REQUIRE(drag.Value().Cancel());
        CHECK(scene.TakeMergeKinds() == DragAllKinds);
    }

    CHECK(editor.EditorErrors() == 0);
}

// 켬: 갱신마다 예약하고 Tick이 끄는 동안 높이를 병합한다(경계 그대로·Heightmap 되돌림·미룸 마커 —
// 다음 갱신이 다시 예약하고 Tick이 다시 병합한다).
// 놓으면 닫기가 경계를 그 Transaction에 쓰고 undo가 병합 결과·경계를 되돌린다(기록부 Warning 0).
TEST(TerrainEditor_MergeDragSettingOn) {
    DragSettings settings(true);
    REQUIRE(settings.ready);
    EditorScene editor(OpsLayerCount, true, false, settings.Context());
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    DragPaint paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation());
    REQUIRE(merge.Attach());
    DragSettle(editor, merge);
    const Box<double> shown = DragBox(world, scene.component);
    const Array<uint16> heights = DragHeights(world, scene.component);
    // 충돌은 맞춘 병합 높이로 만들어져 있다(mip 0).
    CHECK(DragSameHeights(heights, DragCollisionHeights(scene)));
    PropertyPathBuffer alpha;
    {
        TransactionScope scope(editor.History(), "Drag Alpha");
        auto drag = DragBeginAlpha(editor, alpha);
        REQUIRE(drag);
        DragAlphaWrite write{&world, DragAlphaLow};
        REQUIRE(drag.Value().Update(&DragWriteAlpha, &write));
        CHECK(merge.HasNewRequests());
        merge.Tick();
        CHECK(!merge.HasNewRequests());
        CHECK(merge.HasDeferredWrites());
        CHECK(!DragSameHeights(heights, DragHeights(world, scene.component)));
        CHECK(DragSameBox(shown, DragBox(world, scene.component)));
        // 높이를 미룬 동안 충돌은 다시 만들지 않는다.
        CHECK(DragSameHeights(heights, DragCollisionHeights(scene)));
        CHECK(scene.HasMerge());
        const uint32 calls = paint.calls;
        merge.Tick();
        CHECK(paint.calls == calls);
        const Array<uint16> dragged = DragHeights(world, scene.component);
        write.value = DragAlphaMid;
        REQUIRE(drag.Value().Update(&DragWriteAlpha, &write));
        CHECK(merge.HasNewRequests());
        merge.Tick();
        CHECK(paint.calls > calls);
        CHECK(!DragSameHeights(dragged, DragHeights(world, scene.component)));
        CHECK(DragSameBox(shown, DragBox(world, scene.component)));
        REQUIRE(drag.Value().Commit(&DragWriteAlpha, &write));
    }

    CHECK(!scene.HasMerge());
    CHECK(!merge.HasDeferredWrites());
    const Box<double> moved = DragBox(world, scene.component);
    CHECK(!DragSameBox(shown, moved));
    // 닫기가 경계를 쓰며 충돌도 놓은 높이로 다시 만든다.
    const Array<uint16> committed = DragHeights(world, scene.component);
    CHECK(!DragSameHeights(heights, committed));
    CHECK(DragSameHeights(committed, DragCollisionHeights(scene)));
    CHECK(editor.History().UndoCount() == 1);
    REQUIRE(editor.History().Undo());
    CHECK(DragSameBox(shown, DragBox(world, scene.component)));
    CHECK(DragSameHeights(heights, DragHeights(world, scene.component)));
    // 충돌 데이터는 기록하지 않는다 — undo 뒤 병합이 다시 만든다(4.6절 5).
    CHECK(DragSameHeights(heights, DragCollisionHeights(scene)));
    CHECK(!scene.HasMerge());
    REQUIRE(editor.History().Redo());
    CHECK(DragSameBox(moved, DragBox(world, scene.component)));
    CHECK(DragSameHeights(committed, DragHeights(world, scene.component)));
    CHECK(DragSameHeights(committed, DragCollisionHeights(scene)));
    CHECK(!scene.HasMerge());
    CHECK(editor.BackendWarnings() == 0);
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// 켬에서 Cancel: 끄는 동안 병합한 높이를 닫기가 원래대로 되돌리고 기록은 없다.
TEST(TerrainEditor_MergeDragCancel) {
    DragSettings settings(true);
    REQUIRE(settings.ready);
    EditorScene editor(OpsLayerCount, true, false, settings.Context());
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    DragPaint paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation());
    REQUIRE(merge.Attach());
    DragSettle(editor, merge);
    const Box<double> shown = DragBox(world, scene.component);
    const Array<uint16> heights = DragHeights(world, scene.component);
    PropertyPathBuffer alpha;
    {
        TransactionScope scope(editor.History(), "Drag Alpha");
        auto drag = DragBeginAlpha(editor, alpha);
        REQUIRE(drag);
        DragAlphaWrite write{&world, DragAlphaLow};
        REQUIRE(drag.Value().Update(&DragWriteAlpha, &write));
        merge.Tick();
        CHECK(!DragSameHeights(heights, DragHeights(world, scene.component)));
        REQUIRE(drag.Value().Cancel());
    }

    CHECK(!scene.HasMerge());
    CHECK(!merge.HasDeferredWrites());
    CHECK(DragSameHeights(heights, DragHeights(world, scene.component)));
    CHECK(DragSameBox(shown, DragBox(world, scene.component)));
    CHECK(editor.History().UndoCount() == 0);
    CHECK(editor.BackendWarnings() == 0);
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// 켬에서 칠 layer 집합이 줄어드는 weight 끌기(위 layer weightAlpha → 0 — rock은 위 layer에만
// 있다): Tick이 그 component의 weight를 미루고(배치·병합 평면 그대로) 놓을 때 닫기가 배치와 함께
// 쓴다. undo가 배치를 되돌린다.
TEST(TerrainEditor_MergeDragWeightsDeferred) {
    DragSettings settings(true);
    REQUIRE(settings.ready);
    EditorScene editor(OpsLayerCount, true, false, settings.Context());
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    DragPaint paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation());
    REQUIRE(merge.Attach());
    DragSettle(editor, merge);
    const usize allocations = DragAllocations(world, scene.component);
    const usize planes = DragWeightPlanes(world, scene.component);
    REQUIRE(allocations > 0);
    PropertyPathBuffer alpha;
    {
        TransactionScope scope(editor.History(), "Drag Weight Alpha");
        auto drag = DragBeginAlpha(editor, alpha, "weightAlpha");
        REQUIRE(drag);
        DragAlphaWrite write{&world, DragAlphaLow, true};
        REQUIRE(drag.Value().Update(&DragWriteAlpha, &write));
        merge.Tick();
        CHECK(merge.HasDeferredWrites());
        CHECK(scene.HasMerge());
        CHECK(DragAllocations(world, scene.component) == allocations);
        CHECK(DragWeightPlanes(world, scene.component) == planes);
        REQUIRE(drag.Value().Commit(&DragWriteAlpha, &write));
    }

    CHECK(!scene.HasMerge());
    CHECK(!merge.HasDeferredWrites());
    CHECK(DragAllocations(world, scene.component) < allocations);
    REQUIRE(editor.History().Undo());
    CHECK(DragAllocations(world, scene.component) == allocations);
    CHECK(editor.BackendWarnings() == 0);
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// 켬에서 지형 크기 끌기(InteractiveEdit): 갱신은 높이만 예약하고 Tick이 scale을 쓰는 법선을
// 병합한다 (경계 그대로라 미루는 것이 없다). 놓으면 전체를 예약하고 닫기가 처리한다.
TEST(TerrainEditor_MergeDragMoveNormals) {
    DragSettings settings(true);
    REQUIRE(settings.ready);
    EditorScene editor(OpsLayerCount, false, false, settings.Context());
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation());
    REQUIRE(merge.Attach());
    DragSlope(world, scene.component);
    DragSettle(editor, merge);
    const Array<uint8> normals = DragNormals(world, scene.component);
    const Box<double> shown = DragBox(world, scene.component);
    PropertyPathBuffer scaleZ;
    REQUIRE(DragParsePath(world, ObjectTypeIdOf<SceneComponent>(), "relativeTransform.scale.z",
                          scaleZ));
    const ObjectHandle root = DragRootOf(world, scene.owner);
    REQUIRE(!root.IsNull());
    {
        TransactionScope scope(editor.History(), "Scale Terrain");
        const ObjectHandle objects[] = {root};
        const EditItem items[] = {{scaleZ.View(), EditChangeKind::Interactive}};
        auto drag = InteractiveEdit::Begin(world.Objects(), world.Access(),
                                           {objects, items, EditOrigin::Tool});
        REQUIRE(drag);
        DragPathWrite write{&world, &scaleZ, DragScaleZ};
        REQUIRE(drag.Value().Update(&DragWritePath, &write));
        CHECK(merge.HasNewRequests());
        merge.Tick();
        CHECK(!merge.HasNewRequests());
        CHECK(!merge.HasDeferredWrites());
        CHECK(!scene.HasMerge());
        CHECK(!DragSameNormals(normals, DragNormals(world, scene.component)));
        CHECK(DragSameBox(shown, DragBox(world, scene.component)));
        REQUIRE(drag.Value().Commit(&DragWritePath, &write));
        CHECK(scene.HasMerge());
    }

    CHECK(!scene.HasMerge());
    CHECK(editor.BackendWarnings() == 0);
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// 지형 이동: Interactive 항목은 설정을 따른다(끔이면 예약 없음, 켬이면 높이만). 확정 편집은 전체다.
TEST(TerrainEditor_MergeDragMove) {
    DragSettings settings(false);
    REQUIRE(settings.ready);
    EditorScene editor(OpsLayerCount, false, false, settings.Context());
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation());
    REQUIRE(merge.Attach());
    PropertyPathBuffer scaleZ;
    REQUIRE(DragParsePath(world, ObjectTypeIdOf<SceneComponent>(), "relativeTransform.scale.z",
                          scaleZ));
    const ObjectHandle root = DragRootOf(world, scene.owner);
    REQUIRE(!root.IsNull());
    {
        TransactionScope scope(editor.History(), "Move Terrain");
        REQUIRE(DragEditDouble(world, root, scaleZ, DragScaleZ, EditChangeKind::Interactive));
        CHECK(!scene.HasMerge());
        REQUIRE(settings.Enable());
        REQUIRE(DragEditDouble(world, root, scaleZ, DragScaleZAgain, EditChangeKind::Interactive));
        CHECK(scene.TakeMergeKinds() == TerrainMergeKind::Heightmap);
        REQUIRE(DragEditDouble(world, root, scaleZ, DragScaleZ, EditChangeKind::Committed));
        CHECK(scene.TakeMergeKinds() == DragAllKinds);
    }

    CHECK(!scene.HasMerge());
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// 끄는 동안 지속 실패: 첫 Tick이 Warning 한 번을 남기고 그 끄는 상태 동안 멈춘다(다음 갱신의 Tick은
// 처리하지 않는다). 멈춘 채 떼고 놓은 뒤 다시 달면 다음 끌기의 Tick은 처리한다(관찰자는 단 뒤
// 시작한 편집만 받는다). 그 끌기를 놓으면 닫기가 남은 예약까지 처리한다.
TEST(TerrainEditor_MergeDragFailureOnce) {
    DragSettings settings(true);
    REQUIRE(settings.ready);
    EditorScene editor(OpsLayerCount, true, false, settings.Context());
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    DragPaint paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation());
    REQUIRE(merge.Attach());
    DragSettle(editor, merge);
    PropertyPathBuffer alpha;
    paint.fail = true;
    {
        TransactionScope scope(editor.History(), "Drag Alpha");
        auto drag = DragBeginAlpha(editor, alpha);
        REQUIRE(drag);
        DragAlphaWrite write{&world, DragAlphaMid};
        REQUIRE(drag.Value().Update(&DragWriteAlpha, &write));
        merge.Tick();
        CHECK(editor.EditorWarnings() == 1);
        const uint32 calls = paint.calls;
        write.value = DragAlphaQuarter;
        REQUIRE(drag.Value().Update(&DragWriteAlpha, &write));
        CHECK(merge.HasNewRequests());
        merge.Tick();
        merge.Tick();
        CHECK(paint.calls == calls);
        CHECK(editor.EditorWarnings() == 1);
        merge.Detach();
        paint.fail = false;
        REQUIRE(drag.Value().Commit(&DragWriteAlpha, &write));
    }

    CHECK(scene.HasMerge());
    REQUIRE(merge.Attach());
    CHECK(!merge.HasNewRequests());
    {
        TransactionScope scope(editor.History(), "Drag Alpha Again");
        auto drag = DragBeginAlpha(editor, alpha);
        REQUIRE(drag);
        DragAlphaWrite write{&world, DragAlphaLow};
        REQUIRE(drag.Value().Update(&DragWriteAlpha, &write));
        CHECK(merge.HasNewRequests());
        const uint32 calls = paint.calls;
        merge.Tick();
        CHECK(paint.calls > calls);
        REQUIRE(drag.Value().Commit(&DragWriteAlpha, &write));
    }

    CHECK(!scene.HasMerge());
    CHECK(editor.EditorWarnings() == 1);
    CHECK(editor.EditorErrors() == 0);
}

// Transaction 없이(기록 없는 구간) 끈 뒤: 놓는 Commit이 같은 값이라 예약하지 않아도 미룸 마커로
// 다음 Tick이 경계를 기록 없는 구간에서 쓴다(기록부 Warning 0).
TEST(TerrainEditor_MergeDragWithoutTransaction) {
    DragSettings settings(true);
    REQUIRE(settings.ready);
    EditorScene editor(OpsLayerCount, true, false, settings.Context());
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    DragPaint paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation());
    REQUIRE(merge.Attach());
    DragSettle(editor, merge);
    const Box<double> shown = DragBox(world, scene.component);
    const uint32 warningsBefore = editor.BackendWarnings();
    PropertyPathBuffer alpha;
    {
        auto scope = editor.History().BeginUnrecorded();
        REQUIRE(scope);
        auto drag = DragBeginAlpha(editor, alpha);
        REQUIRE(drag);
        DragAlphaWrite write{&world, DragAlphaLow};
        REQUIRE(drag.Value().Update(&DragWriteAlpha, &write));
        merge.Tick();
        CHECK(merge.HasDeferredWrites());
        REQUIRE(drag.Value().Commit(&DragWriteAlpha, &write));
        CHECK(!merge.HasNewRequests());
    }

    CHECK(scene.HasMerge());
    CHECK(DragSameBox(shown, DragBox(world, scene.component)));
    merge.Tick();
    CHECK(!scene.HasMerge());
    CHECK(!merge.HasDeferredWrites());
    CHECK(!DragSameBox(shown, DragBox(world, scene.component)));
    CHECK(editor.BackendWarnings() == warningsBefore);
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// Transaction 없이 끄는 중 실패: 놓는 Commit이 같은 값이라 예약하지 않아도 실패로 남은 예약을 끄는
// 상태가 끝난 첫 Tick이 한 번 다시 한다(경계를 씀).
TEST(TerrainEditor_MergeDragFailureWithoutTransaction) {
    DragSettings settings(true);
    REQUIRE(settings.ready);
    EditorScene editor(OpsLayerCount, true, false, settings.Context());
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    DragPaint paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation());
    REQUIRE(merge.Attach());
    DragSettle(editor, merge);
    const Box<double> shown = DragBox(world, scene.component);
    PropertyPathBuffer alpha;
    paint.fail = true;
    {
        auto scope = editor.History().BeginUnrecorded();
        REQUIRE(scope);
        auto drag = DragBeginAlpha(editor, alpha);
        REQUIRE(drag);
        DragAlphaWrite write{&world, DragAlphaLow};
        REQUIRE(drag.Value().Update(&DragWriteAlpha, &write));
        merge.Tick();
        CHECK(editor.EditorWarnings() == 1);
        paint.fail = false;
        REQUIRE(drag.Value().Commit(&DragWriteAlpha, &write));
    }

    CHECK(scene.HasMerge());
    CHECK(merge.HasNewRequests());
    merge.Tick();
    CHECK(!scene.HasMerge());
    CHECK(!merge.HasNewRequests());
    CHECK(!DragSameBox(shown, DragBox(world, scene.component)));
    CHECK(editor.EditorWarnings() == 1);
    CHECK(editor.EditorErrors() == 0);
}

// Tick 규칙: 뗀 뒤·새 예약 마커 없음(직접 예약)·열린 Transaction 중에는 처리하지 않는다. 기록 없는
// 구간에서 한 편집의 예약은 다음 Tick이 기록 없는 구간에서 처리한다(기록부 Warning 0).
TEST(TerrainEditor_MergeTickRules) {
    EditorScene editor;
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation());
    REQUIRE(scene.Subsystem().RequestFullMerge(OpsTerrainGuid(), DragAllKinds));
    merge.Tick();
    CHECK(scene.HasMerge());
    REQUIRE(merge.Attach());
    merge.Tick();
    CHECK(scene.HasMerge());
    {
        auto scope = editor.History().BeginUnrecorded();
        REQUIRE(scope);
        REQUIRE(merge.ProcessPending());
    }

    const uint32 warningsBefore = editor.BackendWarnings();
    {
        TransactionScope scope(editor.History(), "Rename Layer");
        auto renamed = RenameTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsBase),
                                              scene.fixture.Intern("Renamed"));
        REQUIRE(renamed);
        merge.Tick();
        CHECK(scene.HasMerge());
        CHECK(merge.HasNewRequests());
    }

    CHECK(!scene.HasMerge());
    {
        auto scope = editor.History().BeginUnrecorded();
        REQUIRE(scope);
        auto renamed = RenameTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsBase),
                                              scene.fixture.Intern("Again"));
        REQUIRE(renamed);
    }

    CHECK(scene.HasMerge());
    CHECK(merge.HasNewRequests());
    merge.Tick();
    CHECK(!scene.HasMerge());
    CHECK(!merge.HasNewRequests());
    merge.Detach();
    REQUIRE(scene.Subsystem().RequestFullMerge(OpsTerrainGuid(), DragAllKinds));
    merge.Tick();
    CHECK(scene.HasMerge());
    CHECK(editor.BackendWarnings() == warningsBefore);
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// Tick 중 기록 없는 구간이 열리지 않으면(Busy — 이미 열린 구간) Debug만 남기고 마커를 둔 채 다음
// 프레임에 다시 한다.
TEST(TerrainEditor_MergeTickBusy) {
    EditorScene editor;
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation());
    REQUIRE(merge.Attach());
    const uint32 warningsBefore = editor.BackendWarnings();
    {
        auto scope = editor.History().BeginUnrecorded();
        REQUIRE(scope);
        auto renamed = RenameTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsBase),
                                              scene.fixture.Intern("Busy"));
        REQUIRE(renamed);
        merge.Tick();
        CHECK(scene.HasMerge());
        CHECK(merge.HasNewRequests());
    }

    merge.Tick();
    CHECK(!scene.HasMerge());
    CHECK(!merge.HasNewRequests());
    CHECK(editor.BackendWarnings() == warningsBefore);
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

} // namespace rocks::test::terrain_editor::merge_drag_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
