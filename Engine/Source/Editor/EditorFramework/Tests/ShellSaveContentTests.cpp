#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Shell/ShellAssetEditing.h"
#include "../Private/Shell/ShellSaveContent.h"

#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <TestSupport/Test.h>
#include <UiFramework/Text/TextShaper.h>

// Save Content 물음 시험이다(Docs/Design/RocksStrata/33-AssetKinds.ko.md 33.10절 10 ST8d2c): dirty
// 패키지 행(이름·색인 경로), 고른 것만 저장, 닫힌 패키지 저장은 그 id와 오류를 돌려주고 앞 저장은
// 남긴다. 대화상자 흐름은 RocksStrata self-test가 본다.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_save_content_tests_file {

using namespace rocks;
using namespace rocks::editor_session_test;
using editor::EditorLevelSession;
using editor::EditorLevelSessionConfig;
using editor::SaveContentFailure;
using editor::SaveContentRow;
using editor::ShellAssetEditing;
using editor::ShellSaveContent;

namespace {

constexpr uint64 FirstSaveContentId = 3290;
constexpr uint64 SecondSaveContentId = 3291;
constexpr StringView FirstSaveContentPath = "/Game/SaveContent/First";
constexpr StringView SecondSaveContentPath = "/Game/SaveContent/Second";

const SaveContentRow* FindSaveContentRow(const Array<SaveContentRow>& rows, uint64 id) noexcept {
    for (const SaveContentRow& row : rows) {
        if (row.id == FixedId(id)) {
            return &row;
        }
    }

    return nullptr;
}

} // namespace

TEST(ShellSaveContent_CollectsAndSavesSelected) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "shell-save-content-project", "shell-save-content-engine");
    REQUIRE(scene.Prepare(env, nullptr) && scene.Open(env));
    REQUIRE(scene.CreateSaved(FirstSaveContentPath, FirstSaveContentId));
    REQUIRE(scene.CreateSaved(SecondSaveContentPath, SecondSaveContentId));
    EditorPackageSet& set = scene.session.Packages();

    EditorLevelSessionConfig levelConfig;
    levelConfig.assets = &scene.session;
    levelConfig.types = &env.types;
    EditorLevelSession levels(env.allocator, levelConfig);
    ShellAssetEditing editing(env.allocator, scene.session, levels);
    REQUIRE(editing.Start());
    ShellSaveContent content(env.allocator, editing, SharedPtr<ui::TextShaper>());

    // 깨끗하면 행이 없다.
    Array<SaveContentRow> rows(env.allocator);
    CHECK(!content.HasDirty());
    REQUIRE(content.CollectRows(rows));
    CHECK(rows.IsEmpty());

    // dirty 둘은 행 둘이다(이름과 색인 경로).
    REQUIRE(set.MarkDirty(FixedId(FirstSaveContentId)));
    REQUIRE(set.MarkDirty(FixedId(SecondSaveContentId)));
    CHECK(content.HasDirty());
    REQUIRE(content.CollectRows(rows));
    REQUIRE(rows.Size() == 2);
    const SaveContentRow* first = FindSaveContentRow(rows, FirstSaveContentId);
    REQUIRE(first != nullptr);
    CHECK(first->name.View() == "First" && first->path.View() == FirstSaveContentPath);

    // 고른 것만 저장한다.
    const AssetId chosen[] = {FixedId(FirstSaveContentId)};
    SaveContentFailure failure;
    REQUIRE(content.SaveSelected(chosen, &failure));
    CHECK(!set.Find(FixedId(FirstSaveContentId))->dirty);
    CHECK(set.Find(FixedId(SecondSaveContentId))->dirty);
    rows.Clear();
    REQUIRE(content.CollectRows(rows));
    CHECK(rows.Size() == 1 && FindSaveContentRow(rows, SecondSaveContentId) != nullptr);

    // 닫힌 패키지 저장은 첫 실패에서 멈추고 그 id를 돌려준다. 앞에서 저장한 것은 저장된 채다.
    REQUIRE(set.MarkDirty(FixedId(FirstSaveContentId)));
    REQUIRE(set.Close(FixedId(SecondSaveContentId)));
    const AssetId both[] = {FixedId(FirstSaveContentId), FixedId(SecondSaveContentId)};
    auto saved = content.SaveSelected(both, &failure);
    CHECK(!saved && failure.id == FixedId(SecondSaveContentId) && failure.error == saved.Error());
    CHECK(!set.Find(FixedId(FirstSaveContentId))->dirty);
}

} // namespace shell_save_content_tests_file

#endif
