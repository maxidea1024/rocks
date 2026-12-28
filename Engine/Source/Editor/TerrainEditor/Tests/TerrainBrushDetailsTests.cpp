// 스크립트 brush의 Inspector 배치 시험이다(Docs/Design/Terrain 18.10.3절 — 에디터 데이터 빌드):
// edit layer의 후보와 Update 단추.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Text/String.h>
#include <Terrain/EditLayers/TerrainSplineLayer.generated.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/SearchableComboBox.h>

#include "../Private/EditLayers/TerrainEditLayerEditing.h"
#include "../Private/Panel/Details/TerrainEditLayerOptions.h"
#include "../Private/Panel/ScriptBrush/TerrainBrushDetails.h"
#include "TerrainDetailsTestSupport.h"
#include "TerrainMemoryBrushRenderer.h"
#include "TerrainScriptBrushTestSupport.h"

namespace rocks::test::terrain_editor::brush_details_tests_file {

using namespace script_brush_support;

namespace {

struct BrushDetailsScene : ScriptBrushSceneOf<details_support::DetailsSceneOf<LayerRowsScene>> {
    using ScriptBrushSceneOf::ScriptBrushSceneOf;

    ~BrushDetailsScene() {
        CloseInspector();
        details.Reset();
    }

    bool Open(AssetEnv& env, ScriptBrushTypes& types) noexcept {
        if (!StartBrushes(env, types)) {
            return false;
        }

        auto made =
            SharedPtr<TerrainBrushDetails>::TryMake(allocator, allocator, tools.setup.service);
        if (!made || !made.Value()->Register(layouts)) {
            return false;
        }

        details = made.Value();
        return OpenInspector() && Settle();
    }

    SharedPtr<TerrainBrushDetails> details;
};

} // namespace

// 후보는 brush를 받는 layer뿐이다.
TEST(TerrainBrushDetails_LayerChoices) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    BrushDetailsScene scene(env);
    REQUIRE(scene.Open(env, types));
    const ObjectHandle brush = scene.Place();
    (void)scene.AddLayer();
    REQUIRE((scene.Mode()->EditLayers().Create(ObjectTypeIdOf<TerrainSplineLayer>()) != Guid{}));

    TerrainEditLayerOptions choices(
        TerrainEditLayerOptions::ForScriptBrushes(),
        Delegate<World*()>::CreateLambda([&scene]() noexcept { return &scene.GetWorld(); }));
    REQUIRE(choices.targets.TryPushBack(brush));
    Array<String> options(TerrainAllocator());
    REQUIRE(choices.Read(options));
    REQUIRE(options.Size() == 2);
    String name(TerrainAllocator());
    REQUIRE(choices.Describe(options[0].View(), name));
    CHECK(name.View() == StringView("Layer"));
    REQUIRE(choices.Describe(options[1].View(), name));
    CHECK(name.View() == StringView("Layer1"));

    // Inspector의 칸에는 None이 더 있다. 차례와 놓임은 보이지 않는다.
    REQUIRE((scene.Inspect({&brush, 1})));
    const SharedPtr<ui::Element> cell = scene.ShownCell("editLayer");
    auto* const combo = Part<ui::SearchableComboBox>(cell);
    REQUIRE(combo != nullptr);
    CHECK(combo->OptionCount() == 3);
    CHECK(scene.FindShown("isBrushVisible") != 0 && scene.FindShown("affectHeight") != 0);
    CHECK(scene.FindShown("order") == 0 && scene.FindShown("isPlaced") == 0);
    CHECK(scene.HasNoLogs());
}

// 단추는 고른 brush가 있는 layer를 다시 그리고 undo를 남기지 않는다. 붙지 않은 brush는 지나친다.
TEST(TerrainBrushDetails_UpdateButton) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    BrushDetailsScene scene(env);
    REQUIRE(scene.Open(env, types));
    MemoryBrushRenderer renderer;
    scene.Merge().Brushes().SetRenderer(&renderer);
    const auto finish = [&]() noexcept {
        for (int32 frame = 0; frame < 64; ++frame) {
            renderer.Complete();
            scene.Merge().Tick();
            if (!scene.Merge().Brushes().IsBusy() && !scene.Merge().HasNewRequests()) {
                return;
            }
        }

        CHECK(false);
    };
    const ObjectHandle brushes[] = {scene.Place(), scene.AddLoose("Crater")};
    finish();
    const auto rendered = [&]() noexcept {
        uint32 count = 0;
        scene.Read(brushes[0], [&](TestTerrainBrush& value) noexcept { count = value.rendered; });
        return count;
    };
    const uint32 before = rendered();
    CHECK(before > 0);
    const usize undo = scene.Undos();
    REQUIRE(scene.Inspect(brushes) && scene.PressRow("UpdateTerrain"));
    finish();
    CHECK(rendered() > before && scene.Undos() == undo);
    CHECK(scene.HasNoLogs());
    scene.Merge().Brushes().SetRenderer(nullptr);
}

} // namespace rocks::test::terrain_editor::brush_details_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
