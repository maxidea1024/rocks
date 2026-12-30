// 지형 패치 감시 시험이다(Docs/Design/Terrain 15.7절 — 에디터 데이터 빌드): 바뀐 component와 종류만
// 예약하기, 놓기, 값 바꾸기, 옮기기, 지우기와 그 undo·redo, 지형 옮기기, 끄는 동안의 설정.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <TerrainEditor/TerrainEditorPatchWatch.h>
#include <TestSupport/Test.h>

#include "TerrainEditorDragSettings.h"
#include "TerrainEditorPatchWatchTestSupport.h"

namespace rocks::test::terrain_editor::patch_watch_tests_file {

using namespace terrain_group;
using namespace terrain_editor_patch;
using editor::TransactionScope;
using terrain_edit_layer_ops::PatchPlan;

// 바뀐 패치가 닿는 component에, 바뀐 종류만 예약한다. 같은 것을 두 번 예약하지 않는다.
TEST(TerrainEditorPatch_RequestsOnlyWhatChanged) {
    PatchWatchScene scene;
    REQUIRE(scene.ready);
    scene.merge.Detach();
    TerrainEditorPatchWatch watch(scene.editor.GetWorld());
    CHECK(!watch.Check());
    REQUIRE(!scene.Add(PatchPlan{}).IsNull());
    REQUIRE(watch.Check());
    CHECK(!watch.Check());
    TerrainMergeBatch batch;
    REQUIRE(scene.editor.scene.Subsystem().TakeMergeRequests(OpsTerrainGuid(), batch));
    CHECK(batch.full == TerrainMergeKind::None);
    REQUIRE(batch.components.Size() == 1);
    CHECK(batch.components[0].component == scene.editor.scene.component);
    CHECK(batch.components[0].kind == TerrainMergeKind::Heightmap);

    // 병합하지 않고 버린 예약은 처음부터 다시 볼 때 다시 찾는다.
    watch.Clear();
    CHECK(watch.Check());
    {
        auto unrecorded = scene.editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        scene.patches.Process(TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
    }

    watch.Clear();
    CHECK(!watch.Check());
}

// 패치의 값과 자리를 바꾸면 닫을 때 병합하고 undo와 redo가 그 모양을 되돌린다.
TEST(TerrainEditorPatch_EditsFollow) {
    PatchWatchScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle patch = scene.Add(PatchPlan{});
    REQUIRE(!patch.IsNull());
    scene.merge.Tick();
    const PatchShape placed = scene.Shape();
    CHECK(!(placed == scene.base));
    editor::TransactionHistory& history = scene.editor.History();

    struct Change {
        const char* name;
        double number;
        bool isFloat;
    };

    const double far = (OpsQuads + 20.0) * scene.patches.frame.scale.x;
    const Change changes[] = {{"radius", 1.0, true},
                              {"priority", 5.0, false},
                              {"relativeTransform.translation.x", far, false}};
    for (const Change& change : changes) {
        {
            TransactionScope scope(history, "Edit Patch");
            REQUIRE(scene.SetNumber(patch, change.name, change.number, change.isFloat));
        }

        const PatchShape edited = scene.Shape();
        // 하나뿐인 패치의 우선순위는 모양을 바꾸지 않는다.
        CHECK((edited == placed) == (StringView(change.name) == StringView("priority")));
        REQUIRE(history.Undo());
        CHECK(scene.Shape() == placed);
        REQUIRE(history.Redo());
        CHECK(scene.Shape() == edited);
        REQUIRE(history.Undo());
    }

    CHECK(scene.editor.EditorWarnings() == 0);
    CHECK(scene.editor.EditorErrors() == 0);
}

// 패치 Actor를 지우면 원래 땅이 되고, 되돌리면 다시 나온다.
TEST(TerrainEditorPatch_DeleteAndUndo) {
    PatchWatchScene scene;
    REQUIRE(scene.ready);
    PatchPlan hole;
    hole.visibility = true;
    hole.center = Vec2d(40.0, 40.0);
    const ObjectHandle patch = scene.Add(hole);
    REQUIRE(!patch.IsNull());
    scene.merge.Tick();
    const PatchShape placed = scene.Shape();
    CHECK(!(placed == scene.base));
    World& world = scene.editor.GetWorld();
    {
        TransactionScope scope(scene.editor.History(), "Delete Patch");
        TerrainEditorChangeSink sink{scene.editor.History(), world};
        REQUIRE(sink.BeginOperation());
        REQUIRE(sink.DestroyActor(world, world.GetOwningActor(patch)));
        sink.EndOperation();
    }

    CHECK(scene.Shape() == scene.base);
    REQUIRE(scene.editor.History().Undo());
    CHECK(scene.Shape() == placed);
    REQUIRE(scene.editor.History().Redo());
    CHECK(scene.Shape() == scene.base);
    CHECK(scene.editor.EditorWarnings() == 0);
}

// 패치는 world에 있으므로 지형을 옮기면 땅의 다른 자리를 바꾼다.
TEST(TerrainEditorPatch_MovingTheTerrain) {
    PatchWatchScene scene;
    REQUIRE(scene.ready);
    REQUIRE(!scene.Add(PatchPlan{}).IsNull());
    scene.merge.Tick();
    const PatchShape placed = scene.Shape();
    {
        TransactionScope scope(scene.editor.History(), "Move Terrain");
        REQUIRE(GroupSetRoot(scene.editor.GetWorld(), OpsTerrainGuid(),
                             "relativeTransform.translation.y",
                             10.0 * scene.patches.frame.scale.y));
    }

    CHECK(!(scene.Shape() == placed));
    REQUIRE(scene.editor.History().Undo());
    CHECK(scene.Shape() == placed);
}

// 끄는 동안에는 설정이 켜졌을 때만 병합하고, 놓으면 한 번 맞춘다.
TEST(TerrainEditorPatch_DragFollowsTheSetting) {
    for (const bool mergesDuringDrag : {false, true}) {
        DragSettings settings(mergesDuringDrag);
        REQUIRE(settings.ready);
        PatchWatchScene scene(settings.Context());
        REQUIRE(scene.ready);
        const ObjectHandle patch = scene.Add(PatchPlan{});
        REQUIRE(!patch.IsNull());
        scene.merge.Tick();
        const PatchShape placed = scene.Shape();
        World& world = scene.editor.GetWorld();
        auto lease = world.Objects().Types().Acquire(ObjectTypeIdOf<SceneComponent>());
        PropertyPathBuffer path;
        REQUIRE(lease);
        REQUIRE(ParsePropertyPath(lease.Value(), StringView("relativeTransform"), path));
        const ObjectHandle targets[] = {patch};
        const EditItem items[] = {{path.View(), EditChangeKind::Interactive}};
        const auto write = [](void* user, ObjectHandle object, uint32) noexcept {
            auto written = static_cast<World*>(user)->With<SceneComponent>(
                object, [](SceneComponent& component) noexcept {
                    Transform moved = component.RelativeTransform();
                    moved.translation.y += 500.0;
                    return component.SetRelativeTransform(moved);
                });
            return written ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                           : EditWrite{EditWriteState::NotWritten, false, written.Error()};
        };
        {
            TransactionScope scope(scene.editor.History(), "Drag Patch");
            auto drag = InteractiveEdit::Begin(world.Objects(), world.Access(),
                                               {targets, items, EditOrigin::User});
            REQUIRE(drag);
            REQUIRE(drag.Value().Update(write, &world));
            scene.merge.Tick();
            PatchShape dragged;
            scene.patches.Read(dragged.heights, dragged.holes);
            CHECK(!(dragged == placed) == mergesDuringDrag);
            REQUIRE(drag.Value().Commit(write, &world));
        }

        CHECK(!(scene.Shape() == placed));
        REQUIRE(scene.editor.History().Undo());
        CHECK(scene.Shape() == placed);
    }
}

} // namespace rocks::test::terrain_editor::patch_watch_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
