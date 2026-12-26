#include "../../EditorBackend/Tests/EditorAssetSessionPluginTestSupport.h"
#include "../Private/Actions/AssetBrowserActions.h"
#include "../Private/AssetBrowserWritablePath.h"
#include "../Private/Model/AssetBrowserModel.h"

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <TestSupport/Test.h>

// Asset Browser의 플러그인 콘텐츠 시험이다(Docs/Design/AssetSystem 4.8절 9): 뿌리 순서와 이름, 두
// 보기 설정(Show Engine Content·Show Plugin Content), 쓸 수 있는 폴더 판정, 마운트를 넘는 끌어
// 놓기 판정과 옮기기, 옮길 수 없는 참조의 실패 갈래.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace asset_browser_plugin_tests_file {

using namespace rocks::editor_session_test;
using editor::AssetBrowserActionResult;
using editor::AssetBrowserActions;
using editor::AssetBrowserDeleteChoice;
using editor::AssetBrowserFailureKind;
using editor::AssetBrowserFolder;
using editor::AssetBrowserImportAnswer;
using editor::AssetBrowserImportOptionsAnswer;
using editor::AssetBrowserModel;
using editor::AssetBrowserNoFolder;
using editor::IsAssetBrowserWritablePath;

namespace {

constexpr uint64 RodId = 2985;
constexpr uint64 CarId = 2986;
constexpr uint64 WaveId = 2987;
constexpr uint64 TakenId = 2988;
constexpr usize RootTotal = 5;

// 실패만 적는 prompter다(이 시험의 옮기기는 아무것도 묻지 않는다 — 물으면 거절하고 센다).
class FailureRecorder final : public editor::AssetBrowserPrompter {
public:
    explicit FailureRecorder(Allocator& allocator) noexcept
        : path(allocator), referencer(allocator), target(allocator) {
    }

    void ConfirmDelete(const editor::AssetBrowserDeletePrompt&,
                       DeleteCallback&& onAnswer) noexcept override {
        ++asked;
        (void)onAnswer.ExecuteIfBound(AssetBrowserDeleteChoice::Cancel);
    }

    void ConfirmDiscard(usize, ConfirmCallback&& onAnswer) noexcept override {
        ++asked;
        (void)onAnswer.ExecuteIfBound(false);
    }

    void ConfirmDeleteFolders(const editor::AssetBrowserFolderDeletePrompt&,
                              ConfirmCallback&& onAnswer) noexcept override {
        ++asked;
        (void)onAnswer.ExecuteIfBound(false);
    }

    void ShowFailure(const editor::AssetBrowserFailure& failure) noexcept override {
        ++shown;
        kind = failure.kind;
        conflicts = failure.conflicts.Size();
        CHECK(path.TryAssign(failure.path));
        if (!failure.conflicts.IsEmpty()) {
            CHECK(referencer.TryAssign(failure.conflicts[0].referencerPath.View()));
            CHECK(target.TryAssign(failure.conflicts[0].targetPath.View()));
        }
    }

    void ResolveImportConflict(const editor::AssetBrowserImportConflict&,
                               ImportConflictCallback&& onAnswer) noexcept override {
        ++asked;
        (void)onAnswer.ExecuteIfBound(AssetBrowserImportAnswer{});
    }

    void ChooseImportOptions(const editor::AssetBrowserImportOptionsQuestion&,
                             ImportOptionsCallback&& onAnswer) noexcept override {
        ++asked;
        (void)onAnswer.ExecuteIfBound(AssetBrowserImportOptionsAnswer{});
    }

    void ShowImportFailures(const editor::AssetBrowserImportFailureList&) noexcept override {
        ++asked;
    }

    void ReviewAdvancedCopy(const editor::AssetBrowserAdvancedCopyReview&,
                            AdvancedCopyCallback&& onAnswer) noexcept override {
        ++asked;
        (void)onAnswer.ExecuteIfBound(false, "", "");
    }

    usize asked = 0;
    usize shown = 0;
    usize conflicts = 0;
    AssetBrowserFailureKind kind = AssetBrowserFailureKind::General;
    String path;
    String referencer;
    String target;
};

// 끝난 옮기기 결과다.
struct MoveProbe {
    AssetBrowserActions::DoneCallback Callback() noexcept {
        return AssetBrowserActions::DoneCallback::CreateRaw(this, &MoveProbe::OnDone);
    }

    void OnDone(const AssetBrowserActionResult& result) noexcept {
        ++calls;
        changed = result.changed;
    }

    usize calls = 0;
    bool changed = false;
};

// 뿌리만 보일 때(All) 보이는 뿌리의 이름을 순서대로 names와 비교한다.
bool ShowsRoots(const AssetBrowserModel& model, Allocator& allocator, bool showEngine,
                bool showPlugins, Span<const StringView> names) noexcept {
    Array<uint64> shown(allocator);
    if (!model.Collect({.showEngine = showEngine, .showPlugins = showPlugins}, shown) ||
        shown.Size() != names.Size()) {
        return false;
    }

    for (usize at = 0; at < names.Size(); ++at) {
        const uint32 folder = model.FindFolderByViewKey(shown[at]);
        if (folder == AssetBrowserNoFolder || model.Folder(folder)->Name() != names[at]) {
            return false;
        }
    }

    return true;
}

// 필터 모드(모든 에셋)에서 보이는 에셋 수다.
usize ShownAssets(const AssetBrowserModel& model, Allocator& allocator, bool showEngine,
                  bool showPlugins) noexcept {
    Array<uint64> shown(allocator);
    CHECK(
        model.Collect({.flat = true, .showEngine = showEngine, .showPlugins = showPlugins}, shown));
    return shown.Size();
}

} // namespace

TEST(AssetBrowserModel_PluginRoots) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PluginSessionScene scene(env, "browser-plugins", "browser-plugins-engine");
    REQUIRE(scene.PreparePlugins(env, nullptr));
    REQUIRE(scene.OpenPlugins(env));
    REQUIRE(scene.CreateSaved("/Fishing/Tools/Rod", RodId));
    REQUIRE(scene.CreateSaved("/Racing/Car", CarId));
    REQUIRE(scene.CreateSaved("/Water/Wave", WaveId));
    AssetBrowserModel model(env.allocator);
    REQUIRE(model.Rebuild(scene.session, nullptr));

    // 뿌리는 게임, 플러그인(이름 순), 엔진 순서다. 플러그인의 이름은 마운트 이름이다.
    const StringView all[RootTotal] = {"Content", "Fishing", "Racing", "Water", "Engine"};
    const StringView paths[RootTotal] = {"/Game", "/Fishing", "/Racing", "/Water", "/Engine"};
    const bool engineOwned[RootTotal] = {false, false, false, true, true};
    const bool plugin[RootTotal] = {false, true, true, true, false};
    REQUIRE(model.RootCount() == RootTotal);
    for (usize at = 0; at < RootTotal; ++at) {
        const AssetBrowserFolder& root = *model.Folder(model.RootAt(at));
        CHECK(root.path.View() == paths[at] && root.Name() == all[at]);
        CHECK(root.engineOwned == engineOwned[at] && root.plugin == plugin[at] &&
              root.IsWritable() == !engineOwned[at]);
        CHECK(IsAssetBrowserWritablePath(scene.session.Layout(), paths[at]) == !engineOwned[at]);
    }

    // 아래 폴더는 뿌리의 마운트·소유자를 따른다.
    const uint32 tools = model.FindFolderByPath("/fishing/TOOLS");
    REQUIRE(tools != AssetBrowserNoFolder);
    CHECK(model.Folder(tools)->plugin && !model.Folder(tools)->engineOwned &&
          model.Folder(tools)->mount == scene.session.Layout().FindMount("fishing"));
    CHECK(IsAssetBrowserWritablePath(scene.session.Layout(), "/Fishing/Tools") &&
          !IsAssetBrowserWritablePath(scene.session.Layout(), "/Missing/Tools"));

    // 목록은 뿌리도 이름 순이다. 엔진 플러그인은 두 설정을 모두 켜야 보인다.
    const StringView sorted[] = {"Content", "Engine", "Fishing", "Racing", "Water"};
    const StringView noEngine[] = {"Content", "Fishing", "Racing"};
    const StringView noPlugins[] = {"Content", "Engine"};
    const StringView gameOnly[] = {"Content"};
    CHECK(ShowsRoots(model, env.allocator, true, true, sorted));
    CHECK(ShowsRoots(model, env.allocator, false, true, noEngine));
    CHECK(ShowsRoots(model, env.allocator, true, false, noPlugins));
    CHECK(ShowsRoots(model, env.allocator, false, false, gameOnly));
    CHECK(ShownAssets(model, env.allocator, true, true) == 3);
    CHECK(ShownAssets(model, env.allocator, false, true) == 2);
    CHECK(ShownAssets(model, env.allocator, true, false) == 0);
    CHECK(model.IsShown(tools, false, true) && !model.IsShown(tools, true, false));
}

TEST(AssetBrowserActions_MoveAcrossPluginMounts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PluginSessionScene scene(env, "browser-plugin-move", "browser-plugin-move-engine");
    REQUIRE(scene.PreparePlugins(env, &sources));
    REQUIRE(scene.OpenPlugins(env));
    REQUIRE(scene.CreateSaved("/Fishing/Tools/Rod", RodId));
    REQUIRE(scene.CreateSaved("/Water/Wave", WaveId));
    AssetBrowserModel model(env.allocator);
    REQUIRE(model.Rebuild(scene.session, nullptr));
    const uint32 game = model.FindFolderByPath("/Game");
    const uint32 fishing = model.FindFolderByPath("/Fishing");
    const uint32 water = model.FindFolderByPath("/Water");
    REQUIRE(game != AssetBrowserNoFolder && fishing != AssetBrowserNoFolder &&
            water != AssetBrowserNoFolder);

    // 쓸 수 있는 마운트 사이만 옮긴다. 엔진 플러그인은 복사 원본만 된다.
    CHECK(AssetBrowserActions::CanMoveItem(model, "/Game/Leaf", fishing) &&
          AssetBrowserActions::CanMoveItem(model, "/Fishing/Tools/Rod", game) &&
          AssetBrowserActions::CanMoveItem(model, "/Fishing/Tools", game));
    CHECK(!AssetBrowserActions::CanMoveItem(model, "/Game/Leaf", water) &&
          !AssetBrowserActions::CanMoveItem(model, "/Water/Wave", game) &&
          !AssetBrowserActions::CanMoveItem(model, "/Fishing", game));
    CHECK(AssetBrowserActions::CanCopyItem(model, "/Game/Leaf", fishing) &&
          AssetBrowserActions::CanCopyItem(model, "/Water/Wave", fishing) &&
          !AssetBrowserActions::CanCopyItem(model, "/Game/Leaf", water));

    FailureRecorder prompter(env.allocator);
    AssetBrowserActions actions(env.allocator, scene.session, prompter);
    MoveProbe done;
    const StringView leaf[] = {"/Game/Leaf"};
    REQUIRE(actions.MoveTo(leaf, "/Fishing", done.Callback()));
    CHECK(done.calls == 1 && done.changed && prompter.shown == 0);
    CHECK(scene.Entry("/Fishing/Leaf") != nullptr && scene.Entry("/Game/Leaf") == nullptr);

    // `/Game`의 Villain이 Hero를 보므로 게임 기능으로 옮길 수 없다. 어느 참조인지 알린다.
    const StringView hero[] = {"/Game/Hero"};
    REQUIRE(actions.MoveTo(hero, "/Fishing", done.Callback()));
    CHECK(done.calls == 2 && !done.changed && prompter.shown == 1 && prompter.asked == 0);
    CHECK(prompter.kind == AssetBrowserFailureKind::CrossMountReference &&
          prompter.conflicts == 1 && prompter.path.View() == "/Game/Hero");
    CHECK(prompter.referencer.View() == "/Game/Villain" && prompter.target.View() == "/Game/Hero");
    CHECK(scene.Entry("/Game/Hero") != nullptr);

    // 둘을 함께 고르면 순서와 관계없이 옮긴다. 하나라도 실패하면(이름이 차 있음) 앞의 것도
    // 되돌린다.
    const StringView both[] = {"/Game/Hero", "/Game/Villain"};
    REQUIRE(scene.CreateSaved("/Fishing/Villain", TakenId));
    REQUIRE(actions.MoveTo(both, "/Fishing", done.Callback()));
    CHECK(done.calls == 3 && !done.changed && prompter.shown == 2 &&
          prompter.kind == AssetBrowserFailureKind::Occupied);
    CHECK(scene.Entry("/Game/Hero") != nullptr && scene.Entry("/Game/Villain") != nullptr &&
          scene.Entry("/Fishing/Hero") == nullptr);
    REQUIRE(actions.MoveTo(both, "/Fishing/Tools", done.Callback()));
    CHECK(done.calls == 4 && done.changed && prompter.shown == 2);
    CHECK(scene.Entry("/Fishing/Tools/Hero") != nullptr &&
          scene.Entry("/Fishing/Tools/Villain") != nullptr);
}

} // namespace asset_browser_plugin_tests_file

#endif
