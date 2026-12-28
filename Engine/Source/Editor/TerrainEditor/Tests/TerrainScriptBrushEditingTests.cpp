// 스크립트 brush를 바꾸는 명령의 시험이다(Docs/Design/Terrain 18.10절 — 에디터 데이터 빌드): undo와
// 거절, 붙지 않은 brush의 목록.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Terrain/EditLayers/TerrainSplineLayer.generated.h>
#include <TestSupport/Test.h>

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
    CHECK(refuses(brushes.MoveToLayer(first, upper)));
    CHECK(refuses(brushes.Assign(loose)));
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
