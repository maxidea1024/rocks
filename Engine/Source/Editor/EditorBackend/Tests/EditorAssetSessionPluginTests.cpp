#include "EditorAssetSessionPluginTestSupport.h"

#include <AssetDatabase/AssetAliasTable.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <EditorBackend/AssetEditing/AssetOperationHistory.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <TestSupport/Test.h>

// 에디터 에셋 세션의 플러그인 마운트 시험이다(Docs/Design/AssetSystem 4.8절): 켠 플러그인의 감시와
// 색인, 소유자마다 하나인 휴지통, 프로젝트 마운트를 넘는 이동과 되돌리기, 참조 방향을 어기는 이동의
// 보고, 엔진 플러그인의 거부, 플러그인 해석 실패.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace editor_asset_session_plugin_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::editor_session_test;
using editor::AssetDeleteMode;
using editor::AssetOperationReport;
using editor::EditorAssetSession;
using platform::DirectoryChangeKind;

namespace {

constexpr uint64 CarId = 2981;

} // namespace

// 열면 켠 플러그인의 콘텐츠를 마운트마다 감시한다. 휴지통은 소유자마다 하나다.
TEST(EditorAssetSession_PluginMounts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PluginSessionScene scene(env, "session-plugins", "session-plugins-engine");
    REQUIRE(scene.PreparePlugins(env, &sources));
    REQUIRE(scene.OpenPlugins(env));
    EditorAssetSession& session = scene.session;
    const ProjectLayout& layout = session.Layout();
    REQUIRE(layout.MountCount() == PluginSceneMounts);
    const AssetMount fishing = layout.FindMount("fishing");
    const AssetMount racing = layout.FindMount("racing");
    const AssetMount water = layout.FindMount("water");
    REQUIRE(fishing != AssetMount::None && racing != AssetMount::None && water != AssetMount::None);
    CHECK(session.IsWatching(fishing) && session.IsWatching(racing) && session.IsWatching(water));
    CHECK(!session.IsWatching(AssetMount::None));
    CHECK(session.TrashDirectory(fishing) == session.TrashDirectory(AssetMount::Game) &&
          session.TrashDirectory(racing) == session.TrashDirectory(AssetMount::Game));
    CHECK(session.TrashDirectory(water) == session.TrashDirectory(AssetMount::Engine) &&
          session.TrashDirectory(water) != session.TrashDirectory(fishing));
    CHECK(session.TrashDirectory(AssetMount::None).IsEmpty());

    // 플러그인에서 바깥이 만든 파일이 색인에 든다.
    const uint64 seen = session.Revision();
    const String added = scene.PluginPath("Fishing", "Extra.rasset");
    REQUIRE(scene.WriteText(
        scene.project.Root(), "Plugins/Fishing/Content/Extra.rasset",
        StringView(reinterpret_cast<const char*>(sources.cycleA.Data()), sources.cycleA.Size())));
    REQUIRE(FileExists(added.View()));
    REQUIRE(scene.fishingSource.Push(DirectoryChangeKind::Added, "Extra.rasset"));
    session.Tick();
    CHECK(session.Revision() > seen && scene.Entry("/Fishing/Extra") != nullptr);

    // 프로젝트 플러그인의 에셋은 만들고 지울 수 있고, 지운 파일은 프로젝트의 휴지통에 있다.
    REQUIRE(scene.CreateSaved("/Racing/Car", CarId));
    CHECK(FileExists(scene.PluginPath("Racing", "Car.rasset").View()));
    REQUIRE(session.Packages().Close(FixedId(CarId)));
    AssetOperationReport report(env.allocator);
    REQUIRE(session.Delete("/Racing/Car", AssetDeleteMode::Normal, report));
    CHECK(report.trashFile.View().StartsWith(session.TrashDirectory(AssetMount::Game),
                                             StringComparison::CaseSensitive) &&
          FileExists(report.trashFile.View()));
    REQUIRE(session.Undo(report));
    CHECK(FileExists(scene.PluginPath("Racing", "Car.rasset").View()));

    // 엔진 플러그인은 `/Engine`과 같다.
    CHECK(ErrorOf(session.Move("/Game/Leaf", "/Water/Leaf", report)) ==
              ErrorCode::InvalidArgument &&
          report.diagnostic.code == AssetDiagnosticCode::None && report.moveConflicts.IsEmpty());
    CHECK(FileExists(scene.ContentPath("Leaf.rasset").View()));
    session.Close();
    CHECK(!session.IsWatching(fishing));
}

// 프로젝트 소유 마운트끼리는 옮기고 되돌릴 수 있다. 옮긴 뒤의 참조 방향이 틀리면 아무것도 옮기지
// 않고 어긴 참조를 모두 알린다.
TEST(EditorAssetSession_MoveAcrossPluginMounts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PluginSessionScene scene(env, "session-plugin-move", "session-plugin-move-engine");
    REQUIRE(scene.PreparePlugins(env, &sources));
    REQUIRE(scene.OpenPlugins(env));
    EditorAssetSession& session = scene.session;
    AssetOperationReport report(env.allocator);

    REQUIRE(session.Move("/Game/Leaf", "/Fishing/Tools/Leaf", report));
    CHECK(report.path.View() == "/Fishing/Tools/Leaf" && report.id == FixedId(LeafId));
    CHECK(FileExists(scene.PluginPath("Fishing", "Tools/Leaf.rasset").View()) &&
          !FileExists(scene.ContentPath("Leaf.rasset").View()));
    {
        // 옛 경로는 떠난 마운트의 별칭 표에 남는다.
        auto aliases = session.Service().Aliases(AssetMount::Game);
        auto old = ParseLogicalPath(env.allocator, "/Game/Leaf");
        REQUIRE(aliases && old);
        CHECK(aliases.Value()->Find(old.Value().Key()) != AssetAliasNone);
    }

    REQUIRE(session.Undo(report));
    CHECK(FileExists(scene.ContentPath("Leaf.rasset").View()) &&
          scene.Entry("/Game/Leaf") != nullptr && scene.Entry("/Fishing/Tools/Leaf") == nullptr);

    // Villain이 `/Game`에서 Hero를 보는데 `/Game`은 게임 기능 Fishing을 볼 수 없다.
    CHECK(ErrorOf(session.Move("/Game/Hero", "/Fishing/Hero", report)) ==
              ErrorCode::InvalidArgument &&
          report.diagnostic.code == AssetDiagnosticCode::CrossMountReference);
    REQUIRE(report.moveConflicts.Size() == 1);
    CHECK(report.moveConflicts[0].referencer == FixedId(VillainId) &&
          report.moveConflicts[0].target == FixedId(HeroId));
    CHECK(FileExists(scene.ContentPath("Hero.rasset").View()) &&
          scene.Entry("/Game/Hero") != nullptr);

    // 게임 기능이 아닌 Racing은 `/Game`이 볼 수 있다. 다음 조작의 보고에는 앞의 충돌이 없다.
    REQUIRE(session.Move("/Game/Hero", "/Racing/Hero", report));
    CHECK(report.moveConflicts.IsEmpty() && scene.Entry("/Racing/Hero") != nullptr);
}

// 함께 옮긴 에셋은 되돌리기와 다시 하기에서도 서로를 옮긴 뒤로 본다.
TEST(EditorAssetSession_MoveTogetherAcrossPluginMounts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PluginSessionScene scene(env, "session-plugin-group", "session-plugin-group-engine");
    REQUIRE(scene.PreparePlugins(env, &sources));
    REQUIRE(scene.OpenPlugins(env));
    EditorAssetSession& session = scene.session;
    AssetOperationReport report(env.allocator);
    const AssetMount fishing = session.Layout().FindMount("fishing");
    Array<AssetMovePeer> peers(env.allocator);
    REQUIRE(session.CollectMovePeers("/Game/Hero", fishing, peers));
    REQUIRE(session.CollectMovePeers("/Game/Villain", fishing, peers));
    // 마운트를 넘지 않는 것은 모으지 않는다.
    REQUIRE(session.CollectMovePeers("/Game/Leaf", AssetMount::Game, peers));
    REQUIRE(peers.Size() == 2);
    CHECK(peers[0].id == FixedId(HeroId) && peers[0].arrival == fishing &&
          peers[1].id == FixedId(VillainId));
    {
        // Villain이 참조하는 Hero를 먼저 옮긴다.
        auto group = session.BeginGroup();
        REQUIRE(group);
        REQUIRE(session.Move("/Game/Hero", "/Fishing/Hero", report, peers.View()));
        REQUIRE(session.Move("/Game/Villain", "/Fishing/Villain", report, peers.View()));
        // 묶음 안에서 하나씩 되돌릴 때도 같다.
        REQUIRE(session.RevertGroupStep(report));
        REQUIRE(session.RevertGroupStep(report));
        CHECK(scene.Entry("/Game/Hero") != nullptr && scene.Entry("/Game/Villain") != nullptr);
        REQUIRE(session.Move("/Game/Hero", "/Fishing/Hero", report, peers.View()));
        REQUIRE(session.Move("/Game/Villain", "/Fishing/Villain", report, peers.View()));
    }

    // 되돌리기는 Villain부터 `/Game`으로 보낸다. 그때 Hero는 아직 Fishing에 있다.
    REQUIRE(session.Undo(report));
    CHECK(scene.Entry("/Game/Hero") != nullptr && scene.Entry("/Game/Villain") != nullptr &&
          scene.Entry("/Fishing/Hero") == nullptr);
    REQUIRE(session.Redo(report));
    CHECK(scene.Entry("/Fishing/Hero") != nullptr && scene.Entry("/Fishing/Villain") != nullptr &&
          scene.Entry("/Game/Hero") == nullptr);
}

// 플러그인 기술자가 틀리면 플러그인 없이 열지 않는다.
TEST(EditorAssetSession_RefusesBrokenPlugins) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PluginSessionScene scene(env, "session-plugin-broken", "session-plugin-broken-engine");
    REQUIRE(scene.PreparePlugins(env, nullptr));
    REQUIRE(scene.WriteText(scene.project.Root(), "Plugins/Racing/Racing.rocksplugin", "{ "));
    CHECK(!scene.OpenPlugins(env));
    CHECK(!scene.session.IsOpen());
    REQUIRE(scene.WritePlugin(scene.project.Root(), "Racing", ""));
    CHECK(scene.OpenPlugins(env));
}

} // namespace editor_asset_session_plugin_tests_file

#endif
