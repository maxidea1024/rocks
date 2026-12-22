#include "TextToolTestSupport.h"

#include <LocalizationTools/TextCheckCommandlet.h>
#include <LocalizationTools/TextSyncCommandlet.h>
#include <TestSupport/FileLink.h>

#include <stdio.h>

// text-* 명령의 Sparks 스크립트 문구 모으기다(Docs/Design/Localization 7.3절 "LZ6 구현
// 규칙", 10.3절 "Sparks 패키지(LZ6b)"): 임시 프로젝트에서 패키지 찾기·제외 폴더·루트와 파일 이름,
// 오류 줄과 파일 그대로, C++ 문구와 함께 쓰는 키.
using namespace rocks;

namespace text_script_gather_tests_file {

using namespace rocks::texttooltest;

namespace {

constexpr StringView Today = "--date=2026-12-23";

// 이름만 다른 패키지 manifest다.
String Manifest(StringView name) {
    StringBuilder<128> text(TextAllocator());
    text.Append("{ name: \"").Append(name).Append("\", sparks: 1, profile: \"full\" }\n");
    CHECK(text.Status());
    String out(TextAllocator());
    CHECK(out.TryAssign(text.View()));
    return out;
}

// 문구 하나를 돌려주는 함수 하나짜리 스크립트다.
String Script(StringView key, StringView source) {
    StringBuilder<256> text(TextAllocator());
    text.Append("fn Label(): Text {\n    return Loc(\"")
        .Append(key)
        .Append("\", \"")
        .Append(source)
        .Append("\");\n}\n");
    CHECK(text.Status());
    String out(TextAllocator());
    CHECK(out.TryAssign(text.View()));
    return out;
}

void WriteScript(const CommandScratch& scratch, StringView path, StringView key,
                 StringView source) {
    scratch.Write(path, Script(key, source).View());
}

// 엔진 폴더와 C++ 모듈 Game 하나를 가진 프로젝트다.
void MakeProject(const CommandScratch& scratch) {
    scratch.MakeFolder("Engine/Config");
    scratch.Write("Proj/Source/Game/Game.Build.cs", "// rules\n");
    scratch.Write("Proj/Source/Game/Game.cpp", "auto g = Loc(\"Game.Start\", \"Start\");\n");
}

using Command = Result<int32> (*)(void*, Span<const StringView>, CommandletOutput&) noexcept;

int32 Run(Command command, const CommandScratch& scratch, CapturedOutput& captured,
          StringView extra = StringView()) {
    const String root = RootArgument(scratch);
    const String project = RootArgument(scratch, "--project=", "Proj");
    const StringView args[] = {root.View(), project.View(), extra};
    CommandletOutput output{&CapturedOutput::Write, &captured};
    auto ran = command(nullptr, Span<const StringView>(args, extra.IsEmpty() ? 2 : 3), output);
    CHECK(ran);
    return ran ? ran.Value() : -1;
}

int32 Sync(const CommandScratch& scratch, CapturedOutput& captured) {
    return Run(&RunTextSyncCommand, scratch, captured, Today);
}

bool Same(StringView actual, StringView expected) {
    if (actual == expected) {
        return true;
    }

    printf("actual:\n%.*s\nexpected:\n%.*s\n", static_cast<int>(actual.ByteCount()), actual.Data(),
           static_cast<int>(expected.ByteCount()), expected.Data());
    return false;
}

} // namespace

// 게임 빌드가 컴파일하는 패키지를 모두 찾아 그 루트의 `<패키지>.sparks.json5`에 적는다. C++ 모듈과
// 이름이 같아도 되고, 안쪽 패키지는 따로이고, `Tests` 폴더도 본다.
TEST(TextScriptGather_FindsPackages) {
    CommandScratch scratch;
    MakeProject(scratch);
    scratch.Write("Proj/Plugins/Pp/Pp.rocksplugin", PluginDescriptorText);
    scratch.Write("Proj/Plugins/Pp/Sparks/SparksPackage.json5", Manifest("Weapons").View());
    WriteScript(scratch, "Proj/Plugins/Pp/Sparks/Gun.spark", "Gun.Name", "Gun");
    scratch.Write("Proj/Plugins/PpOther/SparksPackage.json5", Manifest("Near").View());
    WriteScript(scratch, "Proj/Plugins/PpOther/Near.spark", "Near.Name", "Near");
    scratch.Write("Proj/Scripts/SparksPackage.json5", Manifest("Game").View());
    scratch.Write("Proj/Scripts/Hud/Hud.spark",
                  "fn Show(count: int): Text {\n"
                  "    return Loc(\"Hud.Count\", \"{Count} items\", Count: count, Note: \"Bag.\", "
                  "MaxChars: 16);\n}\n");
    scratch.Write("Proj/Scripts/Nested/SparksPackage.json5", Manifest("Inner").View());
    WriteScript(scratch, "Proj/Scripts/Nested/Deep/Inner.spark", "Inner.Name", "Inner");
    scratch.Write("Proj/Tests/Ai/SparksPackage.json5", Manifest("AiTests").View());
    WriteScript(scratch, "Proj/Tests/Ai/Ai.spark", "Ai.Name", "Ai");
    scratch.Write("Proj/Quiet/SparksPackage.json5", Manifest("Quiet").View());
    scratch.Write("Proj/Quiet/Quiet.spark", "fn Nothing() {\n}\n");
    // 찾지 않는 자리다: 점 폴더, 최상위 out·Saved·Intermediate(대소문자 무시), 엔진.
    const StringView skipped[] = {"Proj/.hidden/Pkg",       "Proj/Scripts/.git",
                                  "Proj/Out/Copy",          "Proj/saved/Copy",
                                  "Proj/Intermediate/Copy", "Engine/Plugins/Pkg"};
    for (const StringView folder : skipped) {
        StringBuilder<128> path(TextAllocator());
        path.Append(folder).Append("/SparksPackage.json5");
        scratch.Write(path.View(), "broken\n");
    }

    // 최상위가 아니면 `Saved`도 보통 폴더다. 패키지 밖의 `.spark`는 보지 않는다.
    scratch.Write("Proj/Scripts/Saved/Deep.spark",
                  "fn Deep(): Text {\n    return Loc(\"Hud.Deep\", \"Deep\");\n}\n");
    scratch.Write("Proj/Loose.spark", "broken (\n");

    CapturedOutput first;
    CHECK(Sync(scratch, first) == TextSyncCommandSuccess);
    CHECK(Same(first.err.View(), StringView()));
    CHECK(Same(first.out.View(), "wrote Content/Localization/en/AiTests.sparks.json5\n"
                                 "wrote Content/Localization/en/Game.json5\n"
                                 "wrote Content/Localization/en/Game.sparks.json5\n"
                                 "wrote Content/Localization/en/Inner.sparks.json5\n"
                                 "wrote Content/Localization/en/Near.sparks.json5\n"
                                 "wrote Plugins/Pp/Content/Localization/en/Weapons.sparks.json5\n"
                                 "text-sync: 7 modules, 7 texts, 6 written, 0 removed\n"));
    const String game = scratch.Read("Proj/Content/Localization/en/Game.sparks.json5");
    CHECK(game.View().Contains("\"Hud.Count\""));
    CHECK(game.View().Contains("\"Hud.Deep\""));
    CHECK(game.View().Contains("Bag."));
    CHECK(game.View().Contains("16"));
    CHECK(game.View().Contains("\"Count\": \"number\"") ||
          game.View().Contains("\"Count\": \"any\""));
    CHECK(!game.View().Contains("tools"));

    CapturedOutput again;
    CHECK(Sync(scratch, again) == TextSyncCommandSuccess);
    CHECK(Same(again.out.View(), "text-sync: 7 modules, 7 texts, 0 written, 0 removed\n"));

    // text-check도 같은 문구를 본다: 스크립트를 고치면 text-sync를 돌리라고 한다.
    CapturedOutput clean;
    CHECK(Run(&RunTextCheckCommand, scratch, clean) == TextCheckCommandSuccess);
    WriteScript(scratch, "Proj/Plugins/Pp/Sparks/Gun.spark", "Gun.Name", "Rifle");
    CapturedOutput stale;
    CHECK(Run(&RunTextCheckCommand, scratch, stale) == TextCheckCommandFailed);
    CHECK(stale.err.View().Contains("Plugins/Pp/Content/Localization/en/Weapons.sparks.json5"));
    CHECK(stale.err.View().Contains("run text-sync"));
}

// 프로젝트를 주지 않으면 스크립트를 찾지 않는다.
TEST(TextScriptGather_NeedsAProject) {
    CommandScratch scratch;
    scratch.Write("Engine/Scripts/SparksPackage.json5", Manifest("Game").View());
    WriteScript(scratch, "Engine/Scripts/A.spark", "A.Name", "A");
    const String root = RootArgument(scratch);
    const StringView args[] = {root.View(), Today};
    CapturedOutput captured;
    CommandletOutput output{&CapturedOutput::Write, &captured};
    auto ran = RunTextSyncCommand(nullptr, Span<const StringView>(args), output);
    REQUIRE(ran);
    CHECK(ran.Value() == TextSyncCommandSuccess);
    CHECK(Same(captured.out.View(), "text-sync: 0 modules, 0 texts, 0 written, 0 removed\n"));
}

// manifest·원문·구문·꼴·값 오류를 모두 자리와 함께 알리고 아무 파일도 쓰지 않는다.
TEST(TextScriptGather_ReportsErrorsAndWritesNothing) {
    CommandScratch scratch;
    MakeProject(scratch);
    scratch.Write("Proj/A/SparksPackage.json5", "{ name: \"A\", sparks: 1, profile: \"half\" }\n");
    scratch.Write("Proj/A/NotRead.spark", "broken (\n");
    scratch.Write("Proj/B/SparksPackage.json5", Manifest("B").View());
    scratch.Write("Proj/B/Form.spark", "fn F(name: string): Text {\n    return Loc(name, \"x\");\n"
                                       "}\n");
    scratch.Write("Proj/B/Syntax.spark", "fn F(: Text {\n}\n");
    scratch.Write("Proj/B/Utf8.spark", "\xff\n");
    scratch.Write("Proj/B/Values.spark", "fn F() {\n"
                                         "    Use(Loc(\"Bad Key\", \"x\"));\n"
                                         "    Use(Loc(\"B.Empty\", \"\"));\n"
                                         "    Use(Loc(\"B.Open\", \"Open {\"));\n"
                                         "    Use(Loc(\"B.Nul\", \"x\", Note: \"a\\u{0}\"));\n"
                                         "    Use(Loc(\"B.Long\", \"Hello\", MaxChars: 4));\n"
                                         "    Use(Loc(\"B.Good\", \"Good\"));\n"
                                         "}\n");
    CapturedOutput captured;
    CHECK(Sync(scratch, captured) == TextSyncCommandFailed);
    CHECK(captured.out.View().IsEmpty());
    const StringView expected[] = {
        "A/SparksPackage.json5:1:32: error: S1101: ",
        "B/Form.spark:2:16: error: S0424: 'Loc' takes the key as a string literal without "
        "interpolation.\n",
        "B/Syntax.spark:1:6: error: S02",
        "B/Utf8.spark:1:1: error: S0101: ",
        "B/Values.spark:2:13: error: the key is not a valid text key",
        "B/Values.spark:3:24: error: the source text is empty\n",
        "B/Values.spark:4:23: error: the source text has a format error: ",
        "B/Values.spark:5:33: error: the Note contains NUL\n",
        "B/Values.spark:6:42: error: the source text has 5 characters, more than MaxChars 4\n",
        " errors in code texts or module descriptors; no file was changed\n",
    };
    for (const StringView line : expected) {
        const bool found = captured.err.View().Contains(line);
        CHECK(found);
        if (!found) {
            printf("missing: %.*s\nin:\n%.*s\n", static_cast<int>(line.ByteCount()), line.Data(),
                   static_cast<int>(captured.err.View().ByteCount()), captured.err.View().Data());
        }
    }

    CHECK(!captured.err.View().Contains("NotRead"));
    CHECK(!captured.err.View().Contains("B.Good"));
    CHECK(scratch.Read("Proj/Content/Localization/en/Game.json5").View() == "<missing>");
}

// 프로젝트 폴더 자체가 패키지면 게임 빌드처럼 거부한다.
TEST(TextScriptGather_RejectsAProjectRootPackage) {
    CommandScratch scratch;
    MakeProject(scratch);
    scratch.Write("Proj/SparksPackage.json5", Manifest("Game").View());
    CapturedOutput captured;
    CHECK(Sync(scratch, captured) == TextSyncCommandFailed);
    CHECK(captured.err.View().Contains(
        "error: the project root is a Sparks package; put the Sparks packages in folders below the "
        "project, such as Scripts/\n"
        "text-sync: 1 errors in code texts or module descriptors; no file was changed\n"));
}

// 링크는 따라가지 않고 오류다(제외 폴더 안의 링크는 보지 않는다).
TEST(TextScriptGather_RejectsLinks) {
    CommandScratch scratch;
    MakeProject(scratch);
    scratch.MakeFolder("Shared");
    scratch.MakeFolder("Proj/Scripts");
    scratch.MakeFolder("Proj/Saved");
    const String target = scratch.Path("Shared");
    const String excluded = scratch.Path("Proj/Saved/Linked");
    const String link = scratch.Path("Proj/Scripts/Linked");
    char targetText[256];
    char excludedText[256];
    char linkText[256];
    snprintf(targetText, sizeof(targetText), "%.*s", static_cast<int>(target.View().ByteCount()),
             target.View().Data());
    snprintf(excludedText, sizeof(excludedText), "%.*s",
             static_cast<int>(excluded.View().ByteCount()), excluded.View().Data());
    snprintf(linkText, sizeof(linkText), "%.*s", static_cast<int>(link.View().ByteCount()),
             link.View().Data());
    const test::FileLinkResult made = test::CreateDirectoryLink(excludedText, targetText);
    if (made == test::FileLinkResult::Unavailable) {
        printf("[SKIP] directory link unavailable on this host\n");
        return;
    }

    REQUIRE(made == test::FileLinkResult::Created);
    CapturedOutput clean;
    CHECK(Sync(scratch, clean) == TextSyncCommandSuccess);
    REQUIRE(test::CreateDirectoryLink(linkText, targetText) == test::FileLinkResult::Created);
    CapturedOutput captured;
    CHECK(Sync(scratch, captured) == TextSyncCommandFailed);
    CHECK(Same(captured.err.View(),
               "Scripts/Linked: error: the Sparks package search does not follow links\n"
               "text-sync: 1 errors in code texts or module descriptors; no file was changed\n"));
}

// C++과 같은 키: 원문이 같으면 한 항목(이름 순으로 앞선 파일), 다르면 오류다.
TEST(TextScriptGather_SharesKeysWithCode) {
    CommandScratch scratch;
    MakeProject(scratch);
    scratch.Write("Proj/Scripts/SparksPackage.json5", Manifest("Game").View());
    WriteScript(scratch, "Proj/Scripts/A.spark", "Game.Start", "Start");
    CapturedOutput same;
    CHECK(Sync(scratch, same) == TextSyncCommandSuccess);
    CHECK(Same(same.out.View(), "wrote Content/Localization/en/Game.json5\n"
                                "text-sync: 2 modules, 2 texts, 1 written, 0 removed\n"));

    WriteScript(scratch, "Proj/Scripts/A.spark", "Game.Start", "Begin");
    CapturedOutput different;
    CHECK(Sync(scratch, different) == TextSyncCommandFailed);
    CHECK(different.err.View().Contains("Game.Start"));
    CHECK(different.err.View().Contains("Scripts/A.spark:2:12"));
}

// 한 루트에서 대소문자만 다른 패키지 이름은 파일이 겹칠 수 있어 오류다.
TEST(TextScriptGather_RejectsPackageNamesThatDifferInCase) {
    CommandScratch scratch;
    MakeProject(scratch);
    scratch.Write("Proj/One/SparksPackage.json5", Manifest("Hud").View());
    WriteScript(scratch, "Proj/One/A.spark", "One.Name", "One");
    scratch.Write("Proj/Two/SparksPackage.json5", Manifest("HUD").View());
    WriteScript(scratch, "Proj/Two/A.spark", "Two.Name", "Two");
    CapturedOutput captured;
    CHECK(Sync(scratch, captured) == TextSyncCommandFailed);
    CHECK(captured.err.View().Contains("'Hud.sparks' and 'HUD.sparks' differ only in letter case"));
}

} // namespace text_script_gather_tests_file
