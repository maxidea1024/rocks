// 편집 World마다의 식생 편집 상태 시험이다(Docs/Design/Foliage 11.4절, 11.14절 FL3a3).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/FoliageEditorWorldService.h"

#include <Core/Error.h>
#include <EditorBackend/Tests/EditorLevelSessionTestSupport.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <TestSupport/Test.h>
#include <World/World.h>

namespace rocks::test::foliage_editor_world_service_tests_file {

using asset_test::AssetEnv;
using asset_test::FixedId;
using namespace editor_level_session_test;

// 레벨을 열면 상태가 생기고, 닫거나 토큰을 놓으면 없어진다. 단계가 쥔 고른 것은 그 뒤에도 산다.
TEST(FoliageEditor_ServiceFollowsTheLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    editor::EditorWorldServices services(env.allocator);
    FoliageEditorWorldService service;
    auto token = service.Register(services, {});
    REQUIRE(token);
    LevelScene scene(env);
    REQUIRE(scene.Start(env, nullptr, nullptr, {}, {}, nullptr, &services));
    editor::EditorLevelSession& levels = *scene.levels;

    REQUIRE(levels.Open(FixedId(MainLevelId)));
    const FoliageEditorWorld* opened = service.Find(*levels.GetWorld());
    REQUIRE(opened != nullptr && opened->selection);
    CHECK(opened->world == levels.GetWorld());
    CHECK(opened->history == &levels.Document()->History());
    CHECK(opened->selection->current.IsEmpty() && opened->selection->revision == 0);
    CHECK(service.Open(*levels.GetWorld(), levels.Document()->History()).Error() ==
          ErrorCode::InvalidArgument);

    const SharedPtr<FoliageSelectionState> held = opened->selection;
    held->revision = 5;
    REQUIRE(levels.Open(FixedId(OtherLevelId)));
    const FoliageEditorWorld* other = service.Find(*levels.GetWorld());
    REQUIRE(other != nullptr);
    CHECK(other->selection->revision == 0 && held->revision == 5);

    token.Value().Reset();
    CHECK(service.Find(*levels.GetWorld()) == nullptr && services.Count() == 0);

    // 열린 레벨이 있을 때 등록하면 그 자리에서 붙는다.
    auto late = service.Register(services, {});
    REQUIRE(late);
    CHECK(service.Find(*levels.GetWorld()) != nullptr);
    REQUIRE(levels.Close());
    late.Value().Reset();
}

} // namespace rocks::test::foliage_editor_world_service_tests_file
#endif
