// 지형 에디터 sink 시험이다(Docs/Design/Terrain 5.7절 TN2d4a2 — 에디터 데이터 빌드): 높이·weight
// 쓰기의 Transaction undo·redo(편집 원천 byte 일치, 가운데 weight 평면 자리 되살리기, 병합 예약),
// 단계 고르기(이어 붙이기·사이에 낀 값 단계 뒤 새 단계·다른 기준 Actor 새 단계와 그 패키지 기준),
// 범위 밖·Transaction 없는·바뀐 기록 거부, edit layer Create·Delete·Clear·Collapse의 Transaction
// undo·redo, 기록부 예산.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../EditorBackend/Tests/PlacedPrefabTestSupport.h"

#include <Base/InitializerList.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TerrainTools/World/TerrainLayerAllowList.h>
#include <TerrainTools/World/TerrainTargetLayerOps.h>
#include <TestSupport/Test.h>

#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::change_sink_tests_file {

using editor::TransactionScope;

namespace {

// 부르면 안 되는 준비다(다른 World SpawnActor 거부 — 부른 수를 센다).
class SinkUnusedPrepare final : public TerrainSpawnPrepare {
public:
    Result<void> Prepare(World& world, ObjectHandle actor) noexcept override {
        (void)world;
        (void)actor;
        ++calls;
        return Result<void>::Success();
    }

    uint32 calls = 0;
};

// 높이 쓰기 사각형이다(owner component 안 — 겹치는 둘, 넓이 16).
constexpr TerrainVertexRect SinkCorner{IntVec2{0, 0}, IntVec2{3, 3}};
constexpr TerrainVertexRect SinkOverlap{IntVec2{2, 2}, IntVec2{5, 5}};
constexpr usize SinkCornerVertices = 16;
constexpr uint16 SinkHeightA = 40000;
constexpr uint16 SinkHeightB = 41000;
// component 전체 사각형이다.
constexpr TerrainVertexRect SinkWhole{IntVec2{0, 0}, IntVec2{OpsQuads, OpsQuads}};
// region component 안 사각형이다(region은 오른쪽 칸 — x가 OpsQuads보다 크다).
constexpr TerrainVertexRect SinkRegionRect{IntVec2{OpsQuads + 1, 0}, IntVec2{OpsQuads + 3, 2}};
constexpr uint8 SinkFullWeight = 255;

// 칠 layer id다(장면에 없는 것).
inline constexpr AssetId SinkSand = OpsSand;

// component에 guid 항목이 있는지다.
bool SinkHasEntry(EditorScene& editor, ObjectHandle component, const Guid& guid) noexcept {
    bool found = false;
    CHECK(
        editor.GetWorld().With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
            found = value.EditData() != nullptr && value.EditData()->FindLayer(guid) != nullptr;
        }));
    return found;
}

// 두 GUID 목록이 같은지다.
bool SinkSameOrder(const Array<Guid>& left, const Array<Guid>& right) noexcept {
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

} // namespace

// 한 조작 안의 이어진 높이 쓰기는 한 단계에 붙고(기준은 주인 Actor), undo가 편집 원천을 쓰기 전
// byte로, redo가 쓴 뒤 byte로 되돌리며 component 높이 병합을 예약한다. 기록부 Warning은 없다.
TEST(TerrainEditor_SinkHeightsUndoRedo) {
    EditorScene editor;
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    const TerrainEditLayerData before = scene.Entry(scene.component, OpsBase);
    TerrainEditorChangeSink sink(editor.History(), editor.GetWorld());
    {
        TransactionScope scope(editor.History(), "Sculpt");
        REQUIRE(sink.BeginOperation());
        CHECK(sink.InOperation());
        REQUIRE(editor.WriteHeights(sink, OpsBase, SinkCorner, SinkHeightA));
        const TerrainRectChangeStep* first = sink.CurrentStep();
        REQUIRE(first != nullptr);
        CHECK(editor.History().LastOpenStep() == first);
        REQUIRE(editor.WriteHeights(sink, OpsBase, SinkOverlap, SinkHeightB));
        CHECK(sink.CurrentStep() == first);
        CHECK(first->RecordCount() == 2);
        CHECK(first->Owner() == scene.owner);
        CHECK(first->TerrainGuid() == OpsTerrainGuid());
        CHECK(first->SnapshotBytes() == 2 * SinkCornerVertices * sizeof(uint16));
        sink.EndOperation();
        CHECK(!sink.InOperation());
        CHECK(sink.CurrentStep() == nullptr);
    }

    const TerrainEditLayerData after = scene.Entry(scene.component, OpsBase);
    CHECK(!SameEntry(before, after));
    CHECK(editor.History().UndoCount() == 1);
    CHECK(!scene.HasMerge());

    REQUIRE(editor.History().Undo());
    CHECK(SameEntry(before, scene.Entry(scene.component, OpsBase)));
    CHECK(scene.TakeMergeKinds() == TerrainMergeKind::None);
    CHECK(!scene.HasMerge());
    REQUIRE(editor.History().Redo());
    CHECK(SameEntry(after, scene.Entry(scene.component, OpsBase)));
    REQUIRE(editor.History().Undo());
    CHECK(SameEntry(before, scene.Entry(scene.component, OpsBase)));
    CHECK(editor.BackendWarnings() == 0);
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// 높이 undo는 component 높이 병합을 예약한다(TakeMergeKinds는 지형 전체 예약만 보므로 component
// 예약은 HasMerge로 본다).
TEST(TerrainEditor_SinkUndoRequestsComponentMerge) {
    EditorScene editor;
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    TerrainEditorChangeSink sink(editor.History(), editor.GetWorld());
    {
        TransactionScope scope(editor.History(), "Sculpt");
        REQUIRE(sink.BeginOperation());
        REQUIRE(editor.WriteHeights(sink, OpsBase, SinkCorner, SinkHeightA));
        sink.EndOperation();
    }

    CHECK(!scene.HasMerge());
    REQUIRE(editor.History().Undo());
    CHECK(scene.HasMerge());
    TerrainMergeBatch batch;
    REQUIRE(scene.Subsystem().TakeMergeRequests(OpsTerrainGuid(), batch));
    CHECK(batch.full == TerrainMergeKind::None);
    REQUIRE(batch.components.Size() == 1);
    CHECK(batch.components[0].component == scene.component);
    CHECK(batch.components[0].kind == TerrainMergeKind::Heightmap);
}

// weight 쓰기: 없던 칠 layer 평면을 만든 쓰기의 undo는 평면을 빼고, 모두 0이 되어 빠진 평면
// (Upper의 grass — weights 0번, 다음에 rock·구멍)의 undo는 같은 자리에 되살린다(평면 순서까지 byte
// 일치). redo는 쓴 뒤 byte다. weight undo는 weight 병합을 예약한다.
TEST(TerrainEditor_SinkWeightsUndoRedo) {
    EditorScene editor(OpsLayerCount, true);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    const TerrainEditLayerData baseBefore = scene.Entry(scene.component, OpsBase);
    const TerrainEditLayerData upperBefore = scene.Entry(scene.component, OpsUpper);
    REQUIRE(upperBefore.weights.Size() == 3);
    REQUIRE(upperBefore.weights[0].layerInfo == OpsGrass);
    TerrainEditorChangeSink sink(editor.History(), editor.GetWorld());
    {
        TransactionScope scope(editor.History(), "Paint");
        REQUIRE(sink.BeginOperation());
        REQUIRE(editor.WriteWeights(sink, OpsBase, SinkSand, SinkCorner, SinkFullWeight));
        REQUIRE(editor.WriteWeights(sink, OpsUpper, OpsGrass, SinkWhole, 0));
        sink.EndOperation();
    }

    const TerrainEditLayerData baseAfter = scene.Entry(scene.component, OpsBase);
    const TerrainEditLayerData upperAfter = scene.Entry(scene.component, OpsUpper);
    CHECK(baseAfter.FindWeights(SinkSand) != nullptr);
    CHECK(upperAfter.FindWeights(OpsGrass) == nullptr);
    CHECK(upperAfter.weights.Size() == 2);

    REQUIRE(editor.History().Undo());
    CHECK(SameEntry(baseBefore, scene.Entry(scene.component, OpsBase)));
    CHECK(SameEntry(upperBefore, scene.Entry(scene.component, OpsUpper)));
    TerrainMergeBatch batch;
    REQUIRE(scene.Subsystem().TakeMergeRequests(OpsTerrainGuid(), batch));
    REQUIRE(batch.components.Size() == 1);
    CHECK(batch.components[0].kind == TerrainMergeKind::Weightmap);

    REQUIRE(editor.History().Redo());
    CHECK(SameEntry(baseAfter, scene.Entry(scene.component, OpsBase)));
    CHECK(SameEntry(upperAfter, scene.Entry(scene.component, OpsUpper)));
    CHECK(editor.BackendWarnings() == 0);
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// 칠 layer의 layer info를 바꾸면 목록, 평면, 표시가 undo 한 번으로 돌아오고 redo로 다시 바뀐다.
TEST(TerrainEditor_SinkTargetLayerUndoRedo) {
    EditorScene editor(OpsLayerCount, true);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    auto name = world.Objects().Names()->TryIntern("Moved");
    REQUIRE(name);
    const auto infoOf = [&]() noexcept {
        const TerrainInfo* info = scene.Subsystem().FindInfo(OpsTerrainGuid());
        const TerrainInfoLayer* layer = info != nullptr ? info->FindLayer(name.Value()) : nullptr;
        return layer != nullptr ? layer->layerInfo : AssetId{};
    };
    {
        const auto unrecorded = editor.History().BeginUnrecorded();
        const TerrainCreateTargetLayer layers[] = {{name.Value(), OpsGrass}};
        REQUIRE(AddTerrainTargetLayers(world, scene.owner, layers));
        REQUIRE(SetTerrainEditLayerSubtractive(world, scene.owner, OpsLayerGuid(OpsUpper), OpsGrass,
                                               true));
        const ObjectHandle components[] = {scene.component};
        TerrainDiscardChangeSink discard;
        REQUIRE(ChangeTerrainLayerAllowList(world, OpsTerrainGuid(), components, OpsGrass, true,
                                            Guid{}, discard));
    }

    // 빼기 표시와 허용 목록이 모두 layerInfo 하나뿐인지다. null이면 둘 다 비었는지다.
    const auto isMarked = [&](const AssetId& layerInfo) noexcept {
        auto allowed =
            world.With<TerrainComponent>(scene.component, [&](TerrainComponent& value) noexcept {
                return layerInfo.IsNull() ? value.layerAllowList.IsEmpty()
                                          : value.layerAllowList.Size() == 1 &&
                                                value.layerAllowList[0].asset == layerInfo;
            });
        auto layer = world.With<Terrain>(
            scene.owner, [](Terrain& value) noexcept { return value.editLayers[OpsUpper]; });
        if (!allowed || !allowed.Value() || !layer) {
            return false;
        }

        auto listed =
            world.With<TerrainEditLayer>(layer.Value(), [&](TerrainEditLayer& value) noexcept {
                return layerInfo.IsNull() ? value.subtractiveLayers.IsEmpty()
                                          : value.subtractiveLayers.Size() == 1 &&
                                                value.subtractiveLayers[0].asset == layerInfo;
            });
        return listed && listed.Value();
    };
    REQUIRE(infoOf() == OpsGrass && isMarked(OpsGrass));
    const TerrainEditLayerData before = scene.Entry(scene.component, OpsUpper);
    REQUIRE(before.FindWeights(OpsGrass) != nullptr && before.FindWeights(OpsRock) != nullptr);
    TerrainEditorChangeSink sink(editor.History(), world);
    for (const AssetId& target : {SinkSand, OpsRock, AssetId{}}) {
        {
            TransactionScope scope(editor.History(), "Assigning Asset to Target Layer");
            REQUIRE(sink.BeginOperation());
            auto changed =
                SetTerrainTargetLayerInfo(world, scene.owner, name.Value(), target, sink);
            CHECK(changed && changed.Value());
            sink.EndOperation();
        }

        const TerrainEditLayerData after = scene.Entry(scene.component, OpsUpper);
        CHECK(after.FindWeights(OpsGrass) == nullptr);
        CHECK((after.FindWeights(target) != nullptr) == !target.IsNull());
        CHECK(infoOf() == target && isMarked(target));
        REQUIRE(editor.History().Undo());
        CHECK(SameEntry(before, scene.Entry(scene.component, OpsUpper)));
        CHECK(infoOf() == OpsGrass && isMarked(OpsGrass));
        REQUIRE(editor.History().Redo());
        CHECK(SameEntry(after, scene.Entry(scene.component, OpsUpper)));
        CHECK(infoOf() == target && isMarked(target));
        REQUIRE(editor.History().Undo());
    }

    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// 칠 layer 채우기는 없던 평면을 만들고, undo는 그 평면을 도로 없앤다.
TEST(TerrainEditor_SinkFillLayerUndoRedo) {
    EditorScene editor(OpsLayerCount, true);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    TerrainEditorChangeSink sink(editor.History(), world);
    const TerrainEditLayerData before = scene.Entry(scene.component, OpsUpper);
    REQUIRE(before.FindWeights(SinkSand) == nullptr);
    for (const AssetId& target : {SinkSand, OpsRock}) {
        {
            TransactionScope scope(editor.History(), "Filling Terrain Layer");
            REQUIRE(sink.BeginOperation());
            auto filled = FillTerrainEditLayerPaintLayer(world, scene.owner, OpsLayerGuid(OpsUpper),
                                                         target, sink);
            CHECK(filled && filled.Value());
            sink.EndOperation();
        }

        const TerrainEditLayerData after = scene.Entry(scene.component, OpsUpper);
        const TerrainEditLayerWeights* plane = after.FindWeights(target);
        REQUIRE(plane != nullptr);
        for (const uint8 weight : plane->weights) {
            CHECK(weight == SinkFullWeight);
        }

        REQUIRE(editor.History().Undo());
        CHECK(SameEntry(before, scene.Entry(scene.component, OpsUpper)));
        REQUIRE(editor.History().Redo());
        CHECK(SameEntry(after, scene.Entry(scene.component, OpsUpper)));
        REQUIRE(editor.History().Undo());
    }

    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// 사이에 값 단계(layer 보임 EditObjects)가 끼면 다음 기록은 새 단계에 든다(Transaction 안 단계
// 순서 = 조작 순서). Transaction undo는 둘 다와 값 단계를 되돌린다.
TEST(TerrainEditor_SinkNewStepAfterValueStep) {
    EditorScene editor;
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    const TerrainEditLayerData before = scene.Entry(scene.component, OpsBase);
    TerrainEditorChangeSink sink(editor.History(), world);
    {
        TransactionScope scope(editor.History(), "Sculpt");
        REQUIRE(sink.BeginOperation());
        REQUIRE(editor.WriteHeights(sink, OpsBase, SinkCorner, SinkHeightA));
        const TerrainRectChangeStep* first = sink.CurrentStep();
        REQUIRE(first != nullptr);
        auto hidden = SetTerrainEditLayerVisible(world, scene.owner, OpsLayerGuid(OpsUpper), false);
        REQUIRE(hidden);
        CHECK(hidden.Value());
        CHECK(editor.History().LastOpenStep() == nullptr);
        REQUIRE(editor.WriteHeights(sink, OpsBase, SinkOverlap, SinkHeightB));
        const TerrainRectChangeStep* second = sink.CurrentStep();
        REQUIRE(second != nullptr);
        CHECK(second != first);
        CHECK(editor.History().LastOpenStep() == second);
        CHECK(first->RecordCount() == 1);
        CHECK(second->RecordCount() == 1);
        sink.EndOperation();
    }

    REQUIRE(editor.History().Undo());
    CHECK(SameEntry(before, scene.Entry(scene.component, OpsBase)));
    scene.ReadLayer(OpsUpper, [](TerrainEditLayer& layer) noexcept { CHECK(layer.visible); });
    CHECK(editor.BackendWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// 다른 기준 Actor(region)의 기록은 새 단계에 들고, 단계마다 패키지 기준이 그 Actor 하나다.
// Transaction undo는 두 component를 모두 되돌린다.
TEST(TerrainEditor_SinkRegionNewStep) {
    EditorScene editor(OpsLayerCount, false, true);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    const TerrainEditLayerData ownerBefore = scene.Entry(scene.component, OpsBase);
    const TerrainEditLayerData regionBefore = scene.Entry(scene.regionComponent, OpsBase);
    TerrainEditorChangeSink sink(editor.History(), editor.GetWorld());
    {
        TransactionScope scope(editor.History(), "Sculpt");
        REQUIRE(sink.BeginOperation());
        REQUIRE(editor.WriteHeights(sink, OpsBase, SinkCorner, SinkHeightA));
        const TerrainRectChangeStep* ownerStep = sink.CurrentStep();
        REQUIRE(ownerStep != nullptr);
        REQUIRE(editor.WriteHeights(sink, OpsBase, SinkRegionRect, SinkHeightB));
        const TerrainRectChangeStep* regionStep = sink.CurrentStep();
        REQUIRE(regionStep != nullptr);
        CHECK(regionStep != ownerStep);
        CHECK(ownerStep->Owner() == scene.owner);
        CHECK(regionStep->Owner() == scene.region);

        AnchorCollector ownerAnchors;
        ownerStep->VisitPackageAnchors(ownerAnchors);
        REQUIRE(ownerAnchors.anchors.Size() == 1);
        CHECK(ownerAnchors.anchors[0] == scene.owner);
        AnchorCollector regionAnchors;
        regionStep->VisitPackageAnchors(regionAnchors);
        REQUIRE(regionAnchors.anchors.Size() == 1);
        CHECK(regionAnchors.anchors[0] == scene.region);

        // 다시 주인 쪽을 쓰면 마지막 단계(region)와 기준이 달라 또 새 단계다.
        REQUIRE(editor.WriteHeights(sink, OpsBase, SinkOverlap, SinkHeightB));
        CHECK(sink.CurrentStep() != ownerStep);
        CHECK(sink.CurrentStep() != regionStep);
        sink.EndOperation();
    }

    CHECK(!SameEntry(regionBefore, scene.Entry(scene.regionComponent, OpsBase)));
    REQUIRE(editor.History().Undo());
    CHECK(SameEntry(ownerBefore, scene.Entry(scene.component, OpsBase)));
    CHECK(SameEntry(regionBefore, scene.Entry(scene.regionComponent, OpsBase)));
    CHECK(editor.EditorErrors() == 0);
}

// 거부: Transaction 없는 BeginOperation은 NotFound, 겹친 BeginOperation은 InvalidArgument, 범위 밖
// 기록·구조 함수는 InvalidArgument, 다른 World의 구조 함수는 InvalidArgument, SpawnActor는
// Unsupported(준비를 부르지 않는다), 범위의 Transaction이 닫히고 다른 것이 열렸으면 NotFound, null
// component는 InvalidArgument다. 모두 Error 하나씩이고 편집 원천은 그대로다.
TEST(TerrainEditor_SinkRefusals) {
    EditorScene editor;
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    const TerrainEditLayerData before = scene.Entry(scene.component, OpsBase);
    TerrainEditorChangeSink sink(editor.History(), world);
    uint32 errors = 0;
    const auto refused = [&](ErrorCode error, ErrorCode expected) noexcept {
        CHECK(error == expected);
        ++errors;
        CHECK(editor.EditorErrors() == errors);
    };

    auto begun = sink.BeginOperation();
    REQUIRE(!begun);
    refused(begun.Error(), ErrorCode::NotFound);
    CHECK(!sink.InOperation());

    {
        TransactionScope scope(editor.History(), "Sculpt");
        auto written = editor.WriteHeights(sink, OpsBase, SinkCorner, SinkHeightA);
        REQUIRE(!written);
        refused(written.Error(), ErrorCode::InvalidArgument);

        auto made = sink.CreateSubobject(world, scene.owner, ObjectTypeIdOf<TerrainStandardLayer>(),
                                         "Refused");
        REQUIRE(!made);
        refused(made.Error(), ErrorCode::InvalidArgument);

        REQUIRE(sink.BeginOperation());
        auto twice = sink.BeginOperation();
        REQUIRE(!twice);
        refused(twice.Error(), ErrorCode::InvalidArgument);

        // 다른 World는 쓰기 전에 거부한다(그 World는 초기화하지 않아도 된다).
        TerrainTestWorld other(WorldKind::Editor, false);
        REQUIRE(other.world);
        auto elsewhere = sink.CreateSubobject(*other.world, scene.owner,
                                              ObjectTypeIdOf<TerrainStandardLayer>(), "Elsewhere");
        REQUIRE(!elsewhere);
        refused(elsewhere.Error(), ErrorCode::InvalidArgument);
        const ObjectHandle doomed[] = {scene.layers[OpsBase]};
        auto removed = sink.DestroySubobjects(*other.world, Span<const ObjectHandle>(doomed, 1));
        REQUIRE(!removed);
        refused(removed.Error(), ErrorCode::InvalidArgument);

        SinkUnusedPrepare prepare;
        SpawnParams params;
        auto spawned = sink.SpawnActor(*other.world, ObjectTypeIdOf<Terrain>(), params, prepare);
        REQUIRE(!spawned);
        refused(spawned.Error(), ErrorCode::InvalidArgument);
        CHECK(prepare.calls == 0);
        auto destroyed = sink.DestroyActor(*other.world, scene.owner);
        REQUIRE(!destroyed);
        refused(destroyed.Error(), ErrorCode::InvalidArgument);

        TerrainChangeRecord nameless;
        nameless.plane = TerrainChangePlane::Heights;
        auto recorded = sink.RecordChange(nameless);
        REQUIRE(!recorded);
        refused(recorded.Error(), ErrorCode::InvalidArgument);
    }

    // 범위의 Transaction은 닫혔다 — 새 Transaction에서 쓰면 NotFound다.
    {
        TransactionScope scope(editor.History(), "Other");
        auto written = editor.WriteHeights(sink, OpsBase, SinkCorner, SinkHeightA);
        REQUIRE(!written);
        refused(written.Error(), ErrorCode::NotFound);
        sink.EndOperation();
    }

    CHECK(SameEntry(before, scene.Entry(scene.component, OpsBase)));
    CHECK(editor.History().UndoCount() == 0);
    CHECK(editor.EditorWarnings() == 0);
}

// 레벨에 놓은 prefab 인스턴스의 지형은 도구의 검사를 지나지 않은 쓰기도 기록기가 막는다.
TEST(TerrainEditor_SinkRefusesPlacedPrefab) {
    EditorScene editor;
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    const TerrainEditLayerData before = scene.Entry(scene.component, OpsBase);
    TerrainEditorChangeSink sink(editor.History(), editor.GetWorld());
    placed_prefab_test::PlacedPrefabMark mark(editor.GetWorld());
    REQUIRE(mark.Place(scene.owner));
    {
        TransactionScope scope(editor.History(), "Sculpt");
        REQUIRE(sink.BeginOperation());
        auto written = editor.WriteHeights(sink, OpsBase, SinkCorner, SinkHeightA);
        REQUIRE(!written);
        CHECK(written.Error() == ErrorCode::Unsupported);
        CHECK(editor.EditorErrors() == 1);
        sink.EndOperation();
    }

    CHECK(SameEntry(before, scene.Entry(scene.component, OpsBase)));
    CHECK(editor.History().UndoCount() == 0);
    REQUIRE(mark.Release(scene.owner));
}

// 기록 예산은 기록부 예산이다.
TEST(TerrainEditor_SinkSnapshotBudget) {
    EditorScene editor;
    REQUIRE(editor.ready);
    TerrainEditorChangeSink sink(editor.History(), editor.GetWorld());
    CHECK(sink.SnapshotBudgetBytes() == editor.History().Limits().maxSnapshotBytes);
}

// edit layer Create·Delete·Clear·Collapse를 sink로 한 Transaction은 undo가 목록·항목·객체를,
// redo가 조작 뒤 상태를 되돌린다(단계 순서 — 구조 단계·항목 단계·값 단계가 조작 순서로 든다).
TEST(TerrainEditor_SinkEditLayerOperationsUndoRedo) {
    EditorScene editor;
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    TerrainEditorChangeSink sink(editor.History(), world);
    Array<Guid> original(TerrainAllocator());
    scene.Order(original);
    REQUIRE(original.Size() == OpsLayerCount);

    // Create: undo는 목록·항목·객체를 빼고 redo는 같은 GUID로 되살린다.
    Guid created;
    {
        TransactionScope scope(editor.History(), "Create Layer");
        REQUIRE(sink.BeginOperation());
        auto made = CreateTerrainEditLayer(
            world, scene.owner, ObjectTypeIdOf<TerrainStandardLayer>(), Name{}, settings, sink);
        REQUIRE(made);
        created = made.Value();
        sink.EndOperation();
    }

    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    CHECK(order.Size() == OpsLayerCount + 1);
    CHECK(SinkHasEntry(editor, scene.component, created));
    REQUIRE(editor.History().Undo());
    scene.Order(order);
    CHECK(SinkSameOrder(order, original));
    CHECK(!SinkHasEntry(editor, scene.component, created));
    REQUIRE(editor.History().Redo());
    scene.Order(order);
    CHECK(order.Size() == OpsLayerCount + 1);
    CHECK(SinkHasEntry(editor, scene.component, created));
    REQUIRE(editor.History().Undo());

    // Delete: undo는 항목을 byte 그대로 되살린다.
    const TerrainEditLayerData upper = scene.Entry(scene.component, OpsUpper);
    {
        TransactionScope scope(editor.History(), "Delete Layer");
        REQUIRE(sink.BeginOperation());
        REQUIRE(DeleteTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsUpper), sink));
        sink.EndOperation();
    }

    CHECK(!SinkHasEntry(editor, scene.component, OpsLayerGuid(OpsUpper)));
    REQUIRE(editor.History().Undo());
    scene.Order(order);
    CHECK(SinkSameOrder(order, original));
    CHECK(SameEntry(upper, scene.Entry(scene.component, OpsUpper)));
    REQUIRE(editor.History().Redo());
    CHECK(!SinkHasEntry(editor, scene.component, OpsLayerGuid(OpsUpper)));
    REQUIRE(editor.History().Undo());

    // Clear: undo는 바꿔 넣은 항목을 되돌린다.
    {
        TransactionScope scope(editor.History(), "Clear Layer");
        REQUIRE(sink.BeginOperation());
        auto cleared = ClearTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsUpper),
                                             TerrainEditLayerClearTargets::Heightmap, sink);
        REQUIRE(cleared);
        CHECK(cleared.Value());
        sink.EndOperation();
    }

    CHECK(!SameEntry(upper, scene.Entry(scene.component, OpsUpper)));
    REQUIRE(editor.History().Undo());
    CHECK(SameEntry(upper, scene.Entry(scene.component, OpsUpper)));

    // Collapse: Splines를 지운 뒤 Upper를 Base에 합친다. undo는 두 항목과 목록을 되돌린다.
    {
        TransactionScope scope(editor.History(), "Delete Layer");
        REQUIRE(sink.BeginOperation());
        REQUIRE(DeleteTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsSplines), sink));
        sink.EndOperation();
    }

    Array<Guid> pair(TerrainAllocator());
    scene.Order(pair);
    REQUIRE(pair.Size() == 2);
    const TerrainEditLayerData base = scene.Entry(scene.component, OpsBase);
    OpsNoPaintLayers paintLayers;
    {
        TransactionScope scope(editor.History(), "Collapse Layer");
        REQUIRE(sink.BeginOperation());
        REQUIRE(CollapseTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsUpper), paintLayers,
                                         sink));
        sink.EndOperation();
    }

    CHECK(!SinkHasEntry(editor, scene.component, OpsLayerGuid(OpsUpper)));
    CHECK(!SameEntry(base, scene.Entry(scene.component, OpsBase)));
    REQUIRE(editor.History().Undo());
    scene.Order(order);
    CHECK(SinkSameOrder(order, pair));
    CHECK(SameEntry(base, scene.Entry(scene.component, OpsBase)));
    CHECK(SameEntry(upper, scene.Entry(scene.component, OpsUpper)));
    REQUIRE(editor.History().Undo());
    scene.Order(order);
    CHECK(SinkSameOrder(order, original));
    CHECK(editor.BackendWarnings() == 0);
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

} // namespace rocks::test::terrain_editor::change_sink_tests_file
#endif
