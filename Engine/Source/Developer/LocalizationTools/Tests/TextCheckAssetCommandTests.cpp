#include "TextAssetSourceTestSupport.h"
#include "TextCheckTestSupport.h"
#include "TextToolTestSupport.h"

#include <LocalizationTools/TextCheckCommandlet.h>
#include <LocalizationTools/TextSyncAssetSource.h>
#include <LocalizationTools/TextSyncCommandlet.h>
#include <Object/TypeRegistry.h>

// text-check 에셋 행(Docs/Design/Localization 7.3절 "LZ5c3e1 구현 규칙", 10장 "text-check 에셋
// 행"): 공급 없는 text-check의 에셋 줄 없음, 맞는 파일의 종료 0과 에셋 줄(언어 줄 앞), 서로 다른
// 에셋의 같은 id, 에셋 파일 다름, 에셋 문구 서식 오류, 모으지 못한 에셋(비교하지 않음 — 가짜
// does-not-match 없음, 모은 에셋의 키 검사는 계속), CodeLiteral 키(코드에 있음·없음·엔진 에셋의
// 프로젝트 키·게임 에셋의 엔진 키), 플러그인 루트 경계(엔진 플러그인 키·프로젝트 플러그인 키·
// --project 없음), 열거 실패, 공급 계약 위반, lexer 오류면 열거하지 않음.
namespace text_check_asset_command_tests_file {

using namespace rocks;
using namespace rocks::texttooltest;
using namespace rocks::textassetsourcetest;
using rocks::textchecktest::Show;

namespace {

constexpr StringView CheckAssetToday = "--date=2026-12-18";
constexpr StringView CheckAssetProject = "Proj";
// 명령이 Result 실패로 끝났을 때 돌려주는 값이다(종료 코드가 아니다).
constexpr int32 CheckAssetNotRun = -1;

constexpr StringView MenuId = "0b000000-0000-0000-0000-000000000011";
constexpr StringView CopyId = "0b000000-0000-0000-0000-000000000012";
constexpr StringView ShopId = "0b000000-0000-0000-0000-000000000013";
constexpr StringView TextA = "0c000000-0000-0000-0000-0000000000a1";
constexpr StringView TextB = "0c000000-0000-0000-0000-0000000000b1";

// 엔진 모듈의 키(Ui.Ok)와 프로젝트 모듈의 키(Game.Start)다.
constexpr StringView EngineKey = "Ui.Ok";
constexpr StringView ProjectKey = "Game.Start";
constexpr StringView MissingKey = "Gone.Away";
// 엔진 플러그인 Zed의 키와 프로젝트 플러그인 Pp의 키다.
constexpr StringView EnginePluginKey = "Zed.Name";
constexpr StringView ProjectPluginKey = "Pp.Buy";

constexpr FakeText MenuTexts[] = {{TextA, "Welcome", "title"}};
constexpr FakeText ChangedMenuTexts[] = {{TextA, "Welcome back", "title"}};
constexpr FakeText BrokenMenuTexts[] = {{TextA, "Welcome {Name", "title"}};
constexpr FakeText ShopTexts[] = {{TextB, "Shop", "caption"}};
constexpr FakeCode EngineCodes[] = {{EngineKey, "ok"}};
// 엔진 에셋이 엔진 키와 프로젝트에만 있는 키를 쓴다.
constexpr FakeCode MixedCodes[] = {{EngineKey, "ok"}, {ProjectKey, "start"}};
constexpr FakeCode MissingCodes[] = {{MissingKey, "gone"}};
constexpr FakeCode PluginCodes[] = {{EnginePluginKey, "name"}, {ProjectPluginKey, "buy"}};
// 도구 모듈 Panel만 정의하는 키와, Panel과 게임 모듈 Ui가 함께 정의하는 키(Ui.Ok)다.
constexpr StringView ToolKey = "Panel.Open";
constexpr FakeCode ToolCodes[] = {{ToolKey, "open"}, {EngineKey, "ok"}};

// 엔진 모듈 Ui(Ui.Ok)와 프로젝트 모듈 Game(Game.Start)이 있는 저장소다.
void MakeCheckAssetRepository(const CommandScratch& scratch) {
    const StringView rules = "// rules\n";
    scratch.MakeFolder("Engine/Config");
    scratch.Write("Engine/Source/Runtime/Ui/Ui.Build.cs", rules);
    scratch.Write("Engine/Source/Runtime/Ui/Private/Ui.cpp", "auto o = Loc(\"Ui.Ok\", \"OK\");\n");
    scratch.Write("Proj/Source/Game/Game.Build.cs", rules);
    scratch.Write("Proj/Source/Game/Game.cpp", "auto s = Loc(\"Game.Start\", \"Start\");\n");
}

// 엔진 플러그인 Zed(Zed.Name)와 프로젝트 플러그인 Pp(Pp.Buy)를 더한다.
void AddCheckAssetPlugins(const CommandScratch& scratch) {
    const StringView rules = "// rules\n";
    scratch.Write("Engine/Plugins/Tools/Zed/Zed.rocksplugin", PluginDescriptorText);
    scratch.Write("Engine/Plugins/Tools/Zed/Source/ZedMod/ZedMod.Build.cs", rules);
    scratch.Write("Engine/Plugins/Tools/Zed/Source/ZedMod/Zed.cpp",
                  "auto z = Loc(\"Zed.Name\", \"Zed\");\n");
    scratch.Write("Proj/Plugins/Pp/Pp.rocksplugin", PluginDescriptorText);
    scratch.Write("Proj/Plugins/Pp/Source/PpMod/PpMod.Build.cs", rules);
    scratch.Write("Proj/Plugins/Pp/Source/PpMod/Pp.cpp", "auto p = Loc(\"Pp.Buy\", \"Buy\");\n");
}

// 루트·프로젝트 인자다.
struct CheckAssetArgs {
    explicit CheckAssetArgs(const CommandScratch& scratch)
        : root(RootArgument(scratch)),
          project(RootArgument(scratch, "--project=", CheckAssetProject)) {
    }

    String root;
    String project;
};

// source로 text-sync를 돌린다(에셋 파일을 맞춘다).
void SyncAssets(TypeRegistry& types, TextSyncAssetSource& source, const CheckAssetArgs& args) {
    const StringView syncArgs[] = {args.root.View(), args.project.View(), CheckAssetToday};
    CapturedOutput captured;
    CommandletOutput output{&CapturedOutput::Write, &captured};
    TextSyncCommandContext context{&types, &source};
    auto ran = RunTextSyncCommand(&context, Span<const StringView>(syncArgs), output);
    CHECK(ran && ran.Value() == TextSyncCommandSuccess);
    if (!ran || ran.Value() != TextSyncCommandSuccess) {
        Show(captured);
    }
}

// text-check를 checkArgs로 돌리고 종료 코드를 돌려준다(source가 null이면 context 없이). Result
// 실패면 CheckAssetNotRun이고 error에 둔다(error가 null이면 Result 실패는 시험 실패다).
int32 RunCheck(TypeRegistry& types, TextSyncAssetSource* source, Span<const StringView> checkArgs,
               CapturedOutput& captured, ErrorCode* error = nullptr) {
    CommandletOutput output{&CapturedOutput::Write, &captured};
    TextSyncCommandContext context{&types, source};
    auto ran = RunTextCheckCommand(source == nullptr ? nullptr : &context, checkArgs, output);
    if (error != nullptr) {
        *error = ran ? ErrorCode::None : ran.Error();
    } else {
        CHECK(ran);
    }

    return ran ? ran.Value() : CheckAssetNotRun;
}

// 루트·프로젝트 인자로 text-check를 돌린다.
int32 CheckAssets(TypeRegistry& types, TextSyncAssetSource* source, const CheckAssetArgs& args,
                  CapturedOutput& captured) {
    const StringView checkArgs[] = {args.root.View(), args.project.View()};
    return RunCheck(types, source, Span<const StringView>(checkArgs), captured);
}

// text에 line으로 시작하는 줄이 있는지 본다(경로가 더 긴 경로의 꼬리로 맞지 않게).
bool HasLineStarting(StringView text, StringView line) {
    auto framed = TryFormat(TextAllocator(), "\n{}", text);
    auto wanted = TryFormat(TextAllocator(), "\n{}", line);
    CHECK(framed && wanted);
    return framed && wanted && framed.Value().View().Contains(wanted.Value().View());
}

} // namespace

// 공급 없는 text-check는 에셋 줄이 없다. 공급이 있고 파일이 맞으면 종료 0과 에셋 줄이다(게임
// 에셋은 엔진 키를 쓸 수 있다). 에셋 줄은 언어 줄 앞이다.
TEST(TextCheckAssetCommand_MatchingFilesPass) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeCheckAssetRepository(scratch);
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, "Engine/Content/UI/Menu.rasset",
         Span<const FakeText>(MenuTexts), ErrorCode::None, StringView(),
         Span<const FakeCode>(EngineCodes)},
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, "Proj/Content/Shop.rasset",
         Span<const FakeText>(ShopTexts), ErrorCode::None, StringView(),
         Span<const FakeCode>(EngineCodes)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
    const CheckAssetArgs args(scratch);
    SyncAssets(registry.types, source, args);

    CapturedOutput plain;
    CHECK(CheckAssets(registry.types, nullptr, args, plain) == TextCheckCommandSuccess);
    CHECK(!plain.out.View().Contains("asset texts"));

    CapturedOutput checked;
    const int32 code = CheckAssets(registry.types, &source, args, checked);
    CHECK(code == TextCheckCommandSuccess);
    if (code != TextCheckCommandSuccess) {
        Show(checked);
    }

    CHECK(checked.out.View().StartsWith("text-check: 2 assets, 2 asset texts, 2 code text uses\n",
                                        StringComparison::CaseSensitive));
    CHECK(checked.err.View().EndsWith("text-check: 0 errors, 0 warnings\n",
                                      StringComparison::CaseSensitive));

    // 언어를 주면 언어 줄은 에셋 줄 뒤다.
    const StringView cultureArgs[] = {args.root.View(), args.project.View(), "--cultures=ko"};
    CapturedOutput cultured;
    RunCheck(registry.types, &source, Span<const StringView>(cultureArgs), cultured);
    const usize assetLine =
        cultured.out.View().Find("text-check: 2 assets", StringComparison::CaseSensitive);
    const usize cultureLine =
        cultured.out.View().Find("text-check ko", StringComparison::CaseSensitive);
    CHECK(assetLine == 0);
    CHECK(cultureLine != StringView::NotFound);
    if (assetLine != 0 || cultureLine == StringView::NotFound) {
        Show(cultured);
    }
}

// 서로 다른 에셋의 같은 id는 원문이 같아도 모든 자리 오류다(동기화 진단 — 6.4절 "검사").
TEST(TextCheckAssetCommand_SameIdInTwoAssetsFails) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeCheckAssetRepository(scratch);
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, "Engine/Content/UI/Menu.rasset",
         Span<const FakeText>(MenuTexts)},
        {TextSyncAssetMount::Engine, "/Engine/UI/MenuCopy", CopyId,
         "Engine/Content/UI/MenuCopy.rasset", Span<const FakeText>(MenuTexts)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
    const CheckAssetArgs args(scratch);
    CapturedOutput checked;
    CHECK(CheckAssets(registry.types, &source, args, checked) == TextCheckCommandFailed);
    CHECK(checked.err.View().Contains("is used by more than one asset (2 uses"));
    CHECK(HasLineStarting(checked.err.View(), "Engine/Content/UI/Menu.rasset: error:"));
    CHECK(HasLineStarting(checked.err.View(), "Engine/Content/UI/MenuCopy.rasset: error:"));
}

// 에셋 파일이 모은 문구와 다르면 does-not-match 오류다.
TEST(TextCheckAssetCommand_ChangedTextDoesNotMatch) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeCheckAssetRepository(scratch);
    const FakeAsset before[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, "Engine/Content/UI/Menu.rasset",
         Span<const FakeText>(MenuTexts)},
    };
    FakeAssetSource synced(scratch, Span<const FakeAsset>(before));
    const CheckAssetArgs args(scratch);
    SyncAssets(registry.types, synced, args);

    const FakeAsset after[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, "Engine/Content/UI/Menu.rasset",
         Span<const FakeText>(ChangedMenuTexts)},
    };
    FakeAssetSource changed(scratch, Span<const FakeAsset>(after));
    CapturedOutput checked;
    CHECK(CheckAssets(registry.types, &changed, args, checked) == TextCheckCommandFailed);
    CHECK(HasLineStarting(checked.err.View(),
                          "Engine/Content/Localization/en/Assets/UI.json5: error: the file does "
                          "not match the code; run text-sync\n"));
}

// 에셋 문구의 원문 서식 오류는 그 에셋 파일 자리의 동기화 진단이다.
TEST(TextCheckAssetCommand_AssetFormatErrorIsReported) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeCheckAssetRepository(scratch);
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, "Engine/Content/UI/Menu.rasset",
         Span<const FakeText>(BrokenMenuTexts)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
    const CheckAssetArgs args(scratch);
    CapturedOutput checked;
    CHECK(CheckAssets(registry.types, &source, args, checked) == TextCheckCommandFailed);
    CHECK(HasLineStarting(checked.err.View(),
                          "Engine/Content/UI/Menu.rasset: error: the source text of asset text "
                          "'0c000000-0000-0000-0000-0000000000a1' (/Engine/UI/Menu "
                          "0b000000-0000-0000-0000-000000000011 title) has a format error"));
}

// 모으지 못한 에셋은 그 진단을 오류로 세고 에셋 파일을 비교하지 않는다(남은 파일이 있어도 가짜
// does-not-match가 없다). 모은 에셋의 CodeLiteral 키 검사는 계속한다.
TEST(TextCheckAssetCommand_GatherFailureSkipsTheAssetComparison) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeCheckAssetRepository(scratch);
    const FakeAsset good[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, "Engine/Content/UI/Menu.rasset",
         Span<const FakeText>(MenuTexts)},
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, "Proj/Content/Shop.rasset",
         Span<const FakeText>(ShopTexts), ErrorCode::None, StringView(),
         Span<const FakeCode>(MissingCodes)},
    };
    FakeAssetSource synced(scratch, Span<const FakeAsset>(good));
    const CheckAssetArgs args(scratch);
    SyncAssets(registry.types, synced, args);

    const FakeAsset broken[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, "Engine/Content/UI/Menu.rasset",
         Span<const FakeText>(MenuTexts), ErrorCode::CorruptData, "bad body"},
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, "Proj/Content/Shop.rasset",
         Span<const FakeText>(ShopTexts), ErrorCode::None, StringView(),
         Span<const FakeCode>(MissingCodes)},
    };
    FakeAssetSource failing(scratch, Span<const FakeAsset>(broken));
    CapturedOutput checked;
    CHECK(CheckAssets(registry.types, &failing, args, checked) == TextCheckCommandFailed);
    CHECK(HasLineStarting(checked.err.View(),
                          "Engine/Content/UI/Menu.rasset: error: the texts of asset "
                          "/Engine/UI/Menu could not be gathered (CorruptData): bad body\n"));
    CHECK(checked.err.View().Contains("text-check: 1 assets could not be gathered; the asset "
                                      "translation files were not compared\n"));
    CHECK(!checked.err.View().Contains("does not match"));
    CHECK(HasLineStarting(checked.err.View(),
                          "Content/Shop.rasset: error: asset /Game/Shop "
                          "0b000000-0000-0000-0000-000000000013 uses the code text key "
                          "'Gone.Away' at gone, but no Loc call defines it\n"));
    CHECK(checked.out.View().Contains("text-check: 2 assets, 1 asset texts, 1 code text uses\n"));
    CHECK(checked.err.View().EndsWith("text-check: 2 errors, 0 warnings\n",
                                      StringComparison::CaseSensitive));
}

// CodeLiteral 키: 엔진 에셋이 프로젝트에만 있는 키를 쓰면 `in the engine` 오류, 게임 에셋이 코드에
// 없는 키를 쓰면 오류다. 엔진 키를 쓰는 엔진 에셋은 통과한다.
TEST(TextCheckAssetCommand_CodeTextKeysMustBeDefined) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeCheckAssetRepository(scratch);
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, "Engine/Content/UI/Menu.rasset",
         Span<const FakeText>(MenuTexts), ErrorCode::None, StringView(),
         Span<const FakeCode>(MixedCodes)},
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, "Proj/Content/Shop.rasset",
         Span<const FakeText>(ShopTexts), ErrorCode::None, StringView(),
         Span<const FakeCode>(MissingCodes)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
    const CheckAssetArgs args(scratch);
    SyncAssets(registry.types, source, args);

    CapturedOutput checked;
    CHECK(CheckAssets(registry.types, &source, args, checked) == TextCheckCommandFailed);
    CHECK(HasLineStarting(checked.err.View(),
                          "Engine/Content/UI/Menu.rasset: error: asset /Engine/UI/Menu "
                          "0b000000-0000-0000-0000-000000000011 uses the code text key "
                          "'Game.Start' at start, but no Loc call in the engine defines it\n"));
    CHECK(HasLineStarting(checked.err.View(),
                          "Content/Shop.rasset: error: asset /Game/Shop "
                          "0b000000-0000-0000-0000-000000000013 uses the code text key "
                          "'Gone.Away' at gone, but no Loc call defines it\n"));
    CHECK(!checked.err.View().Contains("'Ui.Ok'"));
    CHECK(checked.err.View().EndsWith("text-check: 2 errors, 0 warnings\n",
                                      StringComparison::CaseSensitive));
}

// 도구 모듈만 정의하는 키는 쿠킹한 게임에 없으므로 엔진·게임 에셋 모두 오류다(없는 키 오류는
// 함께 나지 않는다). 게임 모듈도 정의하는 키는 통과한다(7.6절 "LZ5b2c 구현 규칙").
TEST(TextCheckAssetCommand_ToolTextKeysAreErrors) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeCheckAssetRepository(scratch);
    scratch.Write("Engine/Source/Editor/Panel/Panel.Build.cs", "// rules\n");
    scratch.Write("Engine/Source/Editor/Panel/Private/Panel.cpp",
                  "auto o = Loc(\"Panel.Open\", \"Open\");\n"
                  "auto k = Loc(\"Ui.Ok\", \"OK\");\n");
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, "Engine/Content/UI/Menu.rasset",
         Span<const FakeText>(MenuTexts), ErrorCode::None, StringView(),
         Span<const FakeCode>(ToolCodes)},
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, "Proj/Content/Shop.rasset",
         Span<const FakeText>(ShopTexts), ErrorCode::None, StringView(),
         Span<const FakeCode>(ToolCodes)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
    const CheckAssetArgs args(scratch);
    SyncAssets(registry.types, source, args);

    CapturedOutput checked;
    CHECK(CheckAssets(registry.types, &source, args, checked) == TextCheckCommandFailed);
    CHECK(HasLineStarting(checked.err.View(),
                          "Engine/Content/UI/Menu.rasset: error: asset /Engine/UI/Menu "
                          "0b000000-0000-0000-0000-000000000011 uses the code text key "
                          "'Panel.Open' at open, but only tool modules define it; tool texts "
                          "are not cooked into the game\n"));
    CHECK(HasLineStarting(checked.err.View(),
                          "Content/Shop.rasset: error: asset /Game/Shop "
                          "0b000000-0000-0000-0000-000000000013 uses the code text key "
                          "'Panel.Open' at open, but only tool modules define it; tool texts "
                          "are not cooked into the game\n"));
    CHECK(!checked.err.View().Contains("'Ui.Ok'"));
    CHECK(!checked.err.View().Contains("no Loc call"));
    CHECK(checked.err.View().EndsWith("text-check: 2 errors, 0 warnings\n",
                                      StringComparison::CaseSensitive));
}

// 플러그인 루트 경계: 엔진 쪽은 엔진과 엔진 플러그인이다. 엔진 에셋은 엔진 플러그인 키를 쓸 수
// 있고 프로젝트 플러그인 키는 `in the engine` 오류다. 게임 에셋은 둘 다 쓸 수 있다. --project가
// 없으면 모든 루트가 엔진 쪽이고 프로젝트 플러그인 키는 코드에 없는 키다.
TEST(TextCheckAssetCommand_PluginKeysFollowTheRoots) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeCheckAssetRepository(scratch);
    AddCheckAssetPlugins(scratch);
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, "Engine/Content/UI/Menu.rasset",
         Span<const FakeText>(MenuTexts), ErrorCode::None, StringView(),
         Span<const FakeCode>(PluginCodes)},
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, "Proj/Content/Shop.rasset",
         Span<const FakeText>(ShopTexts), ErrorCode::None, StringView(),
         Span<const FakeCode>(PluginCodes)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
    const CheckAssetArgs args(scratch);
    SyncAssets(registry.types, source, args);

    constexpr StringView EngineAssetUse = "Engine/Content/UI/Menu.rasset: error: asset "
                                          "/Engine/UI/Menu 0b000000-0000-0000-0000-000000000011 "
                                          "uses the code text key 'Pp.Buy' at buy, but no Loc "
                                          "call";
    CapturedOutput withProject;
    CHECK(CheckAssets(registry.types, &source, args, withProject) == TextCheckCommandFailed);
    auto engineOnly = TryFormat(TextAllocator(), "{} in the engine defines it\n", EngineAssetUse);
    CHECK(engineOnly);
    if (engineOnly) {
        CHECK(HasLineStarting(withProject.err.View(), engineOnly.Value().View()));
    }

    CHECK(!withProject.err.View().Contains("'Zed.Name'"));
    CHECK(!withProject.err.View().Contains("/Game/Shop"));
    CHECK(withProject.err.View().EndsWith("text-check: 1 errors, 0 warnings\n",
                                          StringComparison::CaseSensitive));

    const StringView rootOnly[] = {args.root.View()};
    CapturedOutput withoutProject;
    CHECK(RunCheck(registry.types, &source, Span<const StringView>(rootOnly), withoutProject) ==
          TextCheckCommandFailed);
    CHECK(withoutProject.out.View().Contains(
        "text-check: 1 assets, 1 asset texts, 2 code text uses\n"));
    auto missing = TryFormat(TextAllocator(), "{} defines it\n", EngineAssetUse);
    CHECK(missing);
    if (missing) {
        CHECK(HasLineStarting(withoutProject.err.View(), missing.Value().View()));
    }

    CHECK(!withoutProject.err.View().Contains("'Zed.Name'"));
    CHECK(withoutProject.err.View().EndsWith("text-check: 1 errors, 0 warnings\n",
                                             StringComparison::CaseSensitive));
}

// 열거 실패는 명령 실패 줄(끝줄 없음)이고, 공급 계약 위반은 Result 실패 InvalidArgument다.
TEST(TextCheckAssetCommand_SourceFailuresStopTheCommand) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeCheckAssetRepository(scratch);
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, "Engine/Content/UI/Menu.rasset",
         Span<const FakeText>(MenuTexts)},
    };
    const CheckAssetArgs args(scratch);

    FakeAssetSource late(scratch, Span<const FakeAsset>(assets));
    late.listFailure = ErrorCode::WrongContext;
    late.listFailureMount = TextSyncAssetMount::Game;
    CapturedOutput listed;
    CHECK(CheckAssets(registry.types, &late, args, listed) == TextCheckCommandFailed);
    CHECK(listed.err.View() == "text-check: failed (WrongContext)\n");
    CHECK(!listed.out.View().Contains("asset texts"));
    CHECK(late.gathered.Size() == 1);

    FakeAssetSource mixed(scratch, Span<const FakeAsset>(assets));
    mixed.wrongAsset = true;
    const StringView checkArgs[] = {args.root.View(), args.project.View()};
    CapturedOutput mixedOut;
    ErrorCode error = ErrorCode::None;
    CHECK(RunCheck(registry.types, &mixed, Span<const StringView>(checkArgs), mixedOut, &error) ==
          CheckAssetNotRun);
    CHECK(error == ErrorCode::InvalidArgument);
    CHECK(mixedOut.err.View().IsEmpty());
}

// 코드 문구 lexer 오류면 비교를 건너뛰므로 에셋을 열거하지 않는다.
TEST(TextCheckAssetCommand_ScanErrorsSkipTheAssets) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeCheckAssetRepository(scratch);
    scratch.Write("Engine/Source/Runtime/Ui/Private/Bad.cpp", "auto b = Loc(name, \"x\");\n");
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, "Engine/Content/UI/Menu.rasset",
         Span<const FakeText>(MenuTexts)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
    const CheckAssetArgs args(scratch);
    CapturedOutput checked;
    CHECK(CheckAssets(registry.types, &source, args, checked) == TextCheckCommandFailed);
    CHECK(source.lists == 0);
    CHECK(!checked.out.View().Contains("asset texts"));
}

} // namespace text_check_asset_command_tests_file
