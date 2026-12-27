// 지형 패치의 다른 필드와 배치를 바꾸는 시험이다(Docs/Design/Terrain 15.7절 — 에디터 데이터 빌드):
// 끄기와 layer 바꾸기, 부모 Actor 옮기기, 끄는 동안 놓은 패치, 이미 병합된 지형 다시 보기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <TerrainEditor/TerrainEditorPatchWatch.h>
#include <TerrainTools/Patch/TerrainPatchBinding.h>
#include <TestSupport/Test.h>

#include "TerrainEditorPatchWatchTestSupport.h"

namespace rocks::test::terrain_editor_patch::patch_edit_tests_file {

using editor::TransactionHistory;
using editor::TransactionScope;

// 끄면 원래 땅이고, 다른 패치 layer로 옮기면 그 layer의 alpha로 섞인다. 모두 undo와 redo가
// 따라온다.
TEST(TerrainEditorPatch_EnabledAndLayerFollow) {
    PatchWatchScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle patch = scene.Add(PatchPlan{});
    REQUIRE(!patch.IsNull());
    Guid second;
    {
        auto unrecorded = scene.editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        second = scene.patches.CreateLayer();
        REQUIRE(second != Guid{});
        CHECK(scene.editor.GetWorld().With<TerrainEditLayer>(
            OpsFindLayer(scene.editor.GetWorld(), scene.editor.scene.owner, second),
            [](TerrainEditLayer& layer) noexcept { layer.heightAlpha = 0.5f; }));
    }

    scene.merge.Tick();
    const PatchShape placed = scene.Shape();
    CHECK(!(placed == scene.base));

    SystemAllocator allocator;
    FieldValue off(allocator);
    off.kind = ValueKind::Bool;
    off.boolean = false;
    FieldValue layer(allocator);
    layer.kind = ValueKind::Guid;
    layer.guid = second;
    struct Change {
        const char* name;
        const FieldValue& value;
    };

    TransactionHistory& history = scene.editor.History();
    for (const Change& change : {Change{"patchEnabled", off}, Change{"editLayer", layer}}) {
        {
            TransactionScope scope(history, "Edit Patch");
            REQUIRE(terrain_group::GroupEditField(scene.editor.GetWorld(),
                                                  ObjectTypeIdOf<TerrainCircleHeightPatch>(), patch,
                                                  change.name, change.value));
        }

        const PatchShape edited = scene.Shape();
        CHECK(!(edited == placed));
        CHECK((edited == scene.base) == (StringView(change.name) == StringView("patchEnabled")));
        REQUIRE(history.Undo());
        CHECK(scene.Shape() == placed);
        REQUIRE(history.Redo());
        CHECK(scene.Shape() == edited);
        REQUIRE(history.Undo());
    }

    CHECK(scene.editor.EditorWarnings() == 0 && scene.editor.EditorErrors() == 0);
}

// 패치 Actor를 붙인 부모 Actor를 옮기면 땅도 따라간다. undo가 되돌린다.
TEST(TerrainEditorPatch_FollowsItsParentActor) {
    PatchWatchScene scene;
    REQUIRE(scene.ready);
    World& world = scene.editor.GetWorld();
    const ObjectHandle patch = scene.Add(PatchPlan{});
    REQUIRE(!patch.IsNull());
    ObjectHandle parent{};
    {
        auto unrecorded = scene.editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        auto actor = world.SpawnActor<Actor>();
        REQUIRE(actor);
        auto root = world.AddComponent<SceneComponent>(actor.Value());
        REQUIRE(root);
        parent = root.Value();
        CHECK(world.With<SceneComponent>(
            patch, [&](SceneComponent& component) noexcept { CHECK(component.AttachTo(parent)); }));
    }

    scene.merge.Tick();
    const PatchShape placed = scene.Shape();
    CHECK(!(placed == scene.base));
    SystemAllocator allocator;
    FieldValue value(allocator);
    value.kind = ValueKind::Float64;
    value.float64 = 15.0 * scene.patches.frame.scale.y;
    {
        TransactionScope scope(scene.editor.History(), "Move Parent");
        REQUIRE(terrain_group::GroupEditField(world, ObjectTypeIdOf<SceneComponent>(), parent,
                                              "relativeTransform.translation.y", value));
    }

    const PatchShape moved = scene.Shape();
    CHECK(!(moved == placed) && !(moved == scene.base));
    REQUIRE(scene.editor.History().Undo());
    CHECK(scene.Shape() == placed);
    REQUIRE(scene.editor.History().Redo());
    CHECK(scene.Shape() == moved);
}

// 놓은 패치의 Transaction에서 다른 객체를 끌고(Interactive 편집) 있어도, 패치는 그 Transaction이
// 닫힐 때 붙고 병합된다.
TEST(TerrainEditorPatch_PlacedBeforeDrag) {
    PatchWatchScene scene;
    REQUIRE(scene.ready);
    World& world = scene.editor.GetWorld();
    ObjectHandle dragged{};
    {
        auto unrecorded = scene.editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        auto actor = world.SpawnActor<Actor>();
        REQUIRE(actor);
        auto root = world.AddComponent<SceneComponent>(actor.Value());
        REQUIRE(root);
        dragged = root.Value();
    }

    auto lease = world.Objects().Types().Acquire(ObjectTypeIdOf<SceneComponent>());
    PropertyPathBuffer path;
    REQUIRE(lease);
    REQUIRE(ParsePropertyPath(lease.Value(), StringView("relativeTransform"), path));
    const ObjectHandle targets[] = {dragged};
    const EditItem items[] = {{path.View(), EditChangeKind::Interactive}};
    const auto write = [](void* user, ObjectHandle object, uint32) noexcept {
        auto written = static_cast<World*>(user)->With<SceneComponent>(
            object, [](SceneComponent& component) noexcept {
                Transform moved = component.RelativeTransform();
                moved.translation.x += 100.0;
                return component.SetRelativeTransform(moved);
            });
        return written ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                       : EditWrite{EditWriteState::NotWritten, false, written.Error()};
    };
    ObjectHandle patch{};
    {
        // 끄는 동안에는 Actor를 놓을 수 없으므로 같은 Transaction에서 먼저 놓는다.
        TransactionScope scope(scene.editor.History(), "Drag And Place");
        auto actor = editor::SpawnActorRecorded<Actor>(scene.editor.History(), world);
        REQUIRE(actor);
        auto added = editor::AddComponentRecorded<TerrainCircleHeightPatch>(scene.editor.History(),
                                                                            world, actor.Value());
        REQUIRE(added);
        patch = added.Value();
        auto drag = InteractiveEdit::Begin(world.Objects(), world.Access(),
                                           {targets, items, EditOrigin::User});
        REQUIRE(drag);
        REQUIRE(drag.Value().Update(write, &world));
        scene.merge.Tick();
        REQUIRE(drag.Value().Commit(write, &world));
    }

    auto problem = TerrainPatchBinding::Check(world, patch);
    CHECK(problem && problem.Value() == TerrainPatchProblem::None);
    const PatchShape placed = scene.Shape();
    CHECK(!(placed == scene.base));
    REQUIRE(scene.editor.History().Undo());
    CHECK(scene.Shape() == scene.base);
    CHECK(scene.editor.EditorErrors() == 0);
}

// 이미 병합된 지형을 처음 보는 감시(레벨을 다시 연 것과 같다)는 아무것도 예약하지 않는다.
TEST(TerrainEditorPatch_ReopenRequestsNothing) {
    PatchWatchScene scene;
    REQUIRE(scene.ready);
    PatchPlan hole;
    hole.visibility = true;
    hole.center = Vec2d(OpsQuads + 5.0, 40.0);
    REQUIRE(!scene.Add(PatchPlan{}).IsNull());
    REQUIRE(!scene.Add(hole).IsNull());
    scene.merge.Tick();
    CHECK(!(scene.Shape() == scene.base));
    scene.merge.Detach();
    TerrainEditorPatchWatch watch(scene.editor.GetWorld());
    CHECK(!watch.Check());
    CHECK(!scene.editor.scene.HasMerge());
}

} // namespace rocks::test::terrain_editor_patch::patch_edit_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
