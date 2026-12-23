#include "TextToolTestSupport.h"

#include <LocalizationTools/TextCheckCommandlet.h>
#include <LocalizationTools/TextSyncCommandlet.h>
#include <SparksCompiler/Source.h>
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
    WriteScript(scratch, "Proj/Plugins/Pp/Sparks/Gun.spark", "Pp.Gun.Name", "Gun");
    // 플러그인 폴더 자신이 패키지다.
    scratch.Write("Proj/Plugins/Self/Self.rocksplugin", PluginDescriptorText);
    scratch.Write("Proj/Plugins/Self/SparksPackage.json5", Manifest("Self").View());
    WriteScript(scratch, "Proj/Plugins/Self/Self.spark", "Self.Name", "Self");
    // 플러그인과 이름 앞부분만 같은 보통 폴더다.
    scratch.Write("Proj/Plugins/PpOther/SparksPackage.json5", Manifest("Near").View());
    WriteScript(scratch, "Proj/Plugins/PpOther/Near.spark", "Near.Name", "Near");
    scratch.Write("Proj/Scripts/SparksPackage.json5", Manifest("Game").View());
    scratch.Write(
        "Proj/Scripts/Hud/Hud.spark",
        "fn Show(count: int): Text {\n"
        "    return Loc(\"Hud.Count\", \"{Count, number} items\", Count: count, Note: \"Bag.\", "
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
                                 "wrote Plugins/Self/Content/Localization/en/Self.sparks.json5\n"
                                 "text-sync: 8 modules, 8 texts, 7 written, 0 removed\n"));
    const String game = scratch.Read("Proj/Content/Localization/en/Game.sparks.json5");
    CHECK(game.View().Contains("\"Hud.Count\""));
    CHECK(game.View().Contains("\"Hud.Deep\""));
    CHECK(game.View().Contains("Bag."));
    CHECK(game.View().Contains("16"));
    CHECK(game.View().Contains("\"Count\": \"number\""));
    CHECK(!game.View().Contains("tools"));

    CapturedOutput again;
    CHECK(Sync(scratch, again) == TextSyncCommandSuccess);
    CHECK(Same(again.out.View(), "text-sync: 8 modules, 8 texts, 0 written, 0 removed\n"));

    // text-check도 같은 문구를 본다: 스크립트를 고치면 text-sync를 돌리라고 한다.
    CapturedOutput clean;
    CHECK(Run(&RunTextCheckCommand, scratch, clean) == TextCheckCommandSuccess);
    WriteScript(scratch, "Proj/Plugins/Pp/Sparks/Gun.spark", "Pp.Gun.Name", "Rifle");
    CapturedOutput stale;
    CHECK(Run(&RunTextCheckCommand, scratch, stale) == TextCheckCommandFailed);
    CHECK(stale.err.View().Contains("Plugins/Pp/Content/Localization/en/Weapons.sparks.json5"));
    CHECK(stale.err.View().Contains("run text-sync"));

    // 플러그인의 키는 C++ 문구와 같이 플러그인 이름으로 시작해야 한다.
    WriteScript(scratch, "Proj/Plugins/Pp/Sparks/Gun.spark", "Gun.Name", "Rifle");
    CapturedOutput synced;
    CHECK(Sync(scratch, synced) == TextSyncCommandSuccess);
    CapturedOutput prefix;
    CHECK(Run(&RunTextCheckCommand, scratch, prefix) == TextCheckCommandFailed);
    CHECK(prefix.err.View().Contains("Plugins/Pp/Sparks/Gun.spark:2:12: error: text key 'Gun.Name' "
                                     "must start with the plugin name 'Pp.'\n"));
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
    // 깨진 패키지 안의 패키지는 읽는다.
    scratch.Write("Proj/A/Inner/SparksPackage.json5", Manifest("Inner").View());
    scratch.Write("Proj/A/Inner/Form.spark", "fn F(name: string) {\n    Use(Loc(name, \"x\"));\n"
                                             "}\n");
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
    // BOM과 CRLF가 있는 파일이다. 열은 글자(code point) 수로 센다.
    scratch.Write("Proj/B/Wide.spark", "\xEF\xBB\xBF"
                                       "fn F(name: string) {\r\n"
                                       "    Use(\"\xEA\xB0\x80\", Loc(name, \"x\"));\r\n"
                                       "}\r\n");
    // 이름의 대소문자가 다른 manifest다.
    scratch.Write("Proj/C/sparkspackage.json5", Manifest("C").View());
    scratch.Write("Proj/C/NotRead.spark", "broken (\n");
    CapturedOutput captured;
    CHECK(Sync(scratch, captured) == TextSyncCommandFailed);
    CHECK(captured.out.View().IsEmpty());
    const StringView expected[] = {
        "A/Inner/Form.spark:2:13: error: S0424: ",
        "A/SparksPackage.json5:1:34: error: S1104: ",
        "B/Form.spark:2:16: error: S0424: 'Loc' takes the key as a string literal without "
        "interpolation.\n",
        "B/Syntax.spark:1:6: error: S02",
        "B/Utf8.spark:1:1: error: S0101: ",
        "B/Values.spark:2:13: error: the key is not a valid text key",
        "B/Values.spark:3:24: error: the source text is empty\n",
        "B/Values.spark:4:23: error: the source text has a format error: ",
        "B/Values.spark:5:33: error: the Note contains NUL\n",
        "B/Values.spark:6:42: error: the source text has 5 characters, more than MaxChars 4\n",
        "B/Wide.spark:2:18: error: S0424: ",
        "C/sparkspackage.json5: error: the Sparks manifest must be named SparksPackage.json5\n",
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

// 링크(폴더·스크립트·manifest)는 따라가지 않고 오류다. 제외 폴더 안의 링크는 보지 않는다. 대상은
// 링크 옆의 점 이름이다(걷기가 지나치고, 상대 링크라 어느 작업 폴더에서도 풀린다).
TEST(TextScriptGather_RejectsLinks) {
    CommandScratch scratch;
    MakeProject(scratch);
    scratch.Write("Proj/Saved/.shared/SparksPackage.json5", "broken\n");
    scratch.Write("Proj/Scripts/.shared/SparksPackage.json5", "broken\n");
    scratch.Write("Proj/Scripts/.text", "broken (\n");
    scratch.Write("Proj/Scripts/Pkg/.manifest", "broken\n");
    const String excluded = scratch.Path("Proj/Saved/Linked");
    const test::FileLinkResult made = test::CreateDirectoryLink(excluded.CStr(), ".shared");
    if (made == test::FileLinkResult::Unavailable) {
        printf("[SKIP] directory link unavailable on this host\n");
        return;
    }

    REQUIRE(made == test::FileLinkResult::Created);
    CapturedOutput clean;
    CHECK(Sync(scratch, clean) == TextSyncCommandSuccess);

    const String folder = scratch.Path("Proj/Scripts/Linked");
    const String script = scratch.Path("Proj/Scripts/Linked.spark");
    const String manifest = scratch.Path("Proj/Scripts/Pkg/SparksPackage.json5");
    REQUIRE(test::CreateDirectoryLink(folder.CStr(), ".shared") == test::FileLinkResult::Created);
    REQUIRE(test::CreateFileLink(script.CStr(), ".text") == test::FileLinkResult::Created);
    REQUIRE(test::CreateFileLink(manifest.CStr(), ".manifest") == test::FileLinkResult::Created);
    // 링크가 실제로 풀린다(끊긴 링크로 시험하지 않는다).
    CHECK(scratch.Read("Proj/Scripts/Linked/SparksPackage.json5").View() == "broken\n");
    CHECK(scratch.Read("Proj/Scripts/Pkg/SparksPackage.json5").View() == "broken\n");
    CapturedOutput captured;
    CHECK(Sync(scratch, captured) == TextSyncCommandFailed);
    CHECK(Same(captured.err.View(),
               "Scripts/Linked: error: the Sparks package search does not follow links\n"
               "Scripts/Linked.spark: error: the Sparks package search does not follow links\n"
               "Scripts/Pkg/SparksPackage.json5: error: the Sparks package search does not follow "
               "links\n"
               "text-sync: 3 errors in code texts or module descriptors; no file was changed\n"));
}

// `--project`가 구분자로 끝나도 플러그인을 알아본다. 프로젝트 폴더와 같은 이름의 안쪽 폴더가 있어도
// 진단 경로가 잘리지 않는다.
TEST(TextScriptGather_ProjectPathForms) {
    CommandScratch scratch;
    MakeProject(scratch);
    scratch.Write("Proj/Plugins/Pp/Pp.rocksplugin", PluginDescriptorText);
    scratch.Write("Proj/Plugins/Pp/Sparks/SparksPackage.json5", Manifest("Weapons").View());
    WriteScript(scratch, "Proj/Plugins/Pp/Sparks/Gun.spark", "Pp.Gun.Name", "Gun");
    const String root = RootArgument(scratch);
    const String project = RootArgument(scratch, "--project=", "Proj/");
    const StringView args[] = {root.View(), project.View(), Today};
    CapturedOutput captured;
    CommandletOutput output{&CapturedOutput::Write, &captured};
    auto ran = RunTextSyncCommand(nullptr, Span<const StringView>(args), output);
    REQUIRE(ran);
    CHECK(ran.Value() == TextSyncCommandSuccess);
    CHECK(Same(captured.err.View(), StringView()));
    CHECK(scratch.Read("Proj/Plugins/Pp/Content/Localization/en/Weapons.sparks.json5").View() !=
          "<missing>");

    // 안쪽 폴더의 상대 경로가 프로젝트 경로(`<scratch>/Proj`)로 시작한다.
    StringBuilder<256> inner(TextAllocator());
    inner.Append(scratch.View()).Append("/Proj");
    StringBuilder<256> file(TextAllocator());
    file.Append("Proj/").Append(inner.View()).Append("/SparksPackage.json5");
    scratch.Write(file.View(), Manifest("Deep").View());
    file.Clear();
    file.Append("Proj/").Append(inner.View()).Append("/Form.spark");
    scratch.Write(file.View(), "fn F(name: string) {\n    Use(Loc(name, \"x\"));\n}\n");
    CapturedOutput nested;
    CHECK(Sync(scratch, nested) == TextSyncCommandFailed);
    StringBuilder<256> expected(TextAllocator());
    expected.Append(inner.View()).Append("/Form.spark:2:13: error: S0424: ");
    CHECK(nested.err.View().StartsWith(expected.View(), StringComparison::CaseSensitive));
}

// 디스크의 폴더 이름이 `plugins`여도 그 플러그인을 여는 파일 시스템(대소문자를 가리지 않음)에서는
// 플러그인 루트에 적는다. 가리는 파일 시스템에서는 플러그인이 아니므로 프로젝트 루트다.
TEST(TextScriptGather_LowerCasePluginsFolder) {
    CommandScratch scratch;
    MakeProject(scratch);
    scratch.Write("Proj/plugins/Pp/Pp.rocksplugin", PluginDescriptorText);
    scratch.Write("Proj/plugins/Pp/Sparks/SparksPackage.json5", Manifest("Weapons").View());
    WriteScript(scratch, "Proj/plugins/Pp/Sparks/Gun.spark", "Pp.Gun.Name", "Gun");
    const bool plugin = scratch.Read("Proj/Plugins/Pp/Pp.rocksplugin").View() != "<missing>";
    CapturedOutput captured;
    CHECK(Sync(scratch, captured) == TextSyncCommandSuccess);
    const StringView folder = plugin ? StringView("Proj/Plugins/Pp/Content/Localization/en/")
                                     : StringView("Proj/Content/Localization/en/");
    StringBuilder<128> file(TextAllocator());
    file.Append(folder).Append("Weapons.sparks.json5");
    CHECK(scratch.Read(file.View()).View() != "<missing>");
}

// 원문 상한보다 큰 파일과 상한보다 깊은 폴더는 오류다.
TEST(TextScriptGather_Limits) {
    CommandScratch scratch;
    MakeProject(scratch);
    scratch.Write("Proj/Big/SparksPackage.json5", Manifest("Big").View());
    Array<char> big(TextAllocator());
    REQUIRE(big.TryResize(sparks::MaxSourceBytes + 1));
    for (char& byte : big) {
        byte = ' ';
    }

    scratch.Write("Proj/Big/Big.spark", StringView(big.Data(), big.Size()));
    // 상한(32)보다 한 단계 깊은 폴더다.
    StringBuilder<256> deep(TextAllocator());
    deep.Append("Proj");
    for (usize level = 0; level < 33; ++level) {
        deep.Append("/d");
    }

    scratch.MakeFolder(deep.View());
    CapturedOutput captured;
    CHECK(Sync(scratch, captured) == TextSyncCommandFailed);
    CHECK(captured.err.View().Contains("Big/Big.spark: error: the Sparks file is larger than "
                                       "16777216 bytes and is not read\n"));
    CHECK(captured.err.View().Contains("/d/d: error: folders are nested deeper than 32; "));
    CHECK(captured.err.View().Contains("text-sync: 2 errors in code texts"));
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
