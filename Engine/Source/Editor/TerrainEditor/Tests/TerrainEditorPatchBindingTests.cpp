// 에디터에서 새 지형 패치 붙이기의 시험이다(Docs/Design/Terrain 15.7절, 15.8절 — 에디터 데이터
// 빌드): 놓기가 붙이기와 layer까지 undo 하나인지, 문제 알림, 모두 고치기, 빠진 패치
// 기록 지우기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Terrain/Edit/TerrainAppliedPatch.h>
#include <Terrain/Patches/TerrainPatchComponent.generated.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainEditor/TerrainEditorPatchBindings.h>
#include <TerrainTools/Patch/TerrainPatchBinding.h>
#include <TestSupport/Test.h>

#include "../../../Developer/TerrainTools/Tests/TerrainPatchTestSupport.h"
#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::patch_binding_tests_file {

using editor::TransactionScope;

namespace {

// 처리기를 단 지형이다. 패치 layer는 아직 없다.
struct PatchBindingScene {
    PatchBindingScene() noexcept
        : editor(OpsLayerCount, false, true),
          merge(editor.GetWorld(), editor.History(), paint, TerrainTestCollision(),
                TerrainTestSplineModulation(), TerrainTestSplineMeshes()) {
        if (!editor.ready) {
            return;
        }

        {
            auto unrecorded = editor.History().BeginUnrecorded();
            if (!unrecorded) {
                return;
            }

            terrain_edit_layer_ops::PatchPlacer(editor.scene)
                .Process(TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
        }

        Heights(base);
        ready = merge.Attach().IsOk();
    }

    ~PatchBindingScene() {
        merge.Detach();
    }

    // Actor와 그 원 패치를 열린 Transaction에 만든다.
    ObjectHandle Create() noexcept {
        World& world = editor.GetWorld();
        auto actor = rocks::editor::SpawnActorRecorded<Actor>(editor.History(), world);
        CHECK(actor);
        if (!actor) {
            return {};
        }

        auto patch = rocks::editor::AddComponentRecorded<TerrainCircleHeightPatch>(
            editor.History(), world, actor.Value());
        CHECK(patch);
        return patch ? patch.Value() : ObjectHandle{};
    }

    // 두 칸의 병합된 높이다.
    void Heights(Array<uint16>& out) noexcept {
        REQUIRE(out.TryResize(terrain_edit_layer_ops::PatchBothCount));
        TerrainDiscardChangeSink sink;
        auto edit = TerrainWorldEdit::Open(editor.GetWorld(), OpsTerrainGuid(), sink);
        REQUIRE(edit);
        REQUIRE(
            edit.Value().Data().ReadMergedHeights(terrain_edit_layer_ops::PatchBoth, out.View()));
    }

    usize LayerCount() noexcept {
        Array<Guid> order(TerrainAllocator());
        editor.scene.Order(order);
        return order.Size();
    }

    EditorScene editor;
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge;
    Array<uint16> base{TerrainAllocator()};
    bool ready = false;
};

} // namespace

// 패치를 놓으면 같은 Transaction에서 layer를 만들고 붙고 병합한다. undo 하나가 모두 되돌린다.
TEST(TerrainEditorPatchBinding_PlacesInOneTransaction) {
    PatchBindingScene scene;
    REQUIRE(scene.ready);
    editor::TransactionHistory& history = scene.editor.History();
    const usize undoCount = history.UndoCount();
    ObjectHandle patch{};
    {
        TransactionScope scope(history, "Add Patch");
        patch = scene.Create();
        REQUIRE(!patch.IsNull());
        CHECK(scene.LayerCount() == OpsLayerCount);
    }

    REQUIRE(history.UndoCount() == undoCount + 1);
    CHECK(scene.LayerCount() == OpsLayerCount + 1);
    World& world = scene.editor.GetWorld();
    auto problem = TerrainPatchBinding::Check(world, patch);
    CHECK(problem && problem.Value() == TerrainPatchProblem::None);
    CHECK(world.With<TerrainPatchComponent>(patch, [](TerrainPatchComponent& value) noexcept {
        CHECK(value.IsPlaced());
        CHECK(value.Priority() == TerrainPatchComponent::DefaultPriority + 1.0);
    }));
    Array<uint16> placed(TerrainAllocator());
    scene.Heights(placed);
    CHECK(!OpsSameHeights(placed, scene.base));
    CHECK(!scene.editor.scene.HasMerge());

    Array<uint16> heights(TerrainAllocator());
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(scene.LayerCount() == OpsLayerCount);
        scene.Heights(heights);
        CHECK(OpsSameHeights(heights, scene.base));
        REQUIRE(history.Redo());
        CHECK(scene.LayerCount() == OpsLayerCount + 1);
        scene.Heights(heights);
        CHECK(OpsSameHeights(heights, placed));
    }

    // 다시 놓은 패치는 있는 layer를 쓴다. 다른 편집은 이미 놓은 패치를 건드리지 않는다.
    ObjectHandle second{};
    {
        TransactionScope scope(history, "Add Patch");
        second = scene.Create();
        REQUIRE(!second.IsNull());
    }

    CHECK(scene.LayerCount() == OpsLayerCount + 1);
    for (const ObjectHandle one : {patch, second}) {
        const double wanted = TerrainPatchComponent::DefaultPriority + (one == patch ? 1.0 : 2.0);
        CHECK(world.With<TerrainPatchComponent>(one, [&](TerrainPatchComponent& value) noexcept {
            CHECK(value.Priority() == wanted);
        }));
    }

    CHECK(scene.merge.PatchBindings().ProblemCount() == 0);
    CHECK(scene.editor.EditorWarnings() == 0 && scene.editor.EditorErrors() == 0);
}

// 기록 없이 만든 패치는 붙지 않는다. 문제를 한 번 알리고, 고치기가 undo 하나로 모두 붙인다.
TEST(TerrainEditorPatchBinding_ReportsAndFixes) {
    PatchBindingScene scene;
    REQUIRE(scene.ready);
    World& world = scene.editor.GetWorld();
    editor::TransactionHistory& history = scene.editor.History();
    ObjectHandle patches[2];
    {
        auto unrecorded = history.BeginUnrecorded();
        REQUIRE(unrecorded);
        for (ObjectHandle& patch : patches) {
            auto actor = world.SpawnActor<Actor>();
            REQUIRE(actor);
            auto added = world.AddComponent<TerrainCircleHeightPatch>(actor.Value());
            REQUIRE(added);
            patch = added.Value();
        }
    }

    TerrainEditorPatchBindings& bindings = scene.merge.PatchBindings();
    CHECK(bindings.ProblemCount() == 2);
    const uint32 warnings = scene.editor.EditorWarnings();
    bindings.ReportProblems();
    CHECK(scene.editor.EditorWarnings() == warnings + 2);
    bindings.ReportProblems();
    CHECK(scene.editor.EditorWarnings() == warnings + 2);

    const usize undoCount = history.UndoCount();
    {
        TransactionScope scope(history, "Other Edit");
        auto refused = bindings.FixAll();
        CHECK(!refused && refused.Error() == ErrorCode::Busy);
    }

    auto fixed = bindings.FixAll();
    REQUIRE(fixed);
    CHECK(fixed.Value().fixed == 2 && fixed.Value().failed == 0);
    CHECK(history.UndoCount() == undoCount + 1);
    CHECK(bindings.ProblemCount() == 0);
    CHECK(scene.LayerCount() == OpsLayerCount + 1);
    REQUIRE(history.Undo());
    CHECK(bindings.ProblemCount() == 2);
    CHECK(scene.LayerCount() == OpsLayerCount);
    REQUIRE(history.Redo());
    CHECK(bindings.ProblemCount() == 0);

    // 고친 뒤에 다시 생긴 문제는 다시 알린다.
    bindings.ReportProblems();
    REQUIRE(history.Undo());
    bindings.ReportProblems();
    CHECK(scene.editor.EditorWarnings() == warnings + 4);

    // 고칠 것이 없으면 기록도 없다.
    REQUIRE(history.Redo());
    fixed = bindings.FixAll();
    CHECK(fixed && fixed.Value().fixed == 0);
    CHECK(history.UndoCount() == undoCount + 1);
    CHECK(scene.editor.EditorErrors() == 0);
}

// 빠진 패치의 기록을 모두 지운다. undo 기록은 남지 않는다.
TEST(TerrainEditorPatchBinding_ForgetsMissing) {
    PatchBindingScene scene;
    REQUIRE(scene.ready);
    World& world = scene.editor.GetWorld();
    CHECK(world.With<TerrainComponent>(
        scene.editor.scene.component, [](TerrainComponent& value) noexcept {
            TerrainAppliedPatch missing;
            missing.key = Guid{81, 1};
            missing.layer = Guid{82, 1};
            missing.level = AssetId{Guid{83, 1}};
            missing.missing = true;
            CHECK(value.EditData()->merged.patches.TryPushBack(missing));
        }));
    const usize undoCount = scene.editor.History().UndoCount();
    auto forgotten = scene.merge.PatchBindings().ForgetMissing();
    REQUIRE(forgotten);
    CHECK(forgotten.Value() == 1);
    CHECK(scene.editor.History().UndoCount() == undoCount);
    CHECK(world.With<TerrainComponent>(scene.editor.scene.component,
                                       [](TerrainComponent& value) noexcept {
                                           CHECK(value.EditData()->merged.patches.IsEmpty());
                                       }));
}

} // namespace rocks::test::terrain_editor::patch_binding_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
