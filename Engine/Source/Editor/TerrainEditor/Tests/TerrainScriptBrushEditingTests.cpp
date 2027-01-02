// 스크립트 brush를 바꾸는 명령의 시험이다(Docs/Design/Terrain 18.10절 — 에디터 데이터 빌드): undo와
// 거절, 붙지 않은 brush의 목록.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Terrain/EditLayers/TerrainSplineLayer.generated.h>
#include <TestSupport/Test.h>

#include "../../EditorBackend/Tests/PlacedPrefabTestSupport.h"
#include "../Private/EditLayers/TerrainEditLayerEditing.h"
#include "../Private/ScriptBrush/TerrainScriptBrushChoice.h"
#include "TerrainScriptBrushTestSupport.h"

namespace rocks::test::terrain_editor::script_brush_editing_tests_file {

using namespace script_brush_support;

namespace {

constexpr StringView BrushLockedText =
    "This layer is locked. Unlock it to add, move or remove its script brushes.";

} // namespace

// 바뀌는 명령만 undo 하나를 남긴다.
TEST(TerrainScriptBrushEditing_UndoSteps) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    ScriptBrushScene scene(env);
    REQUIRE(scene.StartBrushes(env, types));
    const ObjectHandle first = scene.Place();
    const ObjectHandle second = scene.Place();
    TerrainScriptBrushEditing& brushes = scene.Brushes();
    usize undo = scene.Undos();
    CHECK(brushes.SetVisible(first, false) && scene.Undos() == ++undo);
    CHECK(brushes.SetAffects(first, TerrainBrushTarget::Weight, true) && scene.Undos() == ++undo);
    CHECK(brushes.ShowOnly(first) && scene.Undos() == ++undo);
    CHECK(scene.Entry(first).isVisible && !scene.Entry(second).isVisible);
    REQUIRE(scene.Level().Undo());
    --undo;
    CHECK(!scene.Entry(first).isVisible && scene.Entry(second).isVisible);
    CHECK(!brushes.Reorder(first, 0) && scene.Undos() == undo);
    CHECK(brushes.Reorder(second, 0) && scene.Undos() == ++undo);
    const ObjectHandle swapped[] = {second, first};
    CHECK(scene.Lists(swapped));
    CHECK(brushes.Remove(second) && scene.Undos() == ++undo);
    CHECK((scene.Lists({&first, 1}) && scene.IsAlive(second)));
    REQUIRE(scene.Level().Undo());
    CHECK(scene.Lists(swapped));
    CHECK(!brushes.Notice() && scene.HasNoLogs());
}

// 사본은 layer의 끝에 붙고 그것만 선택된다. undo 하나다.
TEST(TerrainScriptBrushEditing_Duplicates) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    ScriptBrushScene scene(env);
    REQUIRE(scene.StartBrushes(env, types));
    const ObjectHandle first = scene.Place();
    const ObjectHandle second = scene.Place();
    TerrainScriptBrushEditing& brushes = scene.Brushes();
    REQUIRE(brushes.SetAffects(first, TerrainBrushTarget::Weight, true));
    const usize undo = scene.Undos();
    const ObjectHandle copy = brushes.Duplicate(first);
    REQUIRE(!copy.IsNull());
    const ObjectHandle three[] = {first, second, copy};
    CHECK(scene.Lists(three) && scene.SelectsOnly(copy) && scene.Undos() == undo + 1);
    CHECK(scene.Entry(copy).affectsWeights && scene.Entry(copy).isVisible);
    CHECK(scene.LayerOf(copy) == scene.LayerOf(first));
    REQUIRE(scene.Level().Undo());
    const ObjectHandle two[] = {first, second};
    CHECK(scene.Lists(two) && !scene.IsAlive(copy));
    REQUIRE(scene.Level().Redo());
    CHECK(scene.Lists(three));

    // 붙지 않은 brush의 사본은 붙지 않는다.
    const ObjectHandle loose = scene.AddLoose("Crater");
    const ObjectHandle looseCopy = brushes.Duplicate(loose);
    REQUIRE(!looseCopy.IsNull());
    CHECK((scene.LayerOf(looseCopy) == Guid{} && scene.Lists(three)));
    CHECK(!brushes.Notice() && scene.HasNoLogs());
}

// 놓은 prefab 인스턴스의 brush는 복제하지 않는다. 복제하면 인스턴스가 통째로 하나 더 생긴다.
TEST(TerrainScriptBrushEditing_KeepsPrefabInstances) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    ScriptBrushScene scene(env);
    REQUIRE(scene.StartBrushes(env, types));
    const ObjectHandle brush = scene.Place();
    TerrainScriptBrushEditing& brushes = scene.Brushes();
    placed_prefab_test::PlacedPrefabMark mark(scene.GetWorld());
    REQUIRE(mark.Place(brush));
    const usize undo = scene.Undos();
    CHECK(brushes.Duplicate(brush).IsNull() && brushes.Notice());
    CHECK((scene.Lists({&brush, 1}) && scene.Undos() == undo));
    brushes.ForgetNotice();

    REQUIRE(mark.Release(brush));
    CHECK(!brushes.Duplicate(brush).IsNull() && scene.Undos() == undo + 1);
}

// 토글은 목록을 다시 읽기 전에도 지금 값을 뒤집는다. Show Only는 고른 layer가 바뀌어도 그 brush의
// layer에 듣는다.
TEST(TerrainScriptBrushEditing_UsesTheBrushNotTheList) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    ScriptBrushScene scene(env);
    REQUIRE(scene.StartBrushes(env, types));
    TerrainScriptBrushEditing& brushes = scene.Brushes();
    const Guid base = scene.Mode()->EditLayer();
    const ObjectHandle first = scene.Place();
    const ObjectHandle second = scene.Place();
    CHECK(brushes.ToggleVisible(first) && brushes.ToggleVisible(first));
    CHECK(brushes.ToggleAffects(first, TerrainBrushTarget::Weight));
    CHECK(scene.Entry(first).isVisible && scene.Entry(first).affectsWeights);
    CHECK(brushes.ToggleAffects(first, TerrainBrushTarget::Weight));
    CHECK(!scene.Entry(first).affectsWeights);

    (void)scene.AddLayer();
    const ObjectHandle upper = scene.Place();
    CHECK(brushes.ShowOnly(second));
    CHECK(scene.Entry(upper).isVisible);
    scene.Mode()->SetEditLayer(base);
    CHECK(!scene.Entry(first).isVisible && scene.Entry(second).isVisible);
    const usize undo = scene.Undos();
    const ObjectHandle loose = scene.AddLoose("Crater");
    CHECK(!brushes.ShowOnly(loose) && brushes.Notice() && scene.Undos() == undo);
}

// 하지 못한 까닭은 도구나 layer를 바꾸면 없어진다.
TEST(TerrainScriptBrushEditing_ForgetsNotice) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    ScriptBrushScene scene(env);
    REQUIRE(scene.StartBrushes(env, types));
    TerrainEditMode& mode = *scene.Mode();
    const Guid base = mode.EditLayer();
    const ObjectHandle brush = scene.Place();
    const Guid upper = scene.AddLayer();
    mode.SetEditLayer(base);
    REQUIRE(mode.EditLayers().SetLocked(base, true) && scene.Settle());
    CHECK(!scene.Brushes().Remove(brush) && scene.Refuses(BrushLockedText));
    mode.SetEditLayer(upper);
    CHECK(!scene.Brushes().Notice());
    CHECK(!scene.Brushes().Remove(brush) && scene.Refuses(BrushLockedText));
    REQUIRE(mode.SetTool(TerrainToolKind::Sculpt));
    CHECK(!scene.Brushes().Notice());
}

// 잠긴 layer에는 더하거나, 옮기거나, 뗄 수 없다. 보임과 종류는 바꿀 수 있다.
TEST(TerrainScriptBrushEditing_LockedLayer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    ScriptBrushScene scene(env);
    REQUIRE(scene.StartBrushes(env, types));
    TerrainEditMode& mode = *scene.Mode();
    TerrainScriptBrushEditing& brushes = scene.Brushes();
    const Guid base = mode.EditLayer();
    const ObjectHandle first = scene.Place();
    const ObjectHandle second = scene.Place();
    const ObjectHandle loose = scene.AddLoose("Crater");
    const Guid upper = scene.AddLayer();
    mode.SetEditLayer(base);
    REQUIRE(mode.EditLayers().SetLocked(base, true) && scene.Settle());
    const usize undo = scene.Undos();
    const auto refuses = [&](bool isDone) noexcept {
        const bool isRefused = !isDone && scene.Refuses(BrushLockedText) && scene.Undos() == undo;
        brushes.ForgetNotice();
        return isRefused;
    };
    CHECK(refuses(brushes.Reorder(second, 0)));
    CHECK(refuses(brushes.Remove(first)));
    CHECK(refuses(!brushes.Duplicate(first).IsNull()));
    CHECK(refuses(brushes.MoveToLayer(first, upper)));
    CHECK(refuses(brushes.Assign(loose, base)));
    CHECK(refuses(brushes.MoveToLayer(loose, base)));
    CHECK(refuses(
        !brushes.Place(ObjectTypeIdOf<TestTerrainBrush>(), ToolScene::CellPoint(IntVec2(1, 1)))
             .IsNull()));
    const ObjectHandle both[] = {first, second};
    CHECK(scene.Lists(both) && mode.EditLayer() == base);
    CHECK(brushes.SetVisible(first, false) &&
          brushes.SetAffects(first, TerrainBrushTarget::Visibility, true));

    // 받지 않는 종류의 까닭은 layer의 종류를 말한다.
    const Guid splines = mode.EditLayers().Create(ObjectTypeIdOf<TerrainSplineLayer>());
    REQUIRE((splines != Guid{}));
    CHECK(!brushes.MoveToLayer(loose, splines));
    CHECK(scene.Refuses("This layer's type (Splines) doesn't support script brushes."));
    CHECK((scene.LayerOf(loose) == Guid{} && scene.HasNoLogs()));
}

// 붙지 않은 brush와 layer가 사라진 brush를 준다. 숨긴 것도 든다. 붙은 것은 들지 않는다.
TEST(TerrainScriptBrushEditing_ReadsUnassigned) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    ScriptBrushScene scene(env);
    REQUIRE(scene.StartBrushes(env, types));
    TerrainEditMode& mode = *scene.Mode();
    Array<TerrainScriptBrushChoice> found(TerrainAllocator());
    const auto reads = [&](Span<const ObjectHandle> brushes) noexcept {
        CHECK(mode.ScriptBrushList().ReadUnassigned(found));
        bool isSame = found.Size() == brushes.Size();
        for (const ObjectHandle brush : brushes) {
            bool isFound = false;
            for (const TerrainScriptBrushChoice& choice : found) {
                isFound = isFound || choice.brush == brush;
            }

            isSame = isSame && isFound;
        }

        return isSame;
    };
    const ObjectHandle bound = scene.Place();
    CHECK((reads({})));
    const ObjectHandle loose = scene.AddLoose("Crater");
    REQUIRE((reads({&loose, 1})));
    CHECK(found[0].label.View() == StringView("Crater"));
    scene.Read(loose,
               [](TestTerrainBrush& value) noexcept { CHECK(value.SetBrushVisible(false)); });
    CHECK((reads({&loose, 1})));

    // layer를 지우면 그 brush의 붙음도 풀린다.
    (void)scene.AddLayer();
    const Guid base = scene.LayerOf(bound);
    REQUIRE(mode.EditLayers().Delete(base) && scene.Settle());
    const ObjectHandle both[] = {loose, bound};
    CHECK(reads(both));
    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK((reads({&loose, 1}) && scene.LayerOf(bound) == base));
}

} // namespace rocks::test::terrain_editor::script_brush_editing_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
