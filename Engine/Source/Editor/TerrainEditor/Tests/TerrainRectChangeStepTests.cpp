// 지형 기록 단계 시험이다(Docs/Design/Terrain 5.7절 TN2d4a2 — 에디터 데이터 빌드): 기록 밖에서
// 사라진 component 건너뛰기와 Warning, 맞바꾸기 실패에서 멈춤(뒤 기록은 옮기지 않음)과 Error, 같은
// 방향 다시 적용의 멱등, 기록 검사 거부, BoxCount·SnapshotBytes·단계 성질, reload remap(바꾼
// component·끝난 component 기록 빼기).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <EditorBackend/Transactions/ObjectRemap.h>
#include <EditorBackend/Transactions/ObjectRemapTable.h>
#include <TestSupport/Test.h>

#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::rect_change_step_tests_file {

namespace {

constexpr TerrainVertexRect StepSquare{IntVec2{0, 0}, IntVec2{1, 1}};
constexpr usize StepSquareVertices = 4;
constexpr uint16 StepHeld = 12345;
constexpr uint8 StepHeldWeight = 77;
constexpr double StepFrameSeconds = 1.0 / 60.0;

// component의 Base 높이 사각형 기록이다(쥔 값은 held — StepSquareVertices개).
TerrainChangeRecord StepHeightRecord(ObjectHandle component, const uint16* held,
                                     const Guid& layer) noexcept {
    TerrainChangeRecord change;
    change.component = component;
    change.layerGuid = layer;
    change.plane = TerrainChangePlane::Heights;
    change.localRect = StepSquare;
    change.before16 = Span<const uint16>(held, StepSquareVertices);
    return change;
}

// component의 첫 Base 높이 값이다.
uint16 StepFirstHeight(OpsScene& scene, ObjectHandle component) noexcept {
    const TerrainEditLayerData entry = scene.Entry(component, OpsBase);
    return entry.heights.IsEmpty() ? 0 : entry.heights[0];
}

} // namespace

// 기록 밖에서 사라진 component의 기록은 Warning과 함께 건너뛰고 NotFound다(옮긴 수 0). 남은
// 기록은 옮긴다.
TEST(TerrainEditor_StepSkipsMissingComponent) {
    EditorScene editor(OpsLayerCount, false, true);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    const uint16 held[StepSquareVertices] = {StepHeld, StepHeld, StepHeld, StepHeld};
    TerrainRectChangeStep step(world, scene.owner, OpsTerrainGuid());
    REQUIRE(step.TryAddChange(StepHeightRecord(scene.component, held, OpsLayerGuid(OpsBase))));
    REQUIRE(
        step.TryAddChange(StepHeightRecord(scene.regionComponent, held, OpsLayerGuid(OpsBase))));
    const uint16 ownerBefore = StepFirstHeight(scene, scene.component);
    REQUIRE(world.DestroyComponent(scene.regionComponent));
    // 파괴 큐는 프레임 끝에 정리되고(World 규칙) 회수는 수집이 한다.
    REQUIRE(world.Tick(StepFrameSeconds));
    REQUIRE(TerrainTestCollect(world));

    auto applied = step.Apply(true);
    REQUIRE(!applied);
    CHECK(applied.Error() == ErrorCode::NotFound);
    CHECK(editor.EditorWarnings() == 1);
    CHECK(editor.EditorErrors() == 0);
    Array<ObjectHandle> revived(editor.allocator);
    Array<ObjectHandle> removed(editor.allocator);
    CHECK(step.AppendChanged(revived, removed) == 1);
    CHECK(revived.IsEmpty());
    CHECK(removed.IsEmpty());
    CHECK(StepFirstHeight(scene, scene.component) == StepHeld);

    // 같은 방향을 다시 적용하면 옮긴 기록은 건너뛰고 사라진 기록만 다시 본다.
    auto again = step.Apply(true);
    REQUIRE(!again);
    CHECK(step.AppendChanged(revived, removed) == 0);
    CHECK(StepFirstHeight(scene, scene.component) == StepHeld);
    CHECK(editor.EditorWarnings() == 2);

    // 반대 방향은 옮긴 기록만 되돌린다.
    auto back = step.Apply(false);
    REQUIRE(back);
    CHECK(step.AppendChanged(revived, removed) == 1);
    CHECK(StepFirstHeight(scene, scene.component) == ownerBefore);
}

// 맞바꾸기가 실패하면(없는 layer 항목) Error와 그 오류로 멈추고 앞 기록(undo는 뒤에서부터라 실패한
// 기록 앞 순서의 기록)은 옮기지 않는다.
TEST(TerrainEditor_StepStopsOnSwapFailure) {
    EditorScene editor;
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    const uint16 held[StepSquareVertices] = {StepHeld, StepHeld, StepHeld, StepHeld};
    TerrainRectChangeStep step(editor.GetWorld(), scene.owner, OpsTerrainGuid());
    REQUIRE(step.TryAddChange(StepHeightRecord(scene.component, held, OpsLayerGuid(OpsBase))));
    REQUIRE(step.TryAddChange(StepHeightRecord(scene.component, held, OpsMissingGuid())));
    const uint16 before = StepFirstHeight(scene, scene.component);

    auto applied = step.Apply(true);
    REQUIRE(!applied);
    CHECK(applied.Error() == ErrorCode::NotFound);
    CHECK(editor.EditorErrors() == 1);
    CHECK(editor.EditorWarnings() == 0);
    Array<ObjectHandle> revived(editor.allocator);
    Array<ObjectHandle> removed(editor.allocator);
    CHECK(step.AppendChanged(revived, removed) == 0);
    CHECK(StepFirstHeight(scene, scene.component) == before);
    CHECK(!scene.HasMerge());
}

// 기록 검사·예산·단계 성질: 값 길이가 사각형과 다르거나 component가 null이거나 Removed 사본이
// 없으면 InvalidArgument(그대로다). 예산은 쥔 값과 항목 사본 byte, 상자는 1개, 객체를 붙잡지
// 않는다.
TEST(TerrainEditor_StepRecordsAndBudget) {
    EditorScene editor;
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    const uint16 held[StepSquareVertices] = {StepHeld, StepHeld, StepHeld, StepHeld};
    const uint8 weights[StepSquareVertices] = {StepHeldWeight, StepHeldWeight, StepHeldWeight,
                                               StepHeldWeight};
    TerrainRectChangeStep step(editor.GetWorld(), scene.owner, OpsTerrainGuid());
    CHECK(step.BoxCount() == 1);
    CHECK(!step.TouchesObjects());
    CHECK(!step.Covers(scene.component));
    CHECK(step.ChangesContent());
    CHECK(step.Objects().IsEmpty());
    CHECK(step.SnapshotBytes() == 0);

    REQUIRE(step.TryAddChange(StepHeightRecord(scene.component, held, OpsLayerGuid(OpsBase))));
    CHECK(step.SnapshotBytes() == StepSquareVertices * sizeof(uint16));

    TerrainChangeRecord paint = StepHeightRecord(scene.component, held, OpsLayerGuid(OpsBase));
    paint.plane = TerrainChangePlane::Weights;
    paint.layerInfo = OpsGrass;
    paint.before16 = {};
    paint.before8 = Span<const uint8>(weights, StepSquareVertices);
    REQUIRE(step.TryAddChange(paint));
    const usize rects = StepSquareVertices * (sizeof(uint16) + sizeof(uint8));
    CHECK(step.SnapshotBytes() == rects);

    TerrainChangeRecord shortValues =
        StepHeightRecord(scene.component, held, OpsLayerGuid(OpsBase));
    shortValues.before16 = Span<const uint16>(held, StepSquareVertices - 1);
    auto refused = step.TryAddChange(shortValues);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::InvalidArgument);
    auto nameless =
        step.TryAddChange(StepHeightRecord(ObjectHandle{}, held, OpsLayerGuid(OpsBase)));
    REQUIRE(!nameless);
    CHECK(nameless.Error() == ErrorCode::InvalidArgument);

    const TerrainEditLayerData entry = scene.Entry(scene.component, OpsBase);
    TerrainLayerEntryRecord removedEntry;
    removedEntry.component = scene.component;
    removedEntry.layerGuid = OpsLayerGuid(OpsBase);
    removedEntry.change = TerrainLayerEntryChange::Removed;
    auto missingCopy = step.TryAddLayerEntry(removedEntry);
    REQUIRE(!missingCopy);
    CHECK(missingCopy.Error() == ErrorCode::InvalidArgument);
    removedEntry.removed = &entry;
    REQUIRE(step.TryAddLayerEntry(removedEntry));
    CHECK(step.SnapshotBytes() == rects + OpsVertices * sizeof(uint16));
    CHECK(step.RecordCount() == 3);

    // 옮긴 평면은 byte를 쥐지 않고 뺀 평면은 사본을 쥔다.
    const usize held3 = step.SnapshotBytes();
    TerrainWeightPlaneRecord plane;
    plane.component = scene.component;
    plane.layerGuid = OpsLayerGuid(OpsBase);
    plane.layerInfo = OpsGrass;
    plane.replacement = OpsRock;
    REQUIRE(step.TryAddWeightPlane(plane));
    CHECK(step.SnapshotBytes() == held3);
    plane.replacement = AssetId{};
    auto missingPlane = step.TryAddWeightPlane(plane);
    REQUIRE(!missingPlane);
    CHECK(missingPlane.Error() == ErrorCode::InvalidArgument);
    TerrainEditLayerWeights copy;
    copy.layerInfo = OpsGrass;
    REQUIRE(copy.weights.TryResize(OpsVertices));
    plane.removed = &copy;
    REQUIRE(step.TryAddWeightPlane(plane));
    CHECK(step.SnapshotBytes() == held3 + OpsVertices * sizeof(uint8));
    CHECK(step.RecordCount() == 5);
}

// reload remap은 component handle을 바꾸고 끝난 component의 기록을 빼며(예산도 줄어든다) 바꿨으면
// 참이다. 빈 표는 거짓이다.
TEST(TerrainEditor_StepRemap) {
    EditorScene editor(OpsLayerCount, false, true);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    const uint16 held[StepSquareVertices] = {StepHeld, StepHeld, StepHeld, StepHeld};
    TerrainRectChangeStep step(editor.GetWorld(), scene.owner, OpsTerrainGuid());
    REQUIRE(step.TryAddChange(StepHeightRecord(scene.component, held, OpsLayerGuid(OpsBase))));
    REQUIRE(
        step.TryAddChange(StepHeightRecord(scene.regionComponent, held, OpsLayerGuid(OpsBase))));

    // 새 handle은 아무 다른 객체 handle이면 된다(표는 handle만 본다).
    const ObjectHandle fresh = scene.layers[OpsBase];
    const ObjectReplacement pairs[] = {{scene.component, fresh}};
    const ObjectHandle ended[] = {scene.regionComponent};
    editor::ObjectRemapInput input;
    input.pairs = Span<const ObjectReplacement>(pairs, 1);
    input.ended = Span<const ObjectHandle>(ended, 1);
    editor::ObjectRemapTable table(editor.allocator);
    REQUIRE(table.Build(input));

    auto remapped = step.RemapObjects(table);
    REQUIRE(remapped);
    CHECK(remapped.Value());
    REQUIRE(step.RecordCount() == 1);
    CHECK(step.RecordComponent(0) == fresh);
    CHECK(step.Owner() == scene.owner);
    CHECK(step.SnapshotBytes() == StepSquareVertices * sizeof(uint16));

    editor::ObjectRemapTable empty(editor.allocator);
    auto unchanged = step.RemapObjects(empty);
    REQUIRE(unchanged);
    CHECK(!unchanged.Value());
}

// 기준 Actor(owner)가 끝난 remap은 Destroyed이고 아무것도 바꾸지 않는다(기록·예산·owner 그대로 —
// StructuralStep 계약).
TEST(TerrainEditor_StepRemapEndedOwner) {
    EditorScene editor;
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    const uint16 held[StepSquareVertices] = {StepHeld, StepHeld, StepHeld, StepHeld};
    TerrainRectChangeStep step(editor.GetWorld(), scene.owner, OpsTerrainGuid());
    REQUIRE(step.TryAddChange(StepHeightRecord(scene.component, held, OpsLayerGuid(OpsBase))));
    const usize bytes = step.SnapshotBytes();

    const ObjectHandle ended[] = {scene.owner, scene.component};
    editor::ObjectRemapInput input;
    input.ended = Span<const ObjectHandle>(ended, 2);
    editor::ObjectRemapTable table(editor.allocator);
    REQUIRE(table.Build(input));

    auto remapped = step.RemapObjects(table);
    REQUIRE(!remapped);
    CHECK(remapped.Error() == ErrorCode::Destroyed);
    REQUIRE(step.RecordCount() == 1);
    CHECK(step.RecordComponent(0) == scene.component);
    CHECK(step.Owner() == scene.owner);
    CHECK(step.SnapshotBytes() == bytes);
}

} // namespace rocks::test::terrain_editor::rect_change_step_tests_file
#endif
