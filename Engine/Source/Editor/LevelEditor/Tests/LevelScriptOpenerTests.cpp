#include "../Private/LevelScript/LevelScriptOpener.h"
#include "LevelScriptTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ClassRef.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <World/LevelScript.generated.h>
#include <World/LevelScript.h>

// "Open Level Script" 명령의 시험이다(Docs/Design/LevelScript 11.10절 "열기 명령"): 파일을 만들어
// 열고 기다리기, 있는 파일 쓰기, 패키지를 묻는 창과 새 패키지, 만들지 않는 까닭, 켜짐.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace level_script_opener_tests_file {

using namespace level_script_test;
using editor::LevelScriptOpener;

namespace {

constexpr usize CreateButton = 0;
constexpr usize CancelButton = 1;
constexpr StringView GameManifest = "{ name: \"Game\", sparks: 1, profile: \"core\" }";
constexpr StringView AiManifest = "{ name: \"Ai\", sparks: 1, profile: \"core\" }";
constexpr StringView CannotOpenNotice = "Could not open the level script";
// 레벨 `/Game/Maps/Main`의 스크립트다.
constexpr StringView MainScript = "Scripts/Levels/Maps/Main.spark";

class HiddenLevelScript final : public LevelScript {
    ROCKS_NATIVE_TYPE(HiddenLevelScript, LevelScript, 0xa4c1f02d9e6b4873ull, 0x1f85d3c07b92e6a5ull)

public:
    explicit HiddenLevelScript(Allocator& allocator) noexcept : LevelScript(allocator) {
    }
};

struct OpenerBench {
    explicit OpenerBench(AssetEnv& env) noexcept : bench(env), opener(env.allocator) {
    }

    ~OpenerBench() noexcept {
        opener.Detach();
    }

    void Open() noexcept {
        opener.Open(bench.context, *bench.context.window);
    }

    // 마지막 알림이 열지 못한 까닭이고 reason이 들어 있는지다.
    bool Refused(StringView reason) noexcept {
        const usize count = bench.list->Count();
        return count != 0 && NoticeText(*bench.list, count - 1) == CannotOpenNotice &&
               NoticeSubText(*bench.list, count - 1).Contains(reason);
    }

    LevelScriptBench bench;
    LevelScriptOpener opener;
};

} // namespace

TEST(LevelScriptOpener_CreatesTheFileAndWaits) {
    AssetEnv env;
    REQUIRE(env.Ready());
    OpenerBench opens(env);
    opens.bench.AddPackage("Scripts", GameManifest);
    REQUIRE(LevelScriptOpener::CanOpen(opens.bench.context));
    opens.Open();
    CHECK(opens.opener.Dialog() == nullptr);
    CHECK(opens.bench.Exists(MainScript));
    CHECK(opens.bench.launcher.launches == 1);
    CHECK(opens.bench.launcher.Opened(MainScript));
    CHECK(opens.opener.Wait().IsWaitingFor(FixedId(MainLevelId)));
    CHECK(opens.bench.Script().IsNull());

    // 기다리는 동안 다시 열면 그 파일을 연다. 새로 만들지 않는다.
    opens.Open();
    CHECK(opens.bench.launcher.launches == 2);
    CHECK(opens.bench.list->Count() == 1);
    CHECK(!opens.bench.Exists("Scripts/Levels/Maps/Main2.spark"));

    // 기다리기를 그만둔 뒤에 열면 이미 있는 파일을 쓴다.
    opens.opener.Wait().End();
    opens.Open();
    CHECK(opens.bench.launcher.launches == 3);
    CHECK(opens.bench.launcher.Opened(MainScript));
    CHECK(!opens.bench.Exists("Scripts/Levels/Maps/Main2.spark"));
    CHECK(opens.opener.Wait().IsWaiting());
    opens.opener.Detach();
    CHECK(!opens.opener.Wait().IsWaiting());
}

TEST(LevelScriptOpener_AsksForThePackage) {
    AssetEnv env;
    REQUIRE(env.Ready());
    OpenerBench opens(env);
    opens.bench.AddPackage("Scripts/Ai", AiManifest);
    opens.bench.AddPackage("Scripts/Game", GameManifest);
    opens.Open();
    REQUIRE(opens.opener.Dialog() != nullptr);
    CHECK(opens.opener.Dialog()->NameBox()->Editor().GetText() == "Maps/Main");
    // 창이 떠 있으면 다시 열지 않는다.
    opens.Open();
    CHECK(opens.bench.window.modals->opens == 1);
    REQUIRE(opens.opener.Dialog()->Dialog()->PressButton(CancelButton));
    CHECK(opens.opener.Dialog() == nullptr);
    CHECK(!opens.opener.Wait().IsWaiting());
    CHECK(opens.bench.launcher.launches == 0);

    opens.Open();
    REQUIRE(opens.opener.Dialog() != nullptr);
    REQUIRE(opens.opener.Dialog()->PackageBox() != nullptr);
    REQUIRE(opens.opener.Dialog()->PackageBox()->Select(1));
    REQUIRE(opens.opener.Dialog()->Dialog()->PressButton(CreateButton));
    CHECK(opens.opener.Dialog() == nullptr);
    CHECK(opens.bench.Exists("Scripts/Game/Levels/Maps/Main.spark"));
    CHECK(!opens.bench.Exists("Scripts/Ai/Levels/Maps/Main.spark"));
    CHECK(opens.opener.Wait().IsWaiting());
}

TEST(LevelScriptOpener_MakesTheFirstPackage) {
    AssetEnv env;
    REQUIRE(env.Ready());
    OpenerBench opens(env);
    opens.Open();
    REQUIRE(opens.opener.Dialog() != nullptr);
    CHECK(!opens.bench.Exists("Scripts/SparksPackage.json5"));
    // 만든 뒤의 찾기는 새 패키지를 답한다.
    REQUIRE(opens.bench.sparks.packages.TryPushBack(opens.bench.PathOf("Scripts")));
    REQUIRE(opens.opener.Dialog()->Dialog()->PressButton(CreateButton));
    CHECK(opens.bench.Exists("Scripts/SparksPackage.json5"));
    CHECK(opens.bench.Exists(MainScript));
    CHECK(opens.opener.Wait().IsWaiting());
}

TEST(LevelScriptOpener_KeepsTheProjectCleanWhenTheBaseCannotBeUsed) {
    // Sparks가 모르는 C++ 기반이면 이름을 묻기 전에, 패키지를 만들기 전에 멈춘다.
    AssetEnv env;
    REQUIRE(env.Ready());
    OpenerBench opens(env);
    auto registered = RegisterNativeClass<HiddenLevelScript>(env.types);
    REQUIRE(registered);
    REQUIRE(opens.bench.settings->ReplaceLayerText(
        config::ConfigLayer::Session, "probe", "Engine", "<test>",
        "{\"DefaultClasses\":{\"defaultLevelScriptClass\":"
        "\"a4c1f02d9e6b48731f85d3c07b92e6a5\"}}"));
    REQUIRE(opens.bench.settings->Sync());
    opens.Open();
    CHECK(opens.opener.Dialog() == nullptr);
    CHECK(opens.Refused("HiddenLevelScript"));
    CHECK(!opens.bench.Exists("Scripts/SparksPackage.json5"));
    CHECK(env.types.Unregister(registered.Value()));
}

TEST(LevelScriptOpener_TellsAboutTheNewPackage) {
    AssetEnv env;
    REQUIRE(env.Ready());
    OpenerBench opens(env);
    opens.Open();
    REQUIRE(opens.opener.Dialog() != nullptr);
    // 만든 뒤의 찾기가 실패한다.
    opens.bench.sparks.reason = "The folder Scripts is a link.";
    REQUIRE(opens.opener.Dialog()->Dialog()->PressButton(CreateButton));
    CHECK(opens.bench.Exists("Scripts/SparksPackage.json5"));
    CHECK(opens.Refused("The folder Scripts is a link. The new Sparks package"));
    CHECK(!opens.opener.Wait().IsWaiting());
}

TEST(LevelScriptOpener_SaysWhyItCannotCreate) {
    AssetEnv env;
    REQUIRE(env.Ready());
    OpenerBench opens(env);
    opens.bench.AddPackage("Scripts", GameManifest);
    opens.bench.sparks.enabled = false;
    opens.Open();
    CHECK(opens.Refused("Sparks compiles are off"));

    opens.bench.sparks.enabled = true;
    opens.bench.sparks.reason = "The folder Scripts is a link.";
    opens.Open();
    CHECK(opens.Refused("The folder Scripts is a link."));

    opens.bench.sparks.reason = {};
    REQUIRE(opens.bench.settings->ReplaceLayerText(
        config::ConfigLayer::Session, "probe", "Engine", "<test>",
        "{\"DefaultClasses\":{\"defaultLevelScriptClass\":\"NoSuchScript\"}}"));
    REQUIRE(opens.bench.settings->Sync());
    opens.Open();
    CHECK(opens.Refused("Default Level Script Class"));

    CHECK(!opens.bench.Exists(MainScript));
    CHECK(opens.bench.launcher.launches == 0);
    CHECK(!opens.opener.Wait().IsWaiting());
}

TEST(LevelScriptOpener_OpensOnlyWhatIsThere) {
    AssetEnv env;
    REQUIRE(env.Ready());
    OpenerBench opens(env);
    CHECK(!LevelScriptOpener::CanOpen({}));
    opens.bench.tryout.inProgress = true;
    CHECK(!LevelScriptOpener::CanOpen(opens.bench.context));
    opens.Open();
    CHECK(opens.bench.list->Count() == 0);

    opens.bench.tryout.inProgress = false;
    const editor::CommandResult made = opens.bench.scene.levels->StructureCommands().SetLevelScript(
        opens.bench.scene.Header(), opens.bench.scene.levels->Level(),
        ClassRef<LevelScript>::Of<LevelScript>());
    REQUIRE(made.IsSuccess());
    // 있는 것을 여는 데는 Tryout과 저장 컴파일이 상관없다. C++ 클래스는 열 파일이 없다.
    opens.bench.tryout.inProgress = true;
    opens.bench.sparks.enabled = false;
    CHECK(LevelScriptOpener::CanOpen(opens.bench.context));
    opens.Open();
    CHECK(opens.Refused("no Sparks file for the class LevelScript"));

    opens.bench.tryout.inProgress = false;
    REQUIRE(opens.bench.scene.levels->Close(true));
    CHECK(!LevelScriptOpener::CanOpen(opens.bench.context));
}

} // namespace level_script_opener_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
