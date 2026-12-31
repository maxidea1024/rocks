#include "EditorLevelSessionTestSupport.h"
#include "EditorNavigationTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/Transactions/TransactionHistory.h>

// 저장본보다 새로 지은 navmesh가 레벨을 dirty로 두는 시험이다(Docs/Design/Navigation 15.6절).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::editor_level_navigation_tests_file {

using namespace rocks::editor_level_session_test;
using editor::TransactionHistory;
using editor_navigation_test::RecordingNavigationCatalog;
using level_navigation_test::RecordingNavigation;

namespace {

constexpr uint64 EngineLevelId = 5712;
constexpr StringView EngineLevelPath = "/Engine/Maps/NavigationLevel";
constexpr uint8 NavigationBytes[] = {1, 2, 3};

} // namespace

// 실행 취소로 연 때까지 돌아가도 dirty가 풀리지 않는다.
TEST(EditorLevelNavigation_RebuiltNavmeshOutlivesUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE(scene.Start(env));
    EditorLevelSession& levels = *scene.levels;
    // 열린 레벨이 없으면 적을 것도 없다.
    CHECK(levels.NoteNavigationRebuilt());
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    TransactionHistory& history = levels.Document()->History();
    REQUIRE(!scene.Spawn().IsNull());
    REQUIRE(history.Undo());
    // 적지 않으면 연 때와 같다.
    REQUIRE(!levels.IsDirty());
    REQUIRE(history.Redo());

    CHECK(levels.NoteNavigationRebuilt());
    CHECK(levels.IsDirty());
    REQUIRE(history.Undo());
    CHECK(levels.IsDirty());
    REQUIRE(scene.SaveSettled());
    CHECK(!levels.IsDirty());
}

// 편집 기록이 바쁘면 적지 않고, 부른 쪽이 다시 한다.
TEST(EditorLevelNavigation_RebuiltNavmeshWaitsForTheHistory) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE(scene.Start(env));
    EditorLevelSession& levels = *scene.levels;
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    TransactionHistory& history = levels.Document()->History();
    const Result<uint64> dragging = history.Begin("Drag");
    REQUIRE(dragging);
    CHECK(!levels.NoteNavigationRebuilt());
    CHECK(!levels.IsDirty());
    REQUIRE(history.End(dragging.Value()));
    CHECK(levels.NoteNavigationRebuilt());
    CHECK(levels.IsDirty());
}

// 저장할 수 없는 레벨은 dirty로 두지 않는다.
TEST(EditorLevelNavigation_ReadOnlyLevelStaysClean) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE((scene.Start(env) && scene.MakeLevel(env, EngineLevelPath, EngineLevelId)));
    auto& set = scene.base.session.Packages();
    REQUIRE(set.Open(FixedId(EngineLevelId)));
    REQUIRE(editor::MarkReadOnlyContent(set, FixedId(EngineLevelId)));
    REQUIRE(scene.levels->Open(FixedId(EngineLevelId)));
    CHECK(scene.levels->NoteNavigationRebuilt());
    CHECK(!scene.levels->IsDirty());
}

// 세션은 마지막 저장이 낡은 navmesh를 적었는지 기억한다.
TEST(EditorLevelNavigation_RemembersAnOutdatedSave) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RecordingNavigationCatalog catalog(env.allocator);
    REQUIRE(catalog.ready);
    LevelScene scene(env);
    REQUIRE(scene.Start(env, &catalog.catalog));
    EditorLevelSession& levels = *scene.levels;
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    RecordingNavigation* navigation = catalog.In(*levels.GetWorld());
    REQUIRE(navigation != nullptr);
    REQUIRE(navigation->exportBytes.TryAppend(Span<const uint8>(NavigationBytes)));
    CHECK(!levels.IsNavigationSavedOutdated());

    navigation->status.pending = true;
    REQUIRE(!scene.Spawn().IsNull());
    REQUIRE(scene.SaveSettled());
    CHECK(levels.IsNavigationSavedOutdated());
    CHECK(levels.NoteNavigationRebuilt());
    CHECK(!levels.IsNavigationSavedOutdated());
    CHECK(levels.IsDirty());

    // 맞는 것을 저장하면 적을 것이 없다.
    REQUIRE(scene.SaveSettled());
    REQUIRE(levels.IsNavigationSavedOutdated());
    navigation->status.pending = false;
    REQUIRE(!scene.Spawn().IsNull());
    REQUIRE(scene.SaveSettled());
    CHECK(!levels.IsNavigationSavedOutdated());

    // 다른 레벨로 넘어가지 않는다.
    navigation->status.pending = true;
    REQUIRE(!scene.Spawn().IsNull());
    REQUIRE(scene.SaveSettled());
    REQUIRE(levels.IsNavigationSavedOutdated());
    REQUIRE(levels.Open(FixedId(OtherLevelId)));
    CHECK(!levels.IsNavigationSavedOutdated());
}

} // namespace rocks::editor_level_navigation_tests_file

#endif
