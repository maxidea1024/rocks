// 지형 component 더하기와 지우기의 기록 시험이다(Docs/Design/Terrain 7.9.8절 — 에디터 데이터 빌드):
// undo와 redo 되풀이(같은 handle, 편집 소스, 이웃 법선), Cancel, 한 Transaction의 여러 번 적용,
// 준비 실패, 조작 범위 밖 쓰기, 도구 없이 사라진 component의 이웃(프레임, 저장 전, 레벨 열기),
// 칠한 여러 layer의 undo, 지형 Actor 지우기와 섞인 undo, 저장 전 처리.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/Edit/TerrainComponentPrepare.h>
#include <TerrainTools/World/TerrainComponentOps.h>
#include <TestSupport/Test.h>

#include "../../../Developer/TerrainTools/Tests/TerrainComponentOpsTestSupport.h"
#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::components_tests_file {

using namespace terrain_component_ops;
using editor::TransactionScope;

namespace {

constexpr int32 ComponentsCountX = 3;
constexpr int32 ComponentsCountY = 2;
constexpr usize ComponentsCount = 6;
constexpr uint32 ComponentsRounds = 2;
constexpr IntVec2 ComponentsMiddle{1, 0};
constexpr IntVec2 ComponentsNext{ComponentsCountX, 0};
constexpr IntVec2 ComponentsAfterNext{ComponentsCountX + 1, 0};
constexpr ErrorCode ComponentsPrepareError = ErrorCode::Cancelled;

// 처리기와 에디터 sink를 두고, 병합까지 끝난 3 × 2 지형으로 시작하는 장면이다.
struct ComponentsScene {
    ComponentsScene() noexcept
        : merge(editor.GetWorld(), editor.History(), paint, TerrainTestCollision(),
                TerrainTestSplineModulation()) {
        if (!editor.ready) {
            return;
        }

        {
            auto unrecorded = editor.History().BeginUnrecorded();
            guid = unrecorded
                       ? PartsCreatePattern(editor.GetWorld(), ComponentsCountX, ComponentsCountY)
                       : Guid{};
        }

        ready = guid != Guid{} && merge.Attach().IsOk() && Read(before);
    }

    bool Read(Array<PartsValues>& out) noexcept {
        return PartsRead(editor.GetWorld(), guid, out);
    }

    // 지금 상태가 values와 같고(handle, 편집 소스, 병합 결과) 남은 예약이 없는지다.
    bool Is(const Array<PartsValues>& values) noexcept {
        Array<PartsValues> now(TerrainAllocator());
        return Read(now) && PartsSame(values, now, true) &&
               !editor.scene.Subsystem().HasMergeRequests(guid);
    }

    // 열린 Transaction 안에서 조작 하나로 더한다.
    Result<void> Add(Span<const IntVec2> keys) noexcept {
        if (auto begun = sink.BeginOperation(); !begun) {
            return begun;
        }

        Array<ObjectHandle> added(TerrainAllocator());
        auto result = AddTerrainComponents(editor.GetWorld(), guid, keys, sink, added);
        sink.EndOperation();
        return result;
    }

    // 열린 Transaction 안에서 조작 하나로 key 칸을 지운다.
    Result<void> Remove(IntVec2 key) noexcept {
        if (auto begun = sink.BeginOperation(); !begun) {
            return begun;
        }

        const ObjectHandle doomed[] = {PartsComponent(editor.GetWorld(), guid, key)};
        auto result = RemoveTerrainComponents(editor.GetWorld(), guid, doomed, sink);
        sink.EndOperation();
        return result;
    }

    const TerrainInfo& Info() noexcept {
        return *PartsInfo(editor.GetWorld(), guid);
    }

    void CheckQuiet() noexcept {
        CHECK(editor.BackendWarnings() == 0);
        CHECK(editor.EditorWarnings() == 0);
        CHECK(editor.EditorErrors() == 0);
        CHECK(editor.scene.logs.ToolWarnings() == 0);
        CHECK(editor.scene.logs.ToolErrors() == 0);
        CHECK(editor.scene.logs.Warnings() == 0);
        CHECK(editor.scene.logs.Errors() == 0);
    }

    EditorScene editor;
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge;
    TerrainEditorChangeSink sink{editor.History(), editor.GetWorld()};
    Guid guid;
    Array<PartsValues> before{TerrainAllocator()};
    bool ready = false;
};

// 늘 실패하는 준비다.
class ComponentsFailingPrepare final : public TerrainComponentPrepare {
public:
    Result<void> Prepare(World& world, ObjectHandle component) noexcept override {
        (void)world;
        prepared = component;
        return Result<void>::Failure(ComponentsPrepareError);
    }

    ObjectHandle prepared{};
};

// 방금 끝난 조작을 되돌리고 다시 하기를 되풀이한다. 되돌리면 처음과, 다시 하면 조작 뒤와 같다.
void ComponentsUndoRounds(ComponentsScene& setup) noexcept {
    Array<PartsValues> after(TerrainAllocator());
    REQUIRE(setup.Read(after));
    CHECK(!PartsSame(setup.before, after, true));
    for (uint32 round = 0; round < ComponentsRounds; ++round) {
        REQUIRE(setup.editor.History().Undo());
        CHECK(setup.Is(setup.before));
        CHECK(setup.Info().CollisionComponentCount() == setup.before.Size());
        REQUIRE(setup.editor.History().Redo());
        CHECK(setup.Is(after));
        CHECK(setup.Info().CollisionComponentCount() == after.Size());
    }
}

// 가운데 component를 도구 없이 지우고 process를 부르면, 도구로 지운 것과 같아진다.
template <typename Process>
void ComponentsRemoveElsewhere(Process&& process) noexcept {
    ComponentsScene setup;
    REQUIRE(setup.ready);
    World& world = setup.editor.GetWorld();
    {
        TransactionScope scope(setup.editor.History(), "Delete Terrain Components");
        REQUIRE(setup.Remove(ComponentsMiddle));
    }

    Array<PartsValues> expected(TerrainAllocator());
    REQUIRE(setup.Read(expected));
    REQUIRE(setup.editor.History().Undo());
    REQUIRE(setup.Is(setup.before));

    REQUIRE(world.DestroyComponent(PartsComponent(world, setup.guid, ComponentsMiddle)));
    REQUIRE(world.DestroyComponent(setup.Info().FindCollisionComponent(ComponentsMiddle)));
    REQUIRE(world.Settle());
    process(setup);
    CHECK(setup.Is(expected));
    setup.CheckQuiet();
}

} // namespace

TEST(TerrainEditorComponents_UndoAdd) {
    ComponentsScene setup;
    REQUIRE(setup.ready);
    const usize undoBefore = setup.editor.History().UndoCount();
    {
        TransactionScope scope(setup.editor.History(), "Add Terrain Components");
        const IntVec2 keys[] = {{ComponentsCountX, 0}, {ComponentsCountX, 1}};
        REQUIRE(setup.Add(keys));
    }

    CHECK(setup.editor.History().UndoCount() == undoBefore + 1);
    CHECK(setup.Info().ComponentCount() == ComponentsCount + 2);
    {
        // 닫을 때 병합해 한 번에 만든 지형과 같다. 견줄 지형은 기록 없이 만든다.
        auto unrecorded = setup.editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        CHECK(PartsMatchesFresh(setup.editor.GetWorld(), setup.guid, ComponentsCountX + 1,
                                ComponentsCountY));
    }

    ComponentsUndoRounds(setup);
    setup.CheckQuiet();
}

TEST(TerrainEditorComponents_UndoRemove) {
    ComponentsScene setup;
    REQUIRE(setup.ready);
    const usize undoBefore = setup.editor.History().UndoCount();
    {
        TransactionScope scope(setup.editor.History(), "Delete Terrain Components");
        REQUIRE(setup.Remove(ComponentsMiddle));
    }

    CHECK(setup.editor.History().UndoCount() == undoBefore + 1);
    CHECK(setup.Info().ComponentCount() == ComponentsCount - 1);
    ComponentsUndoRounds(setup);
    setup.CheckQuiet();
}

TEST(TerrainEditorComponents_CancelRestores) {
    ComponentsScene setup;
    REQUIRE(setup.ready);
    const usize undoBefore = setup.editor.History().UndoCount();
    {
        TransactionScope scope(setup.editor.History(), "Edit Terrain Components");
        const IntVec2 keys[] = {ComponentsNext};
        REQUIRE(setup.Add(keys));
        REQUIRE(setup.Remove(ComponentsMiddle));
        REQUIRE(setup.merge.ProcessPending());
        REQUIRE(scope.Cancel());
    }

    CHECK(setup.editor.History().UndoCount() == undoBefore);
    CHECK(setup.Is(setup.before));
    setup.CheckQuiet();
}

// 한 번 끄는 동안 적용마다 병합하므로, 다음 적용이 앞 적용의 칸을 잇고 undo는 한 번이다. 결과는 두
// 칸을 한 번에 더한 것과 같다.
TEST(TerrainEditorComponents_UndoDrag) {
    Array<PartsValues> atOnce(TerrainAllocator());
    {
        ComponentsScene setup;
        REQUIRE(setup.ready);
        TransactionScope scope(setup.editor.History(), "Add Terrain Components");
        const IntVec2 keys[] = {ComponentsNext, ComponentsAfterNext};
        REQUIRE(setup.Add(keys));
        REQUIRE(setup.merge.ProcessPending());
        REQUIRE(setup.Read(atOnce));
    }

    ComponentsScene setup;
    REQUIRE(setup.ready);
    const usize undoBefore = setup.editor.History().UndoCount();
    {
        TransactionScope scope(setup.editor.History(), "Add Terrain Components");
        for (const IntVec2 key : {ComponentsNext, ComponentsAfterNext}) {
            const IntVec2 keys[] = {key};
            REQUIRE(setup.Add(keys));
            REQUIRE(setup.merge.ProcessPending());
            CHECK(!setup.editor.scene.Subsystem().HasMergeRequests(setup.guid));
        }
    }

    CHECK(setup.editor.History().UndoCount() == undoBefore + 1);
    CHECK(setup.Info().ComponentCount() == ComponentsCount + 2);
    Array<PartsValues> dragged(TerrainAllocator());
    REQUIRE(setup.Read(dragged));
    CHECK(PartsSame(atOnce, dragged, false));
    ComponentsUndoRounds(setup);
    setup.CheckQuiet();
}

// layer가 여럿이고 칠한 지형도 편집 소스 전체(높이, weight, alpha)와 병합 weight까지 되살아난다.
TEST(TerrainEditorComponents_UndoPaintedLayers) {
    EditorScene editor(OpsLayerCount, true);
    REQUIRE(editor.ready);
    World& world = editor.GetWorld();
    OpsSetHeightAlpha(world, editor.scene.component, OpsUpper, OpsUpperHeightAlpha);
    OpsPaintTable paint;
    TerrainEditorMerge merge(world, editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation());
    TerrainEditorChangeSink sink(editor.History(), world);
    REQUIRE(merge.Attach());
    const Guid guid = OpsTerrainGuid();
    REQUIRE(editor.scene.Subsystem().RequestFullMerge(guid, PartsAllKinds));
    {
        auto unrecorded = editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(merge.ProcessPending());
    }

    // 하나를 더해 두고(남은 component가 있도록) 칠한 component를 지운다.
    {
        TransactionScope scope(editor.History(), "Add Terrain Components");
        REQUIRE(sink.BeginOperation());
        const IntVec2 keys[] = {{1, 0}};
        Array<ObjectHandle> added(TerrainAllocator());
        REQUIRE(AddTerrainComponents(world, guid, keys, sink, added));
        sink.EndOperation();
    }

    Array<PartsValues> before(TerrainAllocator());
    REQUIRE(PartsRead(world, guid, before));
    REQUIRE(before.Size() == 2);
    CHECK(before[0].layers.Size() == OpsLayerCount);
    CHECK(!before[0].weights.IsEmpty());
    {
        TransactionScope scope(editor.History(), "Delete Terrain Components");
        REQUIRE(sink.BeginOperation());
        const ObjectHandle doomed[] = {editor.scene.component};
        REQUIRE(RemoveTerrainComponents(world, guid, doomed, sink));
        sink.EndOperation();
    }

    Array<PartsValues> after(TerrainAllocator());
    REQUIRE(PartsRead(world, guid, after));
    CHECK(after.Size() == 1);
    for (uint32 round = 0; round < ComponentsRounds; ++round) {
        Array<PartsValues> now(TerrainAllocator());
        REQUIRE(editor.History().Undo());
        REQUIRE(PartsRead(world, guid, now));
        CHECK(PartsSame(before, now, true));
        REQUIRE(editor.History().Redo());
        REQUIRE(PartsRead(world, guid, now));
        CHECK(PartsSame(after, now, true));
    }

    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
    CHECK(editor.scene.logs.Errors() == 0);
}

TEST(TerrainEditorComponents_PrepareFailure) {
    ComponentsScene setup;
    REQUIRE(setup.ready);
    World& world = setup.editor.GetWorld();
    ComponentsFailingPrepare prepare;
    {
        TransactionScope scope(setup.editor.History(), "Add Terrain Components");
        REQUIRE(setup.sink.BeginOperation());
        auto added = setup.sink.AddComponent(world, setup.Info().Owner(),
                                             ObjectTypeIdOf<TerrainComponent>(), prepare);
        setup.sink.EndOperation();
        REQUIRE(!added);
        CHECK(added.Error() == ComponentsPrepareError);
        CHECK(setup.editor.History().LastOpenStep() == nullptr);
    }

    REQUIRE(world.Settle());
    REQUIRE(TerrainTestCollect(world));
    CHECK(!prepare.prepared.IsNull());
    CHECK(!world.With<TerrainComponent>(prepare.prepared, [](TerrainComponent&) noexcept {}));
    CHECK(setup.Is(setup.before));
}

// 조작 범위 밖에서는 기록 없이 만들거나 없애지 않는다.
TEST(TerrainEditorComponents_OutsideOperation) {
    ComponentsScene setup;
    REQUIRE(setup.ready);
    World& world = setup.editor.GetWorld();
    const IntVec2 keys[] = {ComponentsNext};
    Array<ObjectHandle> added(TerrainAllocator());
    const auto made = AddTerrainComponents(world, setup.guid, keys, setup.sink, added);
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::InvalidArgument);
    CHECK(added.IsEmpty());
    CHECK(setup.editor.EditorErrors() == 1);

    const ObjectHandle doomed[] = {PartsComponent(world, setup.guid, ComponentsMiddle)};
    const auto removed = RemoveTerrainComponents(world, setup.guid, doomed, setup.sink);
    REQUIRE(!removed);
    CHECK(removed.Error() == ErrorCode::InvalidArgument);
    CHECK(setup.editor.EditorErrors() == 2);
    CHECK(setup.Is(setup.before));
}

// 도구를 거치지 않고 사라진 component(Details의 삭제 등)의 이웃 법선도 다음 Tick이 고친다.
TEST(TerrainEditorComponents_RemovedElsewhere) {
    ComponentsRemoveElsewhere([](ComponentsScene& setup) noexcept { setup.merge.Tick(); });
}

// 다음 Tick이 오기 전에 저장해도 고친 값이 저장된다.
TEST(TerrainEditorComponents_RemovedBeforeSave) {
    ComponentsRemoveElsewhere(
        [](ComponentsScene& setup) noexcept { setup.merge.ProcessBeforeSave(); });
}

// 다음 Tick이 오기 전에 레벨을 열어도 없어진 칸을 놓치지 않는다.
TEST(TerrainEditorComponents_RemovedBeforeLevelOpen) {
    ComponentsRemoveElsewhere([](ComponentsScene& setup) noexcept {
        {
            auto unrecorded = setup.editor.History().BeginUnrecorded();
            REQUIRE(unrecorded);
            setup.merge.CheckOpenedTerrains();
        }

        setup.merge.Tick();
    });
}

// 더한 뒤 지형 Actor를 지웠다가 차례로 되돌리면 처음과 같다.
TEST(TerrainEditorComponents_UndoAfterActorDelete) {
    ComponentsScene setup;
    REQUIRE(setup.ready);
    {
        TransactionScope scope(setup.editor.History(), "Add Terrain Components");
        const IntVec2 keys[] = {ComponentsNext};
        REQUIRE(setup.Add(keys));
    }

    Array<PartsValues> added(TerrainAllocator());
    REQUIRE(setup.Read(added));
    {
        TransactionScope scope(setup.editor.History(), "Delete Terrain");
        REQUIRE(setup.sink.BeginOperation());
        REQUIRE(setup.sink.DestroyActor(setup.editor.GetWorld(), setup.Info().Owner()));
        setup.sink.EndOperation();
    }

    CHECK(PartsInfo(setup.editor.GetWorld(), setup.guid) == nullptr);
    REQUIRE(setup.editor.History().Undo());
    CHECK(setup.Is(added));
    REQUIRE(setup.editor.History().Undo());
    CHECK(setup.Is(setup.before));
    setup.CheckQuiet();
}

TEST(TerrainEditorComponents_SaveAfterUndo) {
    ComponentsScene setup;
    REQUIRE(setup.ready);
    {
        TransactionScope scope(setup.editor.History(), "Delete Terrain Components");
        REQUIRE(setup.Remove(ComponentsMiddle));
    }

    REQUIRE(setup.editor.History().Undo());
    setup.merge.ProcessBeforeSave();
    CHECK(setup.Is(setup.before));
    CHECK(!setup.merge.HasNewRequests());
    setup.CheckQuiet();
}

} // namespace rocks::test::terrain_editor::components_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
