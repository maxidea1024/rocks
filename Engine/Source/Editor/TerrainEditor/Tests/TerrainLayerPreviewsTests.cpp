// 칠 layer 썸네일이 그릴 파생 머티리얼의 시험이다(Docs/Design/Terrain 8.10.5절 TND41): 레시피,
// 놓기, 모드가 끝날 때 남은 것.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Layers/TerrainLayerPreviews.h"

#include <Core/Error.h>
#include <TestSupport/Test.h>

#include "TerrainLayerPreviewTestSupport.h"

namespace rocks::test::terrain_layer_previews_tests_file {

using terrain_editor::layer_preview_support::PreviewRecipes;

namespace {

constexpr AssetId PreviewMaterial{Guid{0x7072657669657773ull, 1}};

} // namespace

TEST(TerrainLayerPreviews_HoldsUntilCleared) {
    PreviewRecipes recipes;
    TerrainLayerPreviews previews;
    auto grass = previews.Acquire(recipes, PreviewMaterial, "Grass");
    REQUIRE(grass && grass.Value());
    CHECK(recipes.value.View() == "grass" && recipes.source == PreviewMaterial);
    CHECK(recipes.live == 1);
    // 대소문자만 다른 이름은 같은 머티리얼이다.
    auto same = previews.Acquire(recipes, PreviewMaterial, "GRASS");
    REQUIRE(same && same.Value());
    CHECK(same.Value()->Id() == grass.Value()->Id() && recipes.live == 2);
    auto rock = previews.Acquire(recipes, PreviewMaterial, "Rock");
    REQUIRE(rock && rock.Value());
    CHECK(!(rock.Value()->Id() == grass.Value()->Id()) && recipes.live == 3);

    // 얻은 쪽이 놓으면 바로 놓인다.
    same.Value().Reset();
    CHECK(recipes.live == 2);
    // 모드가 끝나면 줄이 아직 쥔 것도 놓는다.
    previews.Clear();
    CHECK(recipes.live == 0);
    CHECK(!grass.Value()->IsValid() && !rock.Value()->IsValid());
    previews.Clear();
}

TEST(TerrainLayerPreviews_ReportsErrors) {
    PreviewRecipes recipes;
    TerrainLayerPreviews previews;
    CHECK(previews.Acquire(recipes, PreviewMaterial, "").Error() == ErrorCode::InvalidArgument);
    recipes.error = ErrorCode::WrongContext;
    CHECK(previews.Acquire(recipes, PreviewMaterial, "Grass").Error() == ErrorCode::WrongContext);
    CHECK(recipes.live == 0);
    recipes.error = ErrorCode::None;
    CHECK(previews.Acquire(recipes, PreviewMaterial, "Grass"));
    CHECK(recipes.live == 0);
}

} // namespace rocks::test::terrain_layer_previews_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
