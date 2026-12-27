// 지형 병합 처리기 시험이다(Docs/Design/Terrain 5.7절 TN2d4c1 — 에디터 데이터 빌드): Attach 거부·
// Detach, 관찰자 예약(edit layer는 어느 필드든·Terrain은 editLayers만(Create 포함)·바뀌지 않은
// 편집은 아님·취소된 객체·undo는 필드와 상관없이·component는 그 component만·region outer는 아님·
// 지형 root의 relativeTransform), ProcessPending(여러 지형·실패 이어 하기·재진입 Busy), 기록부
// undo(Create·Delete·이동)가 관찰자 예약으로 다시 병합, 닫기 직전 처리가 그 Transaction에 기록,
// 끌기 중 닫기는 예약을 둠, 닫기 처리 실패 뒤 빈 End의 Canceled가 다시 하지 않음과 undo 뒤 남은
// 예약을 기록 없는 구간에서 씀.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Meta/TypeSchema.h>
#include <Object/EditObjects.h>
#include <Object/NativeEditData.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainComponent.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeBatch.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>

#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::merge_tests_file {

using editor::TransactionScope;

namespace {

constexpr TerrainMergeKind MergeAllKinds =
    TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap;

// 지형 이동 시험의 새 Z scale이다(기본 1과 다르다).
constexpr double MergeScaleZ = 2.0;

// 둘째 지형의 GUID다(OpsScene 지형과 다르다).
constexpr uint64 MergeSecondHigh = 0x7365636f6e647465ull;

Guid MergeSecondGuid() noexcept {
    return Guid{MergeSecondHigh, 2};
}

// 칠 layer 섞기 값 소스다: 부른 수를 세고, fail이면 NotFound, merge가 있으면 그 안에서
// ProcessPending을 다시 불러 결과를 둔다(재진입 시험).
class MergeCountingPaint final : public TerrainPaintLayerSource {
public:
    Result<void> Find(const AssetId& layerInfo, TerrainPaintLayerBlend& out) noexcept override {
        ++calls;
        if (merge != nullptr) {
            auto again = merge->ProcessPending();
            reentry = again ? ErrorCode::None : again.Error();
            merge = nullptr;
        }

        if (fail) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        return table.Find(layerInfo, out);
    }

    OpsPaintTable table;
    TerrainEditorMerge* merge = nullptr;
    ErrorCode reentry = ErrorCode::None;
    uint32 calls = 0;
    bool fail = false;
};

// 적용하면 병합만 예약하는 단계다. 값 사각형의 단계처럼 관찰자를 지나지 않는다.
class MergeRequestStep final : public editor::StructuralStep {
public:
    explicit MergeRequestStep(TerrainWorldSubsystem& subsystem) noexcept : subsystem_(subsystem) {
    }

    Result<void> CheckApply() const noexcept override {
        return Result<void>::Success();
    }

    Result<void> Apply(bool toRedoSide) noexcept override {
        (void)toRedoSide;
        return subsystem_.RequestFullMerge(OpsTerrainGuid(), MergeAllKinds);
    }

    usize AppendChanged(Array<ObjectHandle>& revived,
                        Array<ObjectHandle>& removed) const noexcept override {
        (void)revived;
        (void)removed;
        return 1;
    }

    bool Covers(ObjectHandle handle) const noexcept override {
        (void)handle;
        return false;
    }

    bool TouchesObjects() const noexcept override {
        return false;
    }

    Result<bool> RemapObjects(const editor::ObjectRemapTable& table) noexcept override {
        (void)table;
        return Result<bool>::Success(false);
    }

    usize BoxCount() const noexcept override {
        return 1;
    }

private:
    TerrainWorldSubsystem& subsystem_;
};

// 편집 layer 없는 둘째 지형을 놓는다(component 하나, 만들기 예약은 비운다).
Result<void> MergeSpawnSecond(OpsScene& scene) noexcept {
    World& world = scene.GetWorld();
    auto spawned = world.SpawnActorDeferred<Terrain>();
    if (!spawned) {
        return Result<void>::Failure(spawned.Error());
    }

    const ObjectHandle owner = spawned.Value();
    if (auto set = world.With<TerrainProxy>(owner,
                                            [](TerrainProxy& proxy) noexcept {
                                                proxy.terrainGuid = MergeSecondGuid();
                                                proxy.componentSizeQuads = OpsQuads;
                                                proxy.subsectionSizeQuads = OpsQuads;
                                                proxy.numSubsections = 1;
                                            });
        !set) {
        return set;
    }

    auto added = world.AddComponent<TerrainComponent>(owner);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    if (auto set =
            world.With<TerrainComponent>(added.Value(),
                                         [](TerrainComponent& value) noexcept -> Result<void> {
                                             value.sectionBase = IntVec2{0, 0};
                                             return value.SetEditData(OpsEditData(0));
                                         });
        !set) {
        return set;
    }

    if (auto paired = OpsAddCollisionPair(world, owner, IntVec2{0, 0}); !paired) {
        return paired;
    }

    if (auto finished = world.FinishSpawning(owner); !finished) {
        return finished;
    }

    TerrainMergeBatch batch;
    return scene.Subsystem().TakeMergeRequests(MergeSecondGuid(), batch);
}

// type의 필드 text를 path에 읽는다.
bool MergeParsePath(World& world, TypeId type, const char* text,
                    PropertyPathBuffer& path) noexcept {
    auto lease = world.Objects().Types().Acquire(type);
    return lease && ParsePropertyPath(lease.Value(), StringView(text), path);
}

// object의 bool 필드(path)를 value로 쓰는 편집이다(출처 Tool).
Result<EditOutcome> MergeEditBool(World& world, ObjectHandle object, const PropertyPathBuffer& path,
                                  bool value) noexcept {
    SystemAllocator allocator;
    FieldValue field(allocator);
    field.kind = ValueKind::Bool;
    field.boolean = value;
    const ObjectHandle objects[] = {object};
    return EditField(world.Objects(), world.Access(), objects, path.View(), field,
                     EditChangeKind::Committed, EditOrigin::Tool);
}

// object의 double 필드(path)를 value로 쓰는 편집이다(출처 Tool).
Result<EditOutcome> MergeEditDouble(World& world, ObjectHandle object,
                                    const PropertyPathBuffer& path, double value) noexcept {
    SystemAllocator allocator;
    FieldValue field(allocator);
    field.kind = ValueKind::Float64;
    field.float64 = value;
    const ObjectHandle objects[] = {object};
    return EditField(world.Objects(), world.Access(), objects, path.View(), field,
                     EditChangeKind::Committed, EditOrigin::Tool);
}

// actor의 root component다(읽지 못하면 시험 실패와 빈 handle).
ObjectHandle MergeRootOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    CHECK(root);
    return root ? root.Value() : ObjectHandle{};
}

// SceneComponent relativeTransform 필드 id다.
Guid MergeRelativeTransformField() noexcept {
    for (const FieldSchema& schema : GeneratedType<SceneComponent>::Schema().fields) {
        const Span<const char> tool = EffectiveToolName(schema);
        if (StringView(tool.Data(), tool.Size()) == StringView("relativeTransform")) {
            return schema.id;
        }
    }

    return Guid{};
}

// component의 병합 경계 상자다(읽지 못하면 시험 실패와 빈 상자).
Box<double> MergeLocalBox(World& world, ObjectHandle component) noexcept {
    auto box = world.With<TerrainComponent>(
        component, [](TerrainComponent& value) noexcept { return value.cachedLocalBox; });
    CHECK(box);
    return box ? box.Value() : Box<double>{};
}

bool MergeSameBox(const Box<double>& left, const Box<double>& right) noexcept {
    return left.min.x == right.min.x && left.min.y == right.min.y && left.min.z == right.min.z &&
           left.max.x == right.max.x && left.max.y == right.max.y && left.max.z == right.max.z;
}

// undo 통지 하나를 처리기에 직접 넘긴다(fields는 되쓴 필드 — edit layer·Terrain·component 규칙은
// 필드를 보지 않는다).
void MergeSendUndo(TerrainEditorMerge& merge, ObjectHandle object,
                   EditWriteState write = EditWriteState::Written,
                   Span<const Guid> fields = {}) noexcept {
    const ObjectHandle objects[] = {object};
    EditObjectResult results[1];
    results[0].object = object;
    results[0].write = write;
    results[0].changed = write != EditWriteState::NotWritten;
    UndoEvent undo[1];
    undo[0].object = object;
    undo[0].fields = fields;
    EditBatch batch;
    batch.objects = Span<const ObjectHandle>(objects, 1);
    batch.origin = EditOrigin::Undo;
    batch.results = Span<const EditObjectResult>(results, 1);
    batch.undo = Span<const UndoEvent>(undo, 1);
    merge.OnUndoApplied(batch);
}

} // namespace

// Attach는 관찰자 목록·기록부에 단다. 두 번 달기는 InvalidArgument, 관찰자 목록이 없으면
// NotFound다(둘 다 Error). 소멸자가 떼므로 그 뒤 편집은 예약하지 않는다.
TEST(TerrainEditor_MergeAttach) {
    EditorScene editor;
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    OpsNoPaintLayers paint;
    {
        TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                                 TerrainTestSplineModulation(), TerrainTestSplineMeshes());
        CHECK(!merge.IsAttached());
        merge.Detach();
        REQUIRE(merge.Attach());
        CHECK(merge.IsAttached());
        auto again = merge.Attach();
        CHECK(!again);
        CHECK(!again && again.Error() == ErrorCode::InvalidArgument);
        CHECK(editor.EditorErrors() == 1);
        merge.Detach();
        CHECK(!merge.IsAttached());
        REQUIRE(merge.Attach());
    }

    {
        TransactionScope scope(editor.History(), "Rename Layer");
        auto renamed = RenameTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsBase),
                                              scene.fixture.Intern("Renamed"));
        REQUIRE(renamed);
        CHECK(renamed.Value());
        CHECK(!scene.HasMerge());
    }

    CHECK(!scene.HasMerge());

    ObjectRegistry& registry = world.Objects();
    EditObservers* saved = registry.GetEditObservers();
    registry.SetEditObservers(nullptr);
    {
        TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                                 TerrainTestSplineModulation(), TerrainTestSplineMeshes());
        auto attached = merge.Attach();
        CHECK(!attached);
        CHECK(!attached && attached.Error() == ErrorCode::NotFound);
        CHECK(!merge.IsAttached());
    }

    registry.SetEditObservers(saved);
    CHECK(editor.EditorErrors() == 2);
    CHECK(editor.EditorWarnings() == 0);
}

// 편집 예약: edit layer는 어느 필드든(이름·잠그기 포함 — UE와 같다), 같은 값이라 쓰지 않은 편집은
// 아님, Terrain의 editLayers 밖 필드는 아님, region outer의 edit layer는 아님, 취소된 Interactive
// 편집은 예약한다. Create(직접 예약이 없다)는 editLayers 편집으로 예약된다. 지형 root의
// relativeTransform은 예약하고 absoluteScale·region root는 아니다.
TEST(TerrainEditor_MergeReservesEdits) {
    EditorScene editor(OpsLayerCount, false, true);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation(), TerrainTestSplineMeshes());
    REQUIRE(merge.Attach());

    PropertyPathBuffer castShadow;
    REQUIRE(MergeParsePath(world, ObjectTypeIdOf<Terrain>(), "castShadow", castShadow));
    PropertyPathBuffer visible;
    REQUIRE(MergeParsePath(world, ObjectTypeIdOf<TerrainStandardLayer>(), "visible", visible));
    auto regionLayer = world.Objects().NewObject<TerrainStandardLayer>(
        world.Access(), ObjectTypeIdOf<TerrainStandardLayer>(), scene.region, "RegionLayer");
    REQUIRE(regionLayer);
    const ObjectHandle regionLayerHandle = regionLayer.Value().Handle();
    PropertyPathBuffer scaleZ;
    REQUIRE(MergeParsePath(world, ObjectTypeIdOf<SceneComponent>(), "relativeTransform.scale.z",
                           scaleZ));
    PropertyPathBuffer absoluteScale;
    REQUIRE(
        MergeParsePath(world, ObjectTypeIdOf<SceneComponent>(), "absoluteScale", absoluteScale));
    const ObjectHandle ownerRoot = MergeRootOf(world, scene.owner);
    const ObjectHandle regionRoot = MergeRootOf(world, scene.region);
    REQUIRE(!ownerRoot.IsNull() && !regionRoot.IsNull());
    TerrainSettings settings(TerrainAllocator());
    TerrainEditorChangeSink sink(editor.History(), world);
    {
        TransactionScope scope(editor.History(), "Edit Layers");
        auto renamed = RenameTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsBase),
                                              scene.fixture.Intern("Renamed"));
        REQUIRE(renamed);
        CHECK(renamed.Value());
        CHECK(merge.HasNewRequests());
        CHECK(scene.TakeMergeKinds() == MergeAllKinds);

        auto locked = SetTerrainEditLayerLocked(world, scene.owner, OpsLayerGuid(OpsUpper), true);
        REQUIRE(locked);
        CHECK(locked.Value());
        CHECK(scene.TakeMergeKinds() == MergeAllKinds);

        auto same = SetTerrainEditLayerLocked(world, scene.owner, OpsLayerGuid(OpsUpper), true);
        REQUIRE(same);
        CHECK(!same.Value());
        CHECK(!scene.HasMerge());

        auto shadow = MergeEditBool(world, scene.owner, castShadow, false);
        REQUIRE(shadow);
        CHECK(shadow.Value().written == 1);
        CHECK(!scene.HasMerge());

        auto hidden = MergeEditBool(world, regionLayerHandle, visible, false);
        REQUIRE(hidden);
        CHECK(hidden.Value().written == 1);
        CHECK(!scene.HasMerge());

        const ObjectHandle objects[] = {scene.layers[OpsBase]};
        const EditItem items[] = {{visible.View(), EditChangeKind::Interactive}};
        auto drag = InteractiveEdit::Begin(world.Objects(), world.Access(),
                                           {objects, items, EditOrigin::Tool});
        REQUIRE(drag);
        CHECK(!scene.HasMerge());
        REQUIRE(drag.Value().Cancel());
        CHECK(scene.TakeMergeKinds() == MergeAllKinds);

        REQUIRE(sink.BeginOperation());
        auto created = CreateTerrainEditLayer(
            world, scene.owner, ObjectTypeIdOf<TerrainStandardLayer>(), Name{}, settings, sink);
        REQUIRE(created);
        sink.EndOperation();
        CHECK(scene.TakeMergeKinds() == MergeAllKinds);

        auto scaled = MergeEditDouble(world, ownerRoot, scaleZ, MergeScaleZ);
        REQUIRE(scaled);
        CHECK(scaled.Value().written == 1);
        CHECK(scene.TakeMergeKinds() == MergeAllKinds);

        auto absolute = MergeEditBool(world, ownerRoot, absoluteScale, true);
        REQUIRE(absolute);
        CHECK(absolute.Value().written == 1);
        CHECK(!scene.HasMerge());

        auto regionScaled = MergeEditDouble(world, regionRoot, scaleZ, MergeScaleZ);
        REQUIRE(regionScaled);
        CHECK(regionScaled.Value().written == 1);
        CHECK(!scene.HasMerge());
    }

    CHECK(!scene.HasMerge());
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// undo 예약: 되쓴 edit layer·Terrain은 지형 전체, component는 그 component만(region component
// 포함), 되쓰지 못한 객체와 region outer의 edit layer는 아니다. 지형 root는 relativeTransform을
// 되썼을 때만 지형 전체다(region root는 아니다).
TEST(TerrainEditor_MergeReservesUndo) {
    EditorScene editor(OpsLayerCount, false, true);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation(), TerrainTestSplineMeshes());
    REQUIRE(merge.Attach());

    MergeSendUndo(merge, scene.component);
    TerrainMergeBatch batch;
    REQUIRE(scene.Subsystem().TakeMergeRequests(OpsTerrainGuid(), batch));
    CHECK(batch.full == TerrainMergeKind::None);
    REQUIRE(batch.components.Size() == 1);
    CHECK(batch.components[0].component == scene.component);
    CHECK(batch.components[0].kind == MergeAllKinds);
    CHECK(merge.HasNewRequests());

    MergeSendUndo(merge, scene.regionComponent);
    REQUIRE(scene.Subsystem().TakeMergeRequests(OpsTerrainGuid(), batch));
    REQUIRE(batch.components.Size() == 1);
    CHECK(batch.components[0].component == scene.regionComponent);

    MergeSendUndo(merge, scene.layers[OpsSplines]);
    CHECK(scene.TakeMergeKinds() == MergeAllKinds);
    MergeSendUndo(merge, scene.owner);
    CHECK(scene.TakeMergeKinds() == MergeAllKinds);
    MergeSendUndo(merge, scene.layers[OpsBase], EditWriteState::NotWritten);
    CHECK(!scene.HasMerge());

    auto regionLayer = world.Objects().NewObject<TerrainStandardLayer>(
        world.Access(), ObjectTypeIdOf<TerrainStandardLayer>(), scene.region, "RegionLayer");
    REQUIRE(regionLayer);
    MergeSendUndo(merge, regionLayer.Value().Handle());
    CHECK(!scene.HasMerge());

    const Guid moved[] = {MergeRelativeTransformField()};
    REQUIRE(!(moved[0] == Guid{}));
    const ObjectHandle ownerRoot = MergeRootOf(world, scene.owner);
    const ObjectHandle regionRoot = MergeRootOf(world, scene.region);
    MergeSendUndo(merge, ownerRoot, EditWriteState::Written, moved);
    CHECK(scene.TakeMergeKinds() == MergeAllKinds);
    MergeSendUndo(merge, ownerRoot);
    CHECK(!scene.HasMerge());
    MergeSendUndo(merge, regionRoot, EditWriteState::Written, moved);
    CHECK(!scene.HasMerge());
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// 기록부 undo: Create·Delete·지형 이동의 undo는 관찰자 예약으로 undo 뒤 다시 병합한다(Create·
// 이동은 직접 예약이 없고 Delete의 직접 예약은 조작 때뿐이다). absoluteScale undo는 병합하지
// 않는다. 기록부 Warning·undo 수가 그대로다.
TEST(TerrainEditor_MergeUndoRecorded) {
    EditorScene editor(OpsLayerCount, true);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    MergeCountingPaint paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation(), TerrainTestSplineMeshes());
    REQUIRE(merge.Attach());
    TerrainSettings settings(TerrainAllocator());
    TerrainEditorChangeSink sink(editor.History(), world);
    PropertyPathBuffer scaleZ;
    REQUIRE(MergeParsePath(world, ObjectTypeIdOf<SceneComponent>(), "relativeTransform.scale.z",
                           scaleZ));
    PropertyPathBuffer absoluteScale;
    REQUIRE(
        MergeParsePath(world, ObjectTypeIdOf<SceneComponent>(), "absoluteScale", absoluteScale));
    const ObjectHandle ownerRoot = MergeRootOf(world, scene.owner);
    REQUIRE(!ownerRoot.IsNull());
    const uint32 warningsBefore = editor.BackendWarnings();

    {
        TransactionScope scope(editor.History(), "Create Layer");
        REQUIRE(sink.BeginOperation());
        REQUIRE(CreateTerrainEditLayer(world, scene.owner, ObjectTypeIdOf<TerrainStandardLayer>(),
                                       Name{}, settings, sink));
        sink.EndOperation();
    }

    CHECK(!scene.HasMerge());
    uint32 calls = paint.calls;
    REQUIRE(editor.History().Undo());
    CHECK(paint.calls > calls);
    CHECK(!scene.HasMerge());

    {
        TransactionScope scope(editor.History(), "Delete Layer");
        REQUIRE(sink.BeginOperation());
        REQUIRE(DeleteTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsUpper), sink));
        sink.EndOperation();
    }

    CHECK(!scene.HasMerge());
    calls = paint.calls;
    REQUIRE(editor.History().Undo());
    CHECK(paint.calls > calls);
    CHECK(!scene.HasMerge());

    {
        TransactionScope scope(editor.History(), "Scale Terrain");
        REQUIRE(MergeEditDouble(world, ownerRoot, scaleZ, MergeScaleZ));
    }

    CHECK(!scene.HasMerge());
    calls = paint.calls;
    REQUIRE(editor.History().Undo());
    CHECK(paint.calls > calls);
    CHECK(!scene.HasMerge());

    {
        TransactionScope scope(editor.History(), "Absolute Scale");
        REQUIRE(MergeEditBool(world, ownerRoot, absoluteScale, true));
    }

    calls = paint.calls;
    REQUIRE(editor.History().Undo());
    CHECK(paint.calls == calls);
    CHECK(!scene.HasMerge());
    CHECK(editor.History().UndoCount() == 0);
    CHECK(editor.BackendWarnings() == warningsBefore);
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// 단계만 예약하고 되돌린 필드가 없는 undo와 redo도 바로 병합한다.
TEST(TerrainEditor_MergeUndoStepRequests) {
    EditorScene editor(OpsLayerCount, true);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    MergeCountingPaint paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation(), TerrainTestSplineMeshes());
    REQUIRE(merge.Attach());
    {
        TransactionScope scope(editor.History(), "Request Only");
        auto made = UniquePtr<MergeRequestStep>::TryMake(TerrainAllocator(), scene.Subsystem());
        REQUIRE(made);
        UniquePtr<editor::StructuralStep> step = Move(made.Value());
        REQUIRE(editor.History().ReserveStructural());
        REQUIRE(editor.History().RecordStructural(step));
    }

    uint32 calls = paint.calls;
    REQUIRE(editor.History().Undo());
    CHECK(paint.calls > calls);
    CHECK(!scene.HasMerge());
    calls = paint.calls;
    REQUIRE(editor.History().Redo());
    CHECK(paint.calls > calls);
    CHECK(!scene.HasMerge());
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// ProcessPending: 예약이 없으면 0, 두 지형을 모두 처리, 한 지형이 실패해도 다른 지형을 처리하고 첫
// 오류(실패한 예약은 되돌아온다), 처리 안에서 다시 부르면 Busy다.
TEST(TerrainEditor_MergeProcessPending) {
    EditorScene editor(OpsLayerCount, true);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    MergeCountingPaint paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation(), TerrainTestSplineMeshes());
    {
        auto scope = editor.History().BeginUnrecorded();
        REQUIRE(scope);
        REQUIRE(MergeSpawnSecond(scene));
    }

    const uint32 warningsBefore = editor.BackendWarnings();
    auto none = merge.ProcessPending();
    REQUIRE(none);
    CHECK(none.Value() == 0);
    CHECK(paint.calls == 0);

    TerrainWorldSubsystem& subsystem = scene.Subsystem();
    REQUIRE(subsystem.RequestFullMerge(OpsTerrainGuid(), MergeAllKinds));
    REQUIRE(subsystem.RequestFullMerge(MergeSecondGuid(), MergeAllKinds));
    {
        auto scope = editor.History().BeginUnrecorded();
        REQUIRE(scope);
        auto processed = merge.ProcessPending();
        REQUIRE(processed);
        CHECK(processed.Value() == 2);
    }

    CHECK(!scene.HasMerge());
    CHECK(!subsystem.HasMergeRequests(MergeSecondGuid()));
    CHECK(paint.calls > 0);

    paint.fail = true;
    REQUIRE(subsystem.RequestFullMerge(OpsTerrainGuid(), MergeAllKinds));
    REQUIRE(subsystem.RequestFullMerge(MergeSecondGuid(), MergeAllKinds));
    {
        auto scope = editor.History().BeginUnrecorded();
        REQUIRE(scope);
        auto failed = merge.ProcessPending();
        CHECK(!failed);
        CHECK(!failed && failed.Error() == ErrorCode::NotFound);
    }

    CHECK(scene.HasMerge());
    CHECK(!subsystem.HasMergeRequests(MergeSecondGuid()));

    paint.fail = false;
    paint.merge = &merge;
    {
        auto scope = editor.History().BeginUnrecorded();
        REQUIRE(scope);
        auto processed = merge.ProcessPending();
        REQUIRE(processed);
        CHECK(processed.Value() == 1);
    }

    CHECK(paint.reentry == ErrorCode::Busy);
    CHECK(!scene.HasMerge());
    CHECK(editor.EditorErrors() == 1);
    CHECK(editor.BackendWarnings() == warningsBefore);
}

// 레벨을 연 뒤에 등록된 지형: 남은 병합을 담은 편집 소스가 들어오면 편집 알림 없이도 다음 Tick이
// 병합한다. 그 뒤의 Tick은 다시 하지 않는다.
TEST(TerrainEditor_MergeRestoredAfterOpen) {
    EditorScene editor(OpsLayerCount, true);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    MergeCountingPaint paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation(), TerrainTestSplineMeshes());
    REQUIRE(merge.Attach());
    TerrainWorldSubsystem& subsystem = scene.Subsystem();
    REQUIRE(subsystem.RequestFullMerge(OpsTerrainGuid(), MergeAllKinds));
    {
        auto scope = editor.History().BeginUnrecorded();
        REQUIRE(scope);
        REQUIRE(merge.ProcessPending());
    }

    merge.Tick();
    CHECK(!merge.HasNewRequests() && !scene.HasMerge());

    // 병합이 남은 채 저장한 byte를 만들고, 예약을 비운 다음 그 byte를 다시 읽는다.
    const TerrainInfo* info = subsystem.FindInfo(OpsTerrainGuid());
    REQUIRE(info != nullptr);
    const ObjectHandle component = info->FindComponent(IntVec2{0, 0});
    REQUIRE(subsystem.RequestMerge(OpsTerrainGuid(), component, TerrainMergeKind::Weightmap));
    Array<uint8> bytes(scene.fixture.allocator);
    auto written = world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        NativeEditDataWriter writer(bytes, NativeEditDataPurpose::LevelSave);
        return value.WriteNativeEditData(writer).IsOk();
    });
    REQUIRE(written && written.Value());
    TerrainMergeBatch taken;
    REQUIRE(subsystem.TakeMergeRequests(OpsTerrainGuid(), taken));
    auto read = world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        NativeEditDataReader reader(bytes.View(), NativeEditDataPurpose::LevelSave);
        return value.ReadNativeEditData(reader).IsOk();
    });
    REQUIRE(read && read.Value());
    REQUIRE(scene.HasMerge());

    paint.calls = 0;
    merge.Tick();
    CHECK(!scene.HasMerge());
    CHECK(paint.calls > 0);
    paint.calls = 0;
    merge.Tick();
    CHECK(paint.calls == 0);
    CHECK(editor.EditorErrors() == 0 && editor.EditorWarnings() == 0);
}

// 닫기 직전 처리: 위 layer를 숨긴 Transaction의 병합 쓰기(경계 상자)가 그 Transaction에 들어
// undo·redo가 함께 되돌린다. undo·redo 뒤 처리는 되돌린 값과 같아 쓰지 않는다(기록부 Warning 0).
TEST(TerrainEditor_MergeClosingRecords) {
    EditorScene editor;
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation(), TerrainTestSplineMeshes());
    REQUIRE(merge.Attach());
    REQUIRE(scene.Subsystem().RequestFullMerge(OpsTerrainGuid(), MergeAllKinds));
    {
        auto scope = editor.History().BeginUnrecorded();
        REQUIRE(scope);
        REQUIRE(merge.ProcessPending());
    }

    const Box<double> shown = MergeLocalBox(world, scene.component);
    {
        TransactionScope scope(editor.History(), "Hide Upper");
        auto hidden = SetTerrainEditLayerVisible(world, scene.owner, OpsLayerGuid(OpsUpper), false);
        REQUIRE(hidden);
        CHECK(hidden.Value());
        CHECK(scene.HasMerge());
    }

    CHECK(!scene.HasMerge());
    CHECK(editor.History().UndoCount() == 1);
    const Box<double> hiddenBox = MergeLocalBox(world, scene.component);
    CHECK(!MergeSameBox(shown, hiddenBox));

    REQUIRE(editor.History().Undo());
    CHECK(MergeSameBox(shown, MergeLocalBox(world, scene.component)));
    CHECK(!scene.HasMerge());
    REQUIRE(editor.History().Redo());
    CHECK(MergeSameBox(hiddenBox, MergeLocalBox(world, scene.component)));
    CHECK(!scene.HasMerge());
    CHECK(editor.History().UndoCount() == 1);
    CHECK(editor.BackendWarnings() == 0);
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// 끌기(Interactive 편집)가 열린 채 Transaction이 닫히면 닫기 직전·Finalized 통지 모두 처리하지
// 않고 예약을 둔다(관찰자 예약으로 새 예약 마커가 켜진 채 — Warning·Error 없음).
TEST(TerrainEditor_MergeClosingSkipsDuringDrag) {
    EditorScene editor(OpsLayerCount, true);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    MergeCountingPaint paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation(), TerrainTestSplineMeshes());
    REQUIRE(merge.Attach());
    PropertyPathBuffer visible;
    REQUIRE(MergeParsePath(world, ObjectTypeIdOf<TerrainStandardLayer>(), "visible", visible));
    const ObjectHandle objects[] = {scene.layers[OpsBase]};
    const EditItem items[] = {{visible.View(), EditChangeKind::Interactive}};
    Result<InteractiveEdit> drag = Result<InteractiveEdit>::Failure(ErrorCode::NotFound);
    {
        TransactionScope scope(editor.History(), "Drag");
        auto renamed = RenameTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsUpper),
                                              scene.fixture.Intern("Renamed"));
        REQUIRE(renamed);
        CHECK(merge.HasNewRequests());
        drag = InteractiveEdit::Begin(world.Objects(), world.Access(),
                                      {objects, items, EditOrigin::Tool});
        REQUIRE(drag);
        CHECK(editor.History().OpenEditCount() == 1);
    }

    CHECK(scene.HasMerge());
    CHECK(merge.HasNewRequests());
    CHECK(paint.calls == 0);
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
    REQUIRE(drag.Value().Cancel());
}

// 닫기 직전 처리가 실패하면 Warning과 함께 예약이 남고, 같은 닫기의 통지(빈 End의 Canceled·
// 커밋의 Finalized)가 다시 처리하지 않는다(칠 소스는 닫기마다 한 번 불렸다 — 둘 다 관찰자 예약으로
// 마커가 켜진 채 닫는다). 남은 예약은 다음 undo 뒤 기록 없는 구간에서 기록부 Warning 없이 쓴다.
TEST(TerrainEditor_MergeAfterFailedClosing) {
    EditorScene editor(OpsLayerCount, true);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    MergeCountingPaint paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation(), TerrainTestSplineMeshes());
    REQUIRE(merge.Attach());
    REQUIRE(scene.Subsystem().RequestFullMerge(OpsTerrainGuid(), MergeAllKinds));
    {
        auto scope = editor.History().BeginUnrecorded();
        REQUIRE(scope);
        REQUIRE(merge.ProcessPending());
    }

    PropertyPathBuffer visible;
    REQUIRE(MergeParsePath(world, ObjectTypeIdOf<TerrainStandardLayer>(), "visible", visible));
    const ObjectHandle objects[] = {scene.layers[OpsBase]};
    const EditItem items[] = {{visible.View(), EditChangeKind::Interactive}};
    paint.fail = true;
    paint.calls = 0;
    {
        TransactionScope scope(editor.History(), "Nothing");
        auto drag = InteractiveEdit::Begin(world.Objects(), world.Access(),
                                           {objects, items, EditOrigin::Tool});
        REQUIRE(drag);
        REQUIRE(drag.Value().Cancel());
        CHECK(merge.HasNewRequests());
    }

    CHECK(paint.calls == 1);
    CHECK(scene.HasMerge());
    CHECK(!merge.HasNewRequests());
    CHECK(editor.History().UndoCount() == 0);
    CHECK(editor.EditorWarnings() == 1);

    {
        TransactionScope scope(editor.History(), "Rename Layer");
        auto renamed = RenameTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsBase),
                                              scene.fixture.Intern("Renamed"));
        REQUIRE(renamed);
        CHECK(renamed.Value());
    }

    CHECK(paint.calls == 2);
    CHECK(scene.HasMerge());
    CHECK(editor.EditorWarnings() == 2);
    const usize undoCount = editor.History().UndoCount();
    CHECK(undoCount >= 1);

    paint.fail = false;
    const uint32 warningsBefore = editor.BackendWarnings();
    REQUIRE(editor.History().Undo());
    CHECK(paint.calls > 2);
    CHECK(!scene.HasMerge());
    CHECK(editor.History().UndoCount() == undoCount - 1);
    CHECK(editor.BackendWarnings() == warningsBefore);
    CHECK(editor.EditorWarnings() == 2);
}

} // namespace rocks::test::terrain_editor::merge_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
