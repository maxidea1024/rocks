#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Model/AssetBrowserModel.h"

#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <TestSupport/Test.h>

// Asset Browser 화면 모델 시험이다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md 22.7절 ST8a3):
// 디스크 임시 프로젝트 세션(EditorAssetSessionTestSupport의 장면)에서 모델을 만든다. 마운트 뿌리
// 순서(게임 위), 대소문자만 다른 같은 폴더가 한 폴더, 자식 정렬(비교 키 순), 고른 폴더 바로 아래
// 에셋, 목록 부품 키(0 아님·서로 다름·역조회), 모르는 번호 거부, revision 뒤 다시 만들기(고른
// 폴더와 목록 부품 키 유지), 고른 폴더가 사라지면 가장 가까운 남은 부모.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace asset_browser_model_tests_file {

using namespace rocks::editor_session_test;
using editor::AssetBrowserFolder;
using editor::AssetBrowserModel;
using editor::AssetBrowserNoFolder;
using editor::AssetDeleteMode;
using editor::AssetOperationReport;

namespace {

constexpr uint64 PropAId = 3300;
constexpr uint64 PropBId = 3301;
constexpr uint64 ZetaId = 3302;
constexpr uint64 AlphaId = 3303;
constexpr uint64 SubEId = 3304;
constexpr uint64 SubFId = 3305;

StringView PathOf(const AssetBrowserModel& model, uint32 folder) noexcept {
    const AssetBrowserFolder* found = model.Folder(folder);
    return found != nullptr ? found->path.View() : StringView();
}

StringView SelectedPath(const AssetBrowserModel& model) noexcept {
    return PathOf(model, model.SelectedFolder());
}

} // namespace

TEST(AssetBrowserModel_BuildsFolders) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "browser-model", "browser-model-engine");
    REQUIRE(scene.Prepare(env, nullptr));
    REQUIRE(scene.Open(env));
    REQUIRE(scene.CreateSaved("/Game/Props/A", PropAId));
    REQUIRE(scene.CreateSaved("/Game/props/B", PropBId));
    REQUIRE(scene.CreateSaved("/Game/Zeta/C", ZetaId));
    REQUIRE(scene.CreateSaved("/Game/Alpha/D", AlphaId));
    REQUIRE(scene.CreateSaved("/Game/Props/Sub/E", SubEId));

    AssetBrowserModel model(env.allocator);
    REQUIRE(model.Rebuild(scene.session));
    // 뿌리: 게임이 위, 엔진은 에셋이 없어도 배치의 마운트라 있다. 처음에는 첫 뿌리를 고른다.
    REQUIRE(model.RootCount() == 2);
    CHECK(PathOf(model, model.RootAt(0)) == "/Game" && PathOf(model, model.RootAt(1)) == "/Engine");
    CHECK(model.SelectedFolder() == model.RootAt(0) && model.ItemCount() == 0);

    // 대소문자만 다른 Props·props는 한 폴더다(Game·Engine·Alpha·Props·Sub·Zeta).
    CHECK(model.FolderCount() == 6);
    const uint32 props = model.FindFolderByPath("/Game/Props");
    REQUIRE(props != AssetBrowserNoFolder);
    CHECK(model.FindFolderByPath("/game/PROPS") == props);
    CHECK(model.FindFolderByPath("/Game/Missing") == AssetBrowserNoFolder);
    CHECK(model.FindFolderByPath("/Engine") == model.RootAt(1));

    // 자식은 비교 키 순이다.
    const AssetBrowserFolder* game = model.Folder(model.RootAt(0));
    REQUIRE(game != nullptr && game->children.Size() == 3);
    CHECK(model.Folder(game->children[0])->Name() == "Alpha" && game->children[1] == props &&
          model.Folder(game->children[2])->Name() == "Zeta");
    const AssetBrowserFolder* propsFolder = model.Folder(props);
    REQUIRE(propsFolder != nullptr && propsFolder->children.Size() == 1);
    CHECK(PathOf(model, propsFolder->children[0]) == "/Game/Props/Sub" &&
          propsFolder->parent == model.RootAt(0));

    // 고른 폴더 바로 아래 에셋만 목록에 있다(Sub/E는 없다).
    REQUIRE(model.SelectFolder(scene.session, props));
    REQUIRE(model.ItemCount() == 2);
    bool sawA = false;
    bool sawB = false;
    for (usize at = 0; at < model.ItemCount(); ++at) {
        sawA = sawA || model.ItemAt(at).Name() == "A";
        sawB = sawB || model.ItemAt(at).Name() == "B";
    }

    CHECK(sawA && sawB);

    // 목록 부품 키는 0이 아니고 서로 다르며 역조회된다.
    for (uint32 folder = 0; folder < model.FolderCount(); ++folder) {
        const uint64 viewKey = model.Folder(folder)->viewKey;
        CHECK(viewKey != 0 && model.FindFolderByViewKey(viewKey) == folder);
    }

    CHECK(model.FindFolderByViewKey(0) == AssetBrowserNoFolder);
    const Result<void> unknown =
        model.SelectFolder(scene.session, static_cast<uint32>(model.FolderCount()));
    CHECK(!unknown && unknown.Error() == ErrorCode::InvalidArgument);
    CHECK(model.Folder(static_cast<uint32>(model.FolderCount())) == nullptr);
}

TEST(AssetBrowserModel_RebuildKeepsSelection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "browser-rebuild", "browser-rebuild-engine");
    REQUIRE(scene.Prepare(env, nullptr));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    REQUIRE(scene.CreateSaved("/Game/Props/A", PropAId));
    REQUIRE(scene.CreateSaved("/Game/Props/Sub/E", SubEId));

    AssetBrowserModel model(env.allocator);
    REQUIRE(model.Rebuild(session));
    const uint32 sub = model.FindFolderByPath("/Game/Props/Sub");
    REQUIRE(sub != AssetBrowserNoFolder);
    REQUIRE(model.SelectFolder(session, sub));
    CHECK(model.ItemCount() == 1);
    const uint64 subKey = model.Folder(sub)->viewKey;
    const uint64 propsKey = model.Folder(model.FindFolderByPath("/Game/Props"))->viewKey;

    // 새 에셋: revision이 오르고 다시 만들어도 고른 폴더와 목록 부품 키가 그대로다.
    const uint64 revision = session.Revision();
    REQUIRE(scene.CreateSaved("/Game/Props/Sub/F", SubFId));
    CHECK(session.Revision() > revision);
    REQUIRE(model.Rebuild(session));
    CHECK(SelectedPath(model) == "/Game/Props/Sub" && model.ItemCount() == 2);
    CHECK(model.FindFolderByViewKey(subKey) == model.SelectedFolder());
    CHECK(model.FindFolderByViewKey(propsKey) == model.FindFolderByPath("/Game/Props"));

    // 고른 폴더가 사라지면 가장 가까운 남은 부모다.
    AssetOperationReport report(env.allocator);
    REQUIRE(session.Delete("/Game/Props/Sub/E", AssetDeleteMode::Normal, report));
    REQUIRE(session.Delete("/Game/Props/Sub/F", AssetDeleteMode::Normal, report));
    REQUIRE(model.Rebuild(session));
    CHECK(model.FindFolderByPath("/Game/Props/Sub") == AssetBrowserNoFolder);
    CHECK(model.FindFolderByViewKey(subKey) == AssetBrowserNoFolder);
    CHECK(SelectedPath(model) == "/Game/Props" && model.ItemCount() == 1);

    // 부모도 사라지면 뿌리까지 올라간다.
    REQUIRE(session.Delete("/Game/Props/A", AssetDeleteMode::Normal, report));
    REQUIRE(model.Rebuild(session));
    CHECK(SelectedPath(model) == "/Game" && model.ItemCount() == 0 && model.FolderCount() == 2);
}

} // namespace asset_browser_model_tests_file

#endif
