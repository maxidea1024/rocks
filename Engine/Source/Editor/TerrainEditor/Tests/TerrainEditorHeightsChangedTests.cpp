// 바닥이 바뀐 알림 시험이다(Docs/Design/Terrain 6.7절 — TerrainWorldSubsystem::OnHeightsChanged):
// 획의 끝에 한 번, undo와 redo, 취소, 값이 그대로인 획, 구멍, 떨어진 두 component, Transaction 밖의
// 병합, 끄는 도중, 없앤 component, 받는 쪽의 편집이 같은 undo에 드는 것, 저장 전.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainHeightsChange.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorChangeSink.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/World/TerrainComponentOps.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>

#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::heights_changed_file {

using editor::TransactionScope;

namespace {

constexpr TerrainMergeKind GroundKinds = TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap;
constexpr uint16 GroundRaised = 40000;
constexpr uint16 GroundHigher = 41000;
// 받는 쪽이 물체를 올리는 높이(cm)다.
constexpr double GroundMovedUp = 100.0;
constexpr uint8 GroundFullWeight = 255;
// 문턱을 여전히 넘는 weight다.
constexpr uint8 GroundStillHole = 200;
constexpr TerrainVertexRect GroundFirst{IntVec2(4, 5), IntVec2(6, 9)};
constexpr TerrainVertexRect GroundSecond{IntVec2(10, 3), IntVec2(12, 6)};

// 받은 알림 하나다.
struct GroundNotice {
    TerrainHeightsChangeKind kind = TerrainHeightsChangeKind::Unrecorded;
    Guid terrainGuid{};
    Array<TerrainHeightsArea> areas{TerrainAllocator()};
    // 알림 안에서 본 것이다.
    bool isOpen = false;
    bool hasMerge = false;
    float height = 0.0f;
};

// 처리기와 받는 쪽을 단 장면이다. 만들기의 병합은 끝내 둔다.
struct GroundScene {
    explicit GroundScene(bool withRegion = false) noexcept
        : editor(OpsLayerCount, false, withRegion),
          merge(editor.GetWorld(), editor.History(), paint, TerrainTestCollision(),
                TerrainTestSplineModulation(), TerrainTestSplineMeshes()),
          sink(editor.History(), editor.GetWorld()) {
        if (!editor.ready || !merge.Attach()) {
            return;
        }

        if (!Merge()) {
            return;
        }

        merge.Tick();
        auto added = Subsystem().OnHeightsChanged().TryAddRaw(this, &GroundScene::Receive);
        ready = added.IsOk();
        if (added) {
            handle = added.Value();
        }
    }

    ~GroundScene() {
        if (ready) {
            (void)Subsystem().OnHeightsChanged().Remove(handle);
        }
    }

    TerrainWorldSubsystem& Subsystem() noexcept {
        return editor.scene.Subsystem();
    }

    // Transaction 밖에서 지형 전체를 병합한다(알리지 않는다).
    bool Merge() noexcept {
        auto scope = editor.History().BeginUnrecorded();
        return scope && Subsystem().RequestFullMerge(OpsTerrainGuid(), GroundKinds) &&
               merge.ProcessPending();
    }

    // 도구처럼 한 조각을 쓰고 바로 병합한다.
    void Raise(const TerrainVertexRect& rect, uint16 value) noexcept {
        REQUIRE(sink.BeginOperation());
        CHECK(editor.WriteHeights(sink, OpsUpper, rect, value));
        sink.EndOperation();
        REQUIRE(Subsystem().RequestFullMerge(OpsTerrainGuid(), TerrainMergeKind::Heightmap));
        CHECK(merge.ProcessPending());
    }

    void Paint(const TerrainVertexRect& rect, uint8 value) noexcept {
        REQUIRE(sink.BeginOperation());
        CHECK(editor.WriteWeights(sink, OpsUpper, EngineTerrainHoleLayerId, rect, value));
        sink.EndOperation();
        REQUIRE(Subsystem().RequestFullMerge(OpsTerrainGuid(), TerrainMergeKind::Weightmap));
        CHECK(merge.ProcessPending());
    }

    void Receive(const TerrainHeightsChange& change) noexcept {
        GroundNotice notice;
        notice.kind = change.kind;
        notice.terrainGuid = change.terrainGuid;
        notice.isOpen = editor.History().IsOpen();
        notice.hasMerge = Subsystem().HasMergeRequests(change.terrainGuid);
        notice.height = Subsystem().SampleHeight(change.terrainGuid, GroundFirst.min).ValueOr(0.0f);
        CHECK(notice.areas.TryAppend(change.areas));
        CHECK(notices.TryPushBack(Move(notice)));
        if (!moved.IsNull() && change.kind == TerrainHeightsChangeKind::Edited) {
            MoveOther();
        }
    }

    // 받는 쪽이 땅 위의 물체를 옮기는 것을 흉내 낸다.
    void MoveOther() noexcept;

    bool Is(usize index, TerrainHeightsChangeKind kind, IntVec2 min, IntVec2 max) const noexcept {
        return index < notices.Size() && notices[index].kind == kind &&
               notices[index].terrainGuid == OpsTerrainGuid() && notices[index].areas.Size() == 1 &&
               notices[index].areas[0].min == min && notices[index].areas[0].max == max;
    }

    EditorScene editor;
    OpsPaintTable paint;
    TerrainEditorMerge merge;
    TerrainEditorChangeSink sink;
    DelegateHandle handle;
    Array<GroundNotice> notices{TerrainAllocator()};
    // 알림을 받으면 옮길 SceneComponent다.
    ObjectHandle moved{};
    bool ready = false;
};

EditWrite GroundMoveOne(void* user, ObjectHandle object, uint32 index) noexcept {
    (void)index;
    EditWrite result;
    auto written = static_cast<World*>(user)->With<SceneComponent>(
        object, [](SceneComponent& component) noexcept {
            Vec3d place = component.RelativeTransform().translation;
            place.z += GroundMovedUp;
            return component.SetRelativeLocation(place);
        });
    result.error = written ? ErrorCode::None : written.Error();
    result.state = written ? EditWriteState::Written : EditWriteState::NotWritten;
    result.changed = written.IsOk();
    return result;
}

double GroundHeightOf(World& world, ObjectHandle component) noexcept {
    auto height = world.With<SceneComponent>(component, [](SceneComponent& value) noexcept {
        return value.RelativeTransform().translation.z;
    });
    CHECK(height);
    return height ? height.Value() : 0.0;
}

bool GroundParse(World& world, StringView name, PropertyPathBuffer& path) noexcept {
    auto lease = world.Objects().Types().Acquire(ObjectTypeIdOf<SceneComponent>());
    return lease && ParsePropertyPath(lease.Value(), name, path);
}

void GroundScene::MoveOther() noexcept {
    World& world = editor.GetWorld();
    PropertyPathBuffer path;
    REQUIRE(GroundParse(world, "relativeTransform", path));
    const ObjectHandle objects[] = {moved};
    const EditItem items[] = {{path.View()}};
    CHECK(EditObjects(world.Objects(), world.Access(),
                      {.objects = objects, .items = items, .origin = EditOrigin::Tool},
                      &GroundMoveOne, &world));
}

} // namespace

// 한 획의 두 조각은 닫을 때 한 번, 합친 사각형으로 알린다. 그때 병합이 끝나 있고 Transaction은 열려
// 있다. undo와 redo는 Restored다.
TEST(TerrainEditorHeights_StrokeUndoRedo) {
    GroundScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.notices.IsEmpty());
    const float before =
        scene.Subsystem().SampleHeight(OpsTerrainGuid(), GroundFirst.min).ValueOr(0.0f);
    {
        TransactionScope scope(scene.editor.History(), "Raise");
        scene.Raise(GroundFirst, GroundRaised);
        scene.Raise(GroundSecond, GroundHigher);
        CHECK(scene.notices.IsEmpty());
    }

    const IntVec2 min(4, 3);
    const IntVec2 max(12, 9);
    REQUIRE(scene.notices.Size() == 1);
    CHECK(scene.Is(0, TerrainHeightsChangeKind::Edited, min, max));
    CHECK(scene.notices[0].isOpen);
    CHECK(!scene.notices[0].hasMerge);
    CHECK(scene.notices[0].height > before);

    REQUIRE(scene.editor.History().Undo());
    REQUIRE(scene.notices.Size() == 2);
    CHECK(scene.Is(1, TerrainHeightsChangeKind::Restored, min, max));
    CHECK(!scene.notices[1].isOpen);
    CHECK(scene.notices[1].height == before);

    REQUIRE(scene.editor.History().Redo());
    REQUIRE(scene.notices.Size() == 3);
    CHECK(scene.Is(2, TerrainHeightsChangeKind::Restored, min, max));
    CHECK(scene.notices[2].height == scene.notices[0].height);

    scene.merge.Tick();
    scene.merge.ProcessBeforeSave();
    CHECK(scene.notices.Size() == 3);
    CHECK(scene.editor.EditorWarnings() == 0 && scene.editor.EditorErrors() == 0);
    CHECK(scene.editor.BackendWarnings() == 0);
}

// 값이 그대로인 획과 취소한 획은 알리지 않는다.
TEST(TerrainEditorHeights_NothingChanged) {
    GroundScene scene;
    REQUIRE(scene.ready);
    {
        TransactionScope scope(scene.editor.History(), "Raise");
        scene.Raise(GroundFirst, GroundRaised);
    }

    REQUIRE(scene.notices.Size() == 1);
    {
        TransactionScope scope(scene.editor.History(), "Raise Again");
        scene.Raise(GroundFirst, GroundRaised);
    }

    CHECK(scene.notices.Size() == 1);
    {
        TransactionScope scope(scene.editor.History(), "Cancelled");
        scene.Raise(GroundFirst, GroundHigher);
        REQUIRE(scope.Cancel());
    }

    scene.merge.Tick();
    CHECK(scene.notices.Size() == 1);
}

// 구멍은 weight가 문턱을 넘나든 정점만 센다.
TEST(TerrainEditorHeights_Holes) {
    GroundScene scene;
    REQUIRE(scene.ready);
    {
        TransactionScope scope(scene.editor.History(), "Hole");
        scene.Paint(GroundFirst, GroundFullWeight);
    }

    REQUIRE(scene.notices.Size() == 1);
    CHECK(scene.Is(0, TerrainHeightsChangeKind::Edited, GroundFirst.min, GroundFirst.max));
    {
        TransactionScope scope(scene.editor.History(), "Still Hole");
        scene.Paint(GroundFirst, GroundStillHole);
    }

    CHECK(scene.notices.Size() == 1);
    REQUIRE(scene.editor.History().Undo());
    CHECK(scene.notices.Size() == 1);
    REQUIRE(scene.editor.History().Undo());
    REQUIRE(scene.notices.Size() == 2);
    CHECK(scene.Is(1, TerrainHeightsChangeKind::Restored, GroundFirst.min, GroundFirst.max));
}

// 떨어진 두 component를 고치면 사각형도 둘이다.
TEST(TerrainEditorHeights_SeparateComponents) {
    GroundScene scene(true);
    REQUIRE(scene.ready);
    const TerrainVertexRect far{IntVec2(OpsQuads + 20, 40), IntVec2(OpsQuads + 25, 44)};
    {
        TransactionScope scope(scene.editor.History(), "Raise Two");
        scene.Raise(GroundFirst, GroundRaised);
        scene.Raise(far, GroundRaised);
    }

    REQUIRE(scene.notices.Size() == 1);
    REQUIRE(scene.notices[0].areas.Size() == 2);
    CHECK(scene.notices[0].areas[0].min == GroundFirst.min);
    CHECK(scene.notices[0].areas[0].max == GroundFirst.max);
    CHECK(scene.notices[0].areas[1].min == far.min);
    CHECK(scene.notices[0].areas[1].max == far.max);
}

// Transaction 밖의 병합은 다음 Tick에 Unrecorded로 알린다.
TEST(TerrainEditorHeights_OutsideTransaction) {
    GroundScene scene;
    REQUIRE(scene.ready);
    TerrainDiscardChangeSink discard;
    REQUIRE(scene.editor.WriteHeights(discard, OpsUpper, GroundFirst, GroundRaised));
    REQUIRE(scene.Merge());
    CHECK(scene.notices.IsEmpty());
    scene.merge.Tick();
    REQUIRE(scene.notices.Size() == 1);
    CHECK(scene.Is(0, TerrainHeightsChangeKind::Unrecorded, GroundFirst.min, GroundFirst.max));
    CHECK(!scene.notices[0].isOpen);
    scene.merge.Tick();
    CHECK(scene.notices.Size() == 1);

    // 저장 전 처리는 Tick을 기다리지 않는다.
    REQUIRE(scene.editor.WriteHeights(discard, OpsUpper, GroundSecond, GroundRaised));
    REQUIRE(scene.Subsystem().RequestFullMerge(OpsTerrainGuid(), GroundKinds));
    scene.merge.ProcessBeforeSave();
    REQUIRE(scene.notices.Size() == 2);
    CHECK(scene.Is(1, TerrainHeightsChangeKind::Unrecorded, GroundSecond.min, GroundSecond.max));
}

// Interactive 편집이 열린 채 닫히면 모아 두었다가 끝난 뒤의 Tick에 알린다.
TEST(TerrainEditorHeights_WaitsForDrag) {
    GroundScene scene;
    REQUIRE(scene.ready);
    World& world = scene.editor.GetWorld();
    auto root = world.With<Actor>(scene.editor.scene.owner,
                                  [](Actor& actor) noexcept { return actor.RootComponent(); });
    REQUIRE(root);
    PropertyPathBuffer path;
    REQUIRE(GroundParse(world, "absoluteScale", path));
    const ObjectHandle objects[] = {root.Value()};
    const EditItem items[] = {{path.View(), EditChangeKind::Interactive}};
    Result<InteractiveEdit> drag = Result<InteractiveEdit>::Failure(ErrorCode::NotFound);
    {
        TransactionScope scope(scene.editor.History(), "Raise");
        scene.Raise(GroundFirst, GroundRaised);
        drag = InteractiveEdit::Begin(world.Objects(), world.Access(),
                                      {objects, items, EditOrigin::Tool});
        REQUIRE(drag);
    }

    scene.merge.Tick();
    CHECK(scene.notices.IsEmpty());
    REQUIRE(drag.Value().Cancel());
    scene.merge.Tick();
    REQUIRE(scene.notices.Size() == 1);
    CHECK(scene.Is(0, TerrainHeightsChangeKind::Unrecorded, GroundFirst.min, GroundFirst.max));
}

// Transaction 안에서 없앤 component는 칸 전체다.
TEST(TerrainEditorHeights_RemovedComponent) {
    GroundScene scene(true);
    REQUIRE(scene.ready);
    World& world = scene.editor.GetWorld();
    {
        TransactionScope scope(scene.editor.History(), "Delete Terrain Components");
        REQUIRE(scene.sink.BeginOperation());
        const ObjectHandle doomed[] = {scene.editor.scene.regionComponent};
        REQUIRE(RemoveTerrainComponents(world, OpsTerrainGuid(), doomed, scene.sink));
        scene.sink.EndOperation();
    }

    REQUIRE(scene.notices.Size() == 1);
    CHECK(scene.Is(0, TerrainHeightsChangeKind::Edited, IntVec2(OpsQuads, 0),
                   IntVec2(2 * OpsQuads, OpsQuads)));
}

// 받는 쪽이 알림 안에서 고친 것은 지형과 같은 undo 하나로 돌아온다.
TEST(TerrainEditorHeights_ReceiverEditsAreRecorded) {
    GroundScene scene;
    REQUIRE(scene.ready);
    World& world = scene.editor.GetWorld();
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto component = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(component);
    scene.moved = component.Value();
    const double before = GroundHeightOf(world, scene.moved);
    {
        TransactionScope scope(scene.editor.History(), "Raise");
        scene.Raise(GroundFirst, GroundRaised);
    }

    REQUIRE(scene.notices.Size() == 1);
    CHECK(GroundHeightOf(world, scene.moved) == before + GroundMovedUp);
    CHECK(scene.editor.History().UndoCount() == 1);
    REQUIRE(scene.editor.History().Undo());
    CHECK(GroundHeightOf(world, scene.moved) == before);
    CHECK(scene.notices.Size() == 2);
    CHECK(scene.editor.BackendWarnings() == 0);
}

} // namespace rocks::test::terrain_editor::heights_changed_file

#endif // ROCKS_WITH_EDITOR_DATA
