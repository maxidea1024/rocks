#include "TextCheckTestSupport.h"

// text-check 명령(Docs/Design/Localization 7.4절, 7.7절 "LZ3i 구현 규칙" — text-check, 10.3절
// "text-check(LZ3i2)"): 임시 저장소 꼴에서 7.4절 표의 행마다 양성·음성, 개수 줄, --cultures·
// --invariants, 사용법·종료 코드, 저장소에서 오류 0.
using namespace rocks;

namespace text_check_command_tests_file {

using namespace rocks::texttooltest;
using namespace rocks::textchecktest;

// 코드와 맞고 모두 확정한 저장소는 오류·경고 없이 끝나고 언어마다 개수 줄을 낸다. --cultures는 준
// 순서로 검사하고 태그를 정규화하며, 폴더가 없는 언어는 모든 문구가 new다(오류는 아니다).
TEST(TextCheckCommand_CleanRepositoryPasses) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    const String root = RootArgument(scratch);
    Sync(root);
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    AppendAccepted(alpha, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    WriteKorean(scratch, "Alpha", alpha.View());
    StringBuilder<1024> ui(TextAllocator());
    AppendAccepted(ui, "Common.Ok", "확인", "OK");
    WriteKorean(scratch, "Ui", ui.View());
    Sync(root);

    const StringView args[] = {root.View()};
    CapturedOutput clean;
    CHECK(RunCheck(Span<const StringView>(args), clean) == TextCheckCommandSuccess);
    CHECK(clean.out.View() == "text-check ko: 3 texts, current 3, stale 0, new 0, unaccepted 0, "
                              "rejected 0, waived 0\n");
    CHECK(clean.err.View() == "text-check: 0 errors, 0 warnings\n");
    if (clean.err.View() != "text-check: 0 errors, 0 warnings\n") {
        Show(clean);
    }

    const StringView chosen[] = {root.View(), "--cultures=JA,ko,pt-br"};
    CapturedOutput listed;
    CHECK(RunCheck(Span<const StringView>(chosen), listed) == TextCheckCommandSuccess);
    CHECK(listed.out.View() ==
          "text-check ja: 3 texts, current 0, stale 0, new 3, unaccepted 0, rejected 0, "
          "waived 0\n"
          "text-check ko: 3 texts, current 3, stale 0, new 0, unaccepted 0, rejected 0, "
          "waived 0\n"
          "text-check pt-BR: 3 texts, current 0, stale 0, new 3, unaccepted 0, rejected 0, "
          "waived 0\n");
    CHECK(listed.err.View() == "text-check: 0 errors, 0 warnings\n");
}

// 도구 소유 부분(원문 언어 파일 전체, 언어 파일의 키 — 7.9절 표 마지막 행)을 손으로 고친 파일은
// 파일마다 "run text-sync" 오류다. 언어 파일의 주석은 번역자 몫이라 바뀜이 아니다.
TEST(TextCheckCommand_HandEditedFilesMustBeSynced) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    const String root = RootArgument(scratch);
    Sync(root);
    AppendLine(scratch, "Engine/Content/Localization/en/Ui.json5", "// edited by hand\n");
    WriteKorean(scratch, "Alpha", "    \"Alpha.Bye\": { state: \"new\" },\n");
    AppendLine(scratch, "Engine/Content/Localization/ko/Ui.json5", "// translator note\n");

    const StringView args[] = {root.View()};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandFailed);
    CHECK(captured.err.View() ==
          "Engine/Content/Localization/en/Ui.json5: error: the file does not match the code; run "
          "text-sync\n"
          "Engine/Content/Localization/ko/Alpha.json5: error: the file does not match the code; "
          "run text-sync\n"
          "text-check: 2 errors, 0 warnings\n");
    CHECK(captured.out.View() == "text-check ko: 3 texts, current 0, stale 0, new 3, unaccepted 0, "
                                 "rejected 0, waived 0\n");
    if (!captured.err.View().EndsWith("text-check: 2 errors, 0 warnings\n",
                                      StringComparison::CaseSensitive)) {
        Show(captured);
    }

    Sync(root);
    CapturedOutput synced;
    CHECK(RunCheck(Span<const StringView>(args), synced) == TextCheckCommandSuccess);
}

// 동기화 진단을 그대로 낸다: 프로젝트가 엔진 키를 다른 원문으로 씀(4.3절). 프로젝트 플러그인의 키도
// 플러그인 이름으로 시작해야 한다.
TEST(TextCheckCommand_ProjectRootRules) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    const String root = RootArgument(scratch);
    Sync(root);
    scratch.Write("Proj/Source/Game/Game.Build.cs", "// rules\n");
    scratch.Write("Proj/Source/Game/Game.cpp", "auto g = Loc(\"Alpha.Bye\", \"Goodbye\");\n");
    scratch.Write("Proj/Plugins/Pp/Pp.rocksplugin", PluginDescriptorText);
    scratch.Write("Proj/Plugins/Pp/Source/PpMod/PpMod.Build.cs", "// rules\n");
    scratch.Write("Proj/Plugins/Pp/Source/PpMod/Pp.cpp",
                  "auto p = Loc(\"Pp.X\", \"X\");\nauto q = Loc(\"Qq.X\", \"Q\");\n");
    const String project = RootArgument(scratch, "--project=", "Proj");

    const StringView args[] = {root.View(), project.View()};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandFailed);
    const StringView err = captured.err.View();
    CHECK(err.StartsWith("Core/Source/Runtime/Alpha/Private/Alpha.cpp:2:10: error: text key "
                         "'Alpha.Bye' is used with different source texts",
                         StringComparison::CaseSensitive));
    CHECK(err.Contains("Game.cpp:1:10: error: text key 'Alpha.Bye' is used with different source "
                       "texts",
                       StringComparison::CaseSensitive));
    CHECK(
        err.Contains("Pp.cpp:2:10: error: text key 'Qq.X' must start with the plugin name 'Pp.'\n",
                     StringComparison::CaseSensitive));
    CHECK(!err.Contains("'Pp.X' must start", StringComparison::CaseSensitive));
    CHECK(err.EndsWith("text-check: 3 errors, 0 warnings\n", StringComparison::CaseSensitive));
    if (!err.EndsWith("text-check: 3 errors, 0 warnings\n", StringComparison::CaseSensitive)) {
        Show(captured);
    }
}

// 코드 문구 검사와 언어 검사: 대소문자만 다른 키(루트 사이 — 자리마다), 엔진 플러그인 접두,
// CommonText와 같은 원문(키마다 한 번), 문장 조각(끝 공백 — 인자가 있어도, 문장 부호만 — 인자가
// 있거나 따옴표 인용 안에 숫자가 있으면 아님), 항목 검사 발견, 확정 전 낡은 항목과 개수 줄,
// --invariants 목록(원문 이스케이프, 여러 byte 글자는 그대로).
TEST(TextCheckCommand_ReportsCodeAndCultureProblems) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp",
                  "auto a = Loc(\"Alpha.Hello\", \"Hello {Name}\");\n"
                  "auto b = Loc(\"zed.name\", \"Hi\");\n"
                  "auto c = Loc(\"Alpha.Okay\", \"OK\");\n"
                  "auto d = Loc(\"Alpha.Colon\", \"Name: \");\n"
                  "auto e = Loc(\"Alpha.Dash\", \"--\");\n"
                  "auto f = Loc(\"Alpha.Count\", \"{Count}\");\n"
                  "auto i = Invariant(\"i\\\"d\\tz\");\n"
                  "auto h = Loc(\"Alpha.Okay\", \"OK\");\n"
                  "auto j = Loc(\"Alpha.Label\", \"{Count} items: \");\n"
                  "auto k = Loc(\"Alpha.Brace\", \"'{'1'}'\");\n"
                  "auto l = Invariant(\"\u2022\");\n"
                  "auto m = Invariant(\"a\u2026\\n\u00B7\");\n");
    scratch.Write("Engine/Plugins/Tools/Zed/Zed.rocksplugin", PluginDescriptorText);
    scratch.Write("Engine/Plugins/Tools/Zed/Source/ZedMod/ZedMod.Build.cs", "// rules\n");
    scratch.Write("Engine/Plugins/Tools/Zed/Source/ZedMod/Zed.cpp",
                  "auto z = Loc(\"Zed.Name\", \"Zed\");\n"
                  "auto o = Loc(\"Other.Name\", \"Other\");\n");
    const String root = RootArgument(scratch);
    Sync(root);
    StringBuilder<2048> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Hello", "안녕 {Nom}", "Hello {Name}");
    AppendAccepted(alpha, "Alpha.Okay", "확인", "Old");
    alpha.Append("    \"Alpha.Colon\": { text: \"이름: \", translatedFrom: \"Old: \" },\n");
    WriteKorean(scratch, "Alpha", alpha.View());
    Sync(root);

    const StringView args[] = {root.View(), "--invariants"};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandFailed);
    const StringView err = captured.err.View();
    CHECK(err.StartsWith(
        "Engine/Plugins/Tools/Zed/Source/ZedMod/Zed.cpp:1:10: error: text key 'Zed.Name' differs "
        "from 'zed.name' only in letter case\n"
        "Core/Source/Runtime/Alpha/Private/Alpha.cpp:2:10: error: text key 'zed.name' differs "
        "from 'Zed.Name' only in letter case\n"
        "Engine/Plugins/Tools/Zed/Source/ZedMod/Zed.cpp:2:10: error: text key 'Other.Name' must "
        "start with the plugin name 'Zed.'\n"
        "Core/Source/Runtime/Alpha/Private/Alpha.cpp:4:10: warning: text 'Alpha.Colon' looks like "
        "a sentence fragment: the source ends with white space; write whole sentences and put "
        "values in arguments\n"
        "Core/Source/Runtime/Alpha/Private/Alpha.cpp:5:10: warning: text 'Alpha.Dash' looks like "
        "a sentence fragment: the source has no letters or digits; write whole sentences and put "
        "values in arguments\n"
        "Core/Source/Runtime/Alpha/Private/Alpha.cpp:9:10: warning: text 'Alpha.Label' looks like "
        "a sentence fragment: the source ends with white space; write whole sentences and put "
        "values in arguments\n"
        "Core/Source/Runtime/Alpha/Private/Alpha.cpp:3:10: warning: text 'Alpha.Okay' has the "
        "same source as the common text 'Common.Ok'; use CommonText\n",
        StringComparison::CaseSensitive));
    CHECK(err.Contains("Engine/Content/Localization/ko/Alpha.json5:",
                       StringComparison::CaseSensitive));
    CHECK(err.Contains(": error: text 'Alpha.Hello' uses argument 'Nom' that the source text does "
                       "not have",
                       StringComparison::CaseSensitive));
    CHECK(err.Contains(": warning: text 'Alpha.Hello' does not use argument 'Name' of the source "
                       "text",
                       StringComparison::CaseSensitive));
    CHECK(err.Contains(": warning: text 'Alpha.Colon' was edited on an old source and is not "
                       "accepted; check it against the new source and run text-accept\n",
                       StringComparison::CaseSensitive));
    CHECK(!err.Contains("'Alpha.Count' looks like", StringComparison::CaseSensitive));
    CHECK(!err.Contains("'Alpha.Brace' looks like", StringComparison::CaseSensitive));
    CHECK(!err.Contains("'Alpha.Okay' was edited", StringComparison::CaseSensitive));
    CHECK(!err.Contains("not match the code", StringComparison::CaseSensitive));
    CHECK(err.EndsWith("text-check: 4 errors, 6 warnings\n", StringComparison::CaseSensitive));
    CHECK(captured.out.View() ==
          "text-check ko: 11 texts, current 0, stale 1, new 8, unaccepted 1, rejected 1, "
          "waived 0\n"
          "Core/Source/Runtime/Alpha/Private/Alpha.cpp:7:10: invariant \"i\\\"d\\tz\"\n"
          "Core/Source/Runtime/Alpha/Private/Alpha.cpp:11:10: invariant \"\u2022\"\n"
          "Core/Source/Runtime/Alpha/Private/Alpha.cpp:12:10: invariant "
          "\"a\u2026\\n\u00B7\"\n");
    if (!err.EndsWith("text-check: 4 errors, 6 warnings\n", StringComparison::CaseSensitive)) {
        Show(captured);
    }
}

// 인자 자리를 따옴표로 인용한 원문(LZ20)은 키마다 첫 자리에 오류다: 닫지 않은 인용, 공백과 형식이
// 있는 자리, case 본문과 태그 안도 본다. 따옴표를 보이는 `''{Name}''`, 중괄호만 인용한 것, 이름
// 문법 밖의 글자는 아니다.
TEST(TextCheckCommand_ReportsQuotedArguments) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp",
                  "auto a = Loc(\"Alpha.Quoted\", \"Curve '{Name}' of {Owner}\");\n"
                  "auto b = Loc(\"Alpha.Open\", \"Curve '{Name} is missing\");\n"
                  "auto c = Loc(\"Alpha.Typed\", \"Total '{ Count , number}'\");\n"
                  "auto d = Loc(\"Alpha.Case\", "
                  "\"{Count, plural, one {'{Name}' is used} other {# are used}}\");\n"
                  "auto e = Loc(\"Alpha.Tag\", \"Open <b>'{Path}'</b> now\");\n"
                  "auto f = Loc(\"Alpha.Quoted\", \"Curve '{Name}' of {Owner}\");\n"
                  "auto g = Loc(\"Alpha.Marks\", \"Curve ''{Name}''\");\n"
                  "auto h = Loc(\"Alpha.Shown\", \"Write '{'Name'}' here\");\n"
                  "auto i = Loc(\"Alpha.Brace\", \"Type '{' first\");\n"
                  "auto j = Loc(\"Alpha.Lower\", \"Type '{name}' first\");\n"
                  "auto k = Loc(\"Alpha.Half\", \"Type '{Name' first\");\n"
                  "auto l = Loc(\"Alpha.Under\", \"Type '{A_B}' first\");\n"
                  "auto m = Loc(\"Alpha.TagInside\", \"Delete '<b>{Name}</b>'?\");\n"
                  "auto n = Loc(\"Alpha.Link\", \"<a href=\\\"'{Url}'\\\">Open</a>\");\n");
    const String root = RootArgument(scratch);
    Sync(root);

    const StringView args[] = {root.View()};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandFailed);
    const StringView err = captured.err.View();
    CHECK(err.Contains("Core/Source/Runtime/Alpha/Private/Alpha.cpp:1:10: error: text "
                       "'Alpha.Quoted' quotes the argument 'Name', so its value is not shown "
                       "there; remove the single quotes, or double them ('') to show quotation "
                       "marks\n",
                       StringComparison::CaseSensitive));
    CHECK(err.Contains("Alpha.cpp:2:10: error: text 'Alpha.Open' quotes the argument 'Name'",
                       StringComparison::CaseSensitive));
    CHECK(err.Contains("Alpha.cpp:3:10: error: text 'Alpha.Typed' quotes the argument 'Count'",
                       StringComparison::CaseSensitive));
    CHECK(err.Contains("Alpha.cpp:4:10: error: text 'Alpha.Case' quotes the argument 'Name'",
                       StringComparison::CaseSensitive));
    CHECK(err.Contains("Alpha.cpp:5:10: error: text 'Alpha.Tag' quotes the argument 'Path'",
                       StringComparison::CaseSensitive));
    CHECK(err.Contains("Alpha.cpp:14:10: error: text 'Alpha.Link' quotes the argument 'Url'",
                       StringComparison::CaseSensitive));
    CHECK(err.EndsWith("text-check: 6 errors, 0 warnings\n", StringComparison::CaseSensitive));
    if (!err.EndsWith("text-check: 6 errors, 0 warnings\n", StringComparison::CaseSensitive)) {
        Show(captured);
    }
}

// lexer 오류가 있으면 번역 파일을 코드와 비교하지 않는다(빠진 호출이 없어진 키처럼 보이므로). 그때
// 이름이 정규화한 태그가 아닌 언어 폴더는 동기화 진단 대신 text-check가 경고한다.
TEST(TextCheckCommand_ScanErrorsSkipTheComparison) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    const String root = RootArgument(scratch);
    Sync(root);
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp", "auto b = Loc(name, \"x\");\n");
    scratch.MakeFolder("Engine/Content/Localization/ko_KR");
    // 의사 culture 폴더도 경고하고 건너뛴다(LZ4d1).
    scratch.MakeFolder("Engine/Content/Localization/en-XA");
    const StringView args[] = {root.View()};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandFailed);
    constexpr StringView skipped =
        "Core/Source/Runtime/Alpha/Private/Alpha.cpp:1:14: error: argument 1 (key) of Loc is not "
        "a string literal\n"
        "text-check: the translation files were not compared with the code because of the "
        "errors above\n"
        "Engine/Content/Localization/ko_KR: warning: the folder name is not a normalized culture "
        "tag; it is not checked (and not read at run time)\n"
        "Engine/Content/Localization/en-XA: warning: the folder is a pseudo culture; pseudo text "
        "is generated from the source text, so it is not checked (and not read at run time)\n"
        "text-check: 1 errors, 2 warnings\n";
    CHECK(captured.err.View() == skipped);
    if (captured.err.View() != skipped) {
        Show(captured);
    }

    // 비교하면 경고는 동기화 진단 하나다(text-check가 되풀이하지 않는다).
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp",
                  "auto a = Loc(\"Alpha.Hello\", \"Hello {Name}\");\n"
                  "auto b = Loc(\"Alpha.Bye\", \"Bye\");\n");
    CapturedOutput compared;
    CHECK(RunCheck(Span<const StringView>(args), compared) == TextCheckCommandSuccess);
    CHECK(compared.err.View() ==
          "Engine/Content/Localization/en-XA: warning: the folder is a pseudo culture; pseudo text "
          "is generated from the source text, so it is not synchronized (and not read at run "
          "time)\n"
          "Engine/Content/Localization/ko_KR: warning: the folder name is not a normalized culture "
          "tag; it is not synchronized (and not read at run time)\n"
          "text-check: 0 errors, 2 warnings\n");
}

// 언어 파일 진단과 셈: 두 파일의 같은 키(키마다 rejected 하나), 원문에 없는 키, 낡지 않은 확정 전
// 항목(경고 없이 unaccepted). 원문 언어 파일의 진단은 언어가 여럿이어도 한 번이다.
TEST(TextCheckCommand_CultureFileDiagnostics) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    const String root = RootArgument(scratch);
    Sync(root);
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    alpha.Append(
        "    \"Alpha.Hello\": { text: \"안녕 {Name}\", translatedFrom: \"Hello {Name}\" },\n");
    WriteKorean(scratch, "Alpha", alpha.View());
    StringBuilder<1024> ui(TextAllocator());
    ui.Append("    \"Common.Ok\": { state: \"new\" },\n");
    AppendAccepted(ui, "Alpha.Bye", "안녕히", "Bye");
    AppendAccepted(ui, "Gone.Key", "사라짐", "Gone");
    WriteKorean(scratch, "Ui", ui.View());

    const StringView args[] = {root.View(), "--cultures=ko"};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandFailed);
    const StringView err = captured.err.View();
    CHECK(err.Contains("error: text 'Alpha.Bye' is also in", StringComparison::CaseSensitive));
    CHECK(err.Contains("error: text 'Gone.Key' is not in the source language files\n",
                       StringComparison::CaseSensitive));
    CHECK(!err.Contains("was edited on an old source", StringComparison::CaseSensitive));
    constexpr StringView counts =
        "text-check ko: 3 texts, current 0, stale 0, new 2, unaccepted 1, rejected 2, waived 0\n";
    CHECK(captured.out.View() == counts);
    if (captured.out.View() != counts) {
        Show(captured);
    }

    // 원문 언어 파일의 필드 거부는 언어마다 다시 읽어도 한 번만 내고 센다.
    CommandScratch source;
    MakeCleanRepository(source);
    const String sourceRoot = RootArgument(source);
    Sync(sourceRoot);
    source.Write("Engine/Content/Localization/en/Ui.json5",
                 "{ format: 1, culture: \"en\", domain: \"Ui\", texts: { \"Common.Ok\": { source: "
                 "\"OK\", bogus: 1 } } }\n");
    // 언어 폴더가 없는 언어 둘이라 언어 파일 진단은 없다.
    const StringView twoCultures[] = {sourceRoot.View(), "--cultures=fr,ja"};
    CapturedOutput once;
    CHECK(RunCheck(Span<const StringView>(twoCultures), once) == TextCheckCommandFailed);
    const StringView field = "error: text 'Common.Ok' has unknown field 'bogus'";
    const StringView onceErr = once.err.View();
    const usize first = onceErr.Find(field, StringComparison::CaseSensitive);
    CHECK(first != IndexNone);
    CHECK(first == IndexNone || onceErr.SliceBytes(first + 1, onceErr.ByteCount() - first - 1)
                                        .Find(field, StringComparison::CaseSensitive) == IndexNone);
    CHECK(onceErr.EndsWith("text-check: 2 errors, 0 warnings\n", StringComparison::CaseSensitive));
    if (!onceErr.EndsWith("text-check: 2 errors, 0 warnings\n", StringComparison::CaseSensitive)) {
        Show(once);
    }
}

// 원문 언어 파일 둘의 같은 키 다른 원문(AlreadyExists)은 오류 한 줄이고 나머지 언어를 읽지 않는다.
// 비교를 건너뛰었으면(lexer 오류) 다시 돌리라고 안내한다.
TEST(TextCheckCommand_SourceFilesThatCannotMerge) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    scratch.Write("Proj/Source/Game/Game.Build.cs", "// rules\n");
    scratch.Write("Proj/Source/Game/Game.cpp", "auto g = Loc(\"Game.Start\", \"Start\");\n");
    const String root = RootArgument(scratch);
    const String project = RootArgument(scratch, "--project=", "Proj");
    const StringView syncArgs[] = {root.View(), project.View(), SyncDate};
    CapturedOutput synced;
    CommandletOutput output{&CapturedOutput::Write, &synced};
    auto ran = RunTextSyncCommand(nullptr, Span<const StringView>(syncArgs), output);
    CHECK(ran && ran.Value() == TextSyncCommandSuccess);
    scratch.Write("Proj/Content/Localization/en/Game.json5",
                  "{ format: 1, culture: \"en\", domain: \"Game\", texts: { \"Game.Start\": { "
                  "source: \"Start\" }, \"Common.Ok\": { source: \"Okay\" } } }\n");

    const StringView args[] = {root.View(), project.View(), "--cultures=ja,ko"};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandFailed);
    constexpr StringView merged = "text-check: error: the source language files could not be "
                                  "merged; see the errors above\n";
    const StringView err = captured.err.View();
    const usize first = err.Find(merged, StringComparison::CaseSensitive);
    CHECK(first != IndexNone);
    CHECK(first == IndexNone ||
          err.SliceBytes(first + 1, err.ByteCount() - first - 1)
                  .Find(merged, StringComparison::CaseSensitive) == IndexNone);
    CHECK(err.Contains("Content/Localization/en/Game.json5: error: the file does not match the "
                       "code; run text-sync\n",
                       StringComparison::CaseSensitive));
    CHECK(captured.out.View().IsEmpty());
    CHECK(err.EndsWith("text-check: 2 errors, 0 warnings\n", StringComparison::CaseSensitive));
    if (!err.EndsWith("text-check: 2 errors, 0 warnings\n", StringComparison::CaseSensitive)) {
        Show(captured);
    }

    scratch.Write("Proj/Source/Game/Bad.cpp", "auto b = Loc(name, \"x\");\n");
    CapturedOutput scanned;
    CHECK(RunCheck(Span<const StringView>(args), scanned) == TextCheckCommandFailed);
    CHECK(scanned.err.View().EndsWith(
        "text-check: error: the source language files could not be merged; fix the errors "
        "above and run text-check again to see the conflicting texts\n"
        "text-check: 2 errors, 0 warnings\n",
        StringComparison::CaseSensitive));
}

// 진단 상한을 넘은 언어 파일 진단은 한 줄로 알리고 끝줄 개수에 센다.
TEST(TextCheckCommand_OmittedDiagnosticsAreCounted) {
    constexpr usize Extra = 6;
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    const String root = RootArgument(scratch);
    Sync(root);
    StringBuilder<1024> ui(TextAllocator());
    ui.Append("    \"Common.Ok\": { state: \"new\" },\n");
    for (usize index = 0; index < MaxTextCatalogDiagnostics + Extra; ++index) {
        ui.Append("    \"Gone.K")
            .AppendFormat("{}", index)
            .Append("\": { text: \"x\", translatedFrom: \"x\" },\n");
    }

    CHECK(ui.Status());
    WriteKorean(scratch, "Ui", ui.View());
    const StringView args[] = {root.View()};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandFailed);
    const StringView err = captured.err.View();
    CHECK(err.Contains("text-check ko: 6 more translation file diagnostics are not shown\n",
                       StringComparison::CaseSensitive));

    // 끝줄 오류 수는 낸 오류 줄과 생략한 6개(원문에 없는 키 — 모두 오류)의 합이다.
    usize shown = 0;
    for (usize at = err.Find(": error: ", StringComparison::CaseSensitive); at != IndexNone;) {
        ++shown;
        const usize next = at + 1;
        const usize found = err.SliceBytes(next, err.ByteCount() - next)
                                .Find(": error: ", StringComparison::CaseSensitive);
        at = found == IndexNone ? IndexNone : next + found;
    }

    StringBuilder<64> last(TextAllocator());
    last.AppendFormat("text-check: {} errors, 0 warnings\n", shown + Extra);
    CHECK(last.Status());
    CHECK(shown > MaxTextCatalogDiagnostics);
    CHECK(err.EndsWith(last.View(), StringComparison::CaseSensitive));
    CHECK(captured.out.View() == "text-check ko: 3 texts, current 0, stale 0, new 3, unaccepted 0, "
                                 "rejected 1030, waived 0\n");
}

// 플러그인 기술자가 틀리면(식별자가 아닌 이름) 이유와 함께 오류다.
TEST(TextCheckCommand_BrokenPluginDescriptorIsAnError) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    Sync(RootArgument(scratch));
    scratch.Write("Engine/Plugins/Tools/My-Plugin/My-Plugin.rocksplugin", PluginDescriptorText);
    scratch.Write("Engine/Plugins/Tools/My-Plugin/Source/MyMod/MyMod.Build.cs", "// rules\n");
    scratch.Write("Engine/Plugins/Tools/My-Plugin/Source/MyMod/My.cpp",
                  "auto a = Loc(\"Mine.A\", \"A\");\nauto b = Loc(\"Mine.B\", \"B\");\n");
    const String root = RootArgument(scratch);
    const StringView args[] = {root.View(), "--cultures=ko"};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandFailed);
    CHECK(captured.err.View().StartsWith(
        "Engine/Plugins/Tools/My-Plugin/My-Plugin.rocksplugin: error: descriptor name "
        "'My-Plugin' must be an identifier (letters, digits, '_').\n",
        StringComparison::CaseSensitive));
}

TEST(TextCheckCommand_UsageErrors) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    const String root = RootArgument(scratch);
    const String noEngine = RootArgument(scratch, "--root=", "Core");
    const StringView unknown[] = {root.View(), "--assets"};
    const StringView source[] = {root.View(), "--cultures=EN"};
    const StringView pseudo[] = {root.View(), "--cultures=ko,en-XA"};
    const StringView twiceTag[] = {root.View(), "--cultures=ko,KO"};
    const StringView emptyTag[] = {root.View(), "--cultures=ko,"};
    const StringView badTag[] = {root.View(), "--cultures=k!"};
    const StringView emptyValue[] = {root.View(), "--cultures="};
    const StringView culturesTwice[] = {root.View(), "--cultures=ko", "--cultures=ja"};
    const StringView invariantsTwice[] = {root.View(), "--invariants", "--invariants"};
    const StringView rootTwice[] = {root.View(), root.View()};
    const StringView missingEngine[] = {noEngine.View()};
    const Span<const StringView> cases[] = {
        Span<const StringView>(unknown),       Span<const StringView>(source),
        Span<const StringView>(twiceTag),      Span<const StringView>(emptyTag),
        Span<const StringView>(badTag),        Span<const StringView>(emptyValue),
        Span<const StringView>(culturesTwice), Span<const StringView>(invariantsTwice),
        Span<const StringView>(rootTwice),     Span<const StringView>(missingEngine),
        Span<const StringView>(pseudo)};
    for (const Span<const StringView> args : cases) {
        CapturedOutput captured;
        CHECK(RunCheck(args, captured) == TextCheckCommandUsage);
        CHECK(captured.out.View().IsEmpty());
        CHECK(captured.err.View().Contains("usage: text-check"));
    }
}

// 저장소의 번역 파일과 코드 문구에 오류가 없다(CI 문 — 경고는 알리기만 한다).
TEST(TextCheckCommand_RepositoryHasNoErrors) {
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(), captured) == TextCheckCommandSuccess);
    CHECK(captured.err.View().Contains("text-check: 0 errors, ", StringComparison::CaseSensitive));
    if (!captured.err.View().Contains("text-check: 0 errors, ", StringComparison::CaseSensitive)) {
        Show(captured);
    }
}

} // namespace text_check_command_tests_file
