#include "TextCheckTestSupport.h"

#include <LocalizationTools/TextStatusCommandlet.h>

// text-status(Docs/Design/Localization 7.7절 "LZ3i 구현 규칙" — text-status, 10.3절
// "text-status(LZ3i5)"): 분류 여섯(거부·발견 오류·중복은 rejected, needs-review는 translated,
// reviewed), 단어 수(복수 case·태그·인자 이름·인용 따옴표·`It''s`·`don’t`, 셀 수 없는 원문),
// 표·CSV, 언어 고르기·여럿·없음, 원문 언어 파일 진단은 한 번, 진단 상한 줄, 원문 합치기 실패, 폴더
// 깊이 초과, 사용법 오류.
using namespace rocks;

namespace text_status_command_tests_file {

using namespace rocks::texttooltest;
using namespace rocks::textchecktest;

namespace {

// 사용법 시험 한 번의 인자 수 상한이다(--root와 둘).
constexpr usize StatusUsageArgsCapacity = 3;

// 진단 상한을 넘기는 수와, 폴더 깊이 한도(32)를 넘기는 중첩 수다.
constexpr usize StatusExtraDiagnostics = 6;
constexpr usize StatusDeepFolders = 40;

// text-status를 부르고 종료 코드를 돌려준다.
int32 RunStatus(Span<const StringView> args, CapturedOutput& captured) {
    CommandletOutput output{&CapturedOutput::Write, &captured};
    auto ran = RunTextStatusCommand(nullptr, args, output);
    CHECK(ran);
    return ran ? ran.Value() : -1;
}

// 표준 출력이 golden과 같은지 본다(다르면 출력 전체를 보여 준다).
void ExpectOut(const CapturedOutput& captured, StringView golden) {
    CHECK(captured.out.View() == golden);
    if (captured.out.View() != golden) {
        Show(captured);
    }
}

// 분류 여섯과 단어 수를 모두 쓰는 저장소다. 원문(단어 수):
//   Alpha.Hello "Hello {Name}"(1) — reviewed
//   Alpha.Bye "Bye"(1) — translated
//   Alpha.Files 복수 case 둘(2 — `#`·인자 이름은 세지 않음) — 확정 전(unaccepted)
//   Alpha.Quote "It''s '{'done'}' <b>now</> don’t"(4 — 인용 따옴표·태그·`’`) — 번역 없음(new)
//   Beta.Go "Go home"(2) — 낡음(stale)
//   Beta.Stop "Stop"(1) — 발견 오류(rejected)
//   Beta.Twin "Twin"(1) — 두 파일(duplicate, rejected)
//   Beta.Bad "Bad"(1) — 필드 검사 거부(text가 수 — rejected)
//   Common.Ok "OK"(1) — needs-review(translated)
// 원문에 없는 Gone.Key 언어 항목은 세지 않는다.
void MakeMixedRepository(const CommandScratch& scratch, const String& root) {
    const StringView rules = "// rules\n";
    scratch.MakeFolder("Engine/Content/Localization/ko");
    scratch.Write("Core/Source/Runtime/Alpha/Alpha.Build.cs", rules);
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp",
                  "auto a = Loc(\"Alpha.Hello\", \"Hello {Name}\");\n"
                  "auto b = Loc(\"Alpha.Bye\", \"Bye\");\n"
                  "auto c = Loc(\"Alpha.Files\", \"{Count, plural, one {# file} other {# "
                  "files}}\");\n"
                  "auto d = Loc(\"Alpha.Quote\", \"It''s '{'done'}' <b>now</> don’t\");\n");
    scratch.Write("Engine/Source/Runtime/Beta/Beta.Build.cs", rules);
    scratch.Write("Engine/Source/Runtime/Beta/Private/Beta.cpp",
                  "auto g = Loc(\"Beta.Go\", \"Go home\");\n"
                  "auto s = Loc(\"Beta.Stop\", \"Stop\");\n"
                  "auto t = Loc(\"Beta.Twin\", \"Twin\");\n"
                  "auto x = Loc(\"Beta.Bad\", \"Bad\");\n");
    scratch.Write("Engine/Source/Runtime/Ui/Ui.Build.cs", rules);
    scratch.Write("Engine/Source/Runtime/Ui/Private/Ui.cpp",
                  "auto o = Loc(\"Common.Ok\", \"OK\");\n");
    Sync(root);

    StringBuilder<1024> alpha(TextAllocator());
    alpha
        .Append("    \"Alpha.Hello\": { text: \"안녕 {Name}\", translatedFrom: \"Hello {Name}\", "
                "state: \"reviewed\", accepted: \"")
        .Append(TextAcceptanceHash("안녕 {Name}").View())
        .Append("\" },\n");
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    alpha.Append("    \"Alpha.Files\": { text: \"{Count, plural, other {파일 #개}}\", "
                 "translatedFrom: \"{Count, plural, one {# file} other {# files}}\" },\n"
                 "    \"Gone.Key\": { text: \"x\", translatedFrom: \"x\" },\n");
    WriteKorean(scratch, "Alpha", alpha.View());

    StringBuilder<1024> beta(TextAllocator());
    AppendAccepted(beta, "Beta.Go", "집에 가", "Go away");
    beta.Append("    \"Beta.Stop\": { text: \"멈춤 {Nom}\", translatedFrom: \"Stop\" },\n");
    AppendAccepted(beta, "Beta.Twin", "쌍둥이", "Twin");
    beta.Append("    \"Beta.Bad\": { text: 5, translatedFrom: \"Bad\" },\n");
    WriteKorean(scratch, "Beta", beta.View());

    StringBuilder<1024> ui(TextAllocator());
    ui.Append(
          "    \"Common.Ok\": { text: \"확인\", translatedFrom: \"OK\", state: \"needs-review\", "
          "accepted: \"")
        .Append(TextAcceptanceHash("확인").View())
        .Append("\" },\n");
    AppendAccepted(ui, "Beta.Twin", "쌍둥이", "Twin");
    WriteKorean(scratch, "Ui", ui.View());
}

} // namespace

// 표: 영역 byte 순, 합계 줄, 왼쪽 정렬 영역·오른쪽 정렬 수. 분류 여섯이 전체를 나눈다.
TEST(TextStatus_TableGolden) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeMixedRepository(scratch, root);

    const StringView args[] = {root.View()};
    CapturedOutput captured;
    CHECK(RunStatus(Span<const StringView>(args), captured) == TextStatusCommandSuccess);
    ExpectOut(
        captured,
        "text-status ko\n"
        "area     total  translated  reviewed  stale  unaccepted  new  rejected  words  todo\n"
        "Alpha        4           1         1      0           1    1         0      8     6\n"
        "Beta         4           0         0      1           0    0         3      5     5\n"
        "Common       1           1         0      0           0    0         0      1     0\n"
        "(total)      9           2         1      1           1    1         3     14    11\n");
    // 원문에 없는 키는 읽기 진단(오류)으로만 나온다.
    CHECK(captured.err.View().Contains("Gone.Key", StringComparison::CaseSensitive));
}

// CSV: 머리 한 번, 언어·영역마다 한 줄과 합계 줄.
TEST(TextStatus_CsvGolden) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeMixedRepository(scratch, root);

    const StringView args[] = {root.View(), "--format=csv", "--culture=ko"};
    CapturedOutput captured;
    CHECK(RunStatus(Span<const StringView>(args), captured) == TextStatusCommandSuccess);
    ExpectOut(captured,
              "culture,area,total,translated,reviewed,stale,unaccepted,new,rejected,words,todo\n"
              "ko,Alpha,4,1,1,0,1,1,0,8,6\n"
              "ko,Beta,4,0,0,1,0,0,3,5,5\n"
              "ko,Common,1,1,0,0,0,0,0,1,0\n"
              "ko,(total),9,2,1,1,1,1,3,14,11\n");
}

// 언어 폴더 전부(태그 순, 표 사이 빈 줄)이고 정규화한 태그가 아닌 폴더는 경고한다. 원문 언어
// 파일 진단은 언어마다 다시 읽어도 한 번만 낸다.
TEST(TextStatus_EveryCultureFolder) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    scratch.MakeFolder("Engine/Content/Localization/ja");
    scratch.MakeFolder("Engine/Content/Localization/ko_KR");
    scratch.MakeFolder("Engine/Content/Localization/en-XA");
    const StringView english = "Engine/Content/Localization/en/Alpha.json5";
    String bytes = scratch.Read(english);
    auto replaced = bytes.TryReplace("\"source\": \"Bye\"", "\"note\": \"Bye\"",
                                     StringComparison::CaseSensitive);
    CHECK(replaced && replaced.Value() == 1);
    scratch.Write(english, bytes.View());

    const StringView args[] = {root.View()};
    CapturedOutput captured;
    CHECK(RunStatus(Span<const StringView>(args), captured) == TextStatusCommandSuccess);
    ExpectOut(
        captured,
        "text-status ja\n"
        "area     total  translated  reviewed  stale  unaccepted  new  rejected  words  todo\n"
        "Alpha        1           0         0      0           0    1         0      1     1\n"
        "Common       1           0         0      0           0    1         0      1     1\n"
        "(total)      2           0         0      0           0    2         0      2     2\n"
        "\n"
        "text-status ko\n"
        "area     total  translated  reviewed  stale  unaccepted  new  rejected  words  todo\n"
        "Alpha        1           0         0      0           0    1         0      1     1\n"
        "Common       1           0         0      0           0    1         0      1     1\n"
        "(total)      2           0         0      0           0    2         0      2     2\n");
    const StringView csvArgs[] = {root.View(), "--format=csv"};
    CapturedOutput csv;
    CHECK(RunStatus(Span<const StringView>(csvArgs), csv) == TextStatusCommandSuccess);
    ExpectOut(csv,
              "culture,area,total,translated,reviewed,stale,unaccepted,new,rejected,words,todo\n"
              "ja,Alpha,1,0,0,0,0,1,0,1,1\n"
              "ja,Common,1,0,0,0,0,1,0,1,1\n"
              "ja,(total),2,0,0,0,0,2,0,2,2\n"
              "ko,Alpha,1,0,0,0,0,1,0,1,1\n"
              "ko,Common,1,0,0,0,0,1,0,1,1\n"
              "ko,(total),2,0,0,0,0,2,0,2,2\n");

    const StringView err = captured.err.View();
    CHECK(err.Contains("Engine/Content/Localization/ko_KR: warning: the folder name is not a "
                       "normalized culture tag; it is not counted (and not read at run time)\n",
                       StringComparison::CaseSensitive));
    CHECK(err.Contains("Engine/Content/Localization/en-XA: warning: the folder is a pseudo "
                       "culture; pseudo text is generated from the source text, so it is not "
                       "counted (and not read at run time)\n",
                       StringComparison::CaseSensitive));
    const StringView rejected = "text 'Alpha.Bye' has no 'source'";
    const usize first = err.Find(rejected, StringComparison::CaseSensitive);
    CHECK(first != StringView::NotFound);
    CHECK(first ==
          err.Find(rejected, StringComparison::CaseSensitive, StringSearchDirection::FromEnd));
}

// --culture는 정규화하고 그 언어만 센다. 폴더가 없는 언어는 모두 new다. 언어가 하나도 없으면 표는
// 한 줄 알림, CSV는 머리만이다.
TEST(TextStatus_CultureOptionAndNoCultures) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);

    const StringView koArgs[] = {root.View(), "--culture=KO"};
    CapturedOutput ko;
    CHECK(RunStatus(Span<const StringView>(koArgs), ko) == TextStatusCommandSuccess);
    ExpectOut(
        ko,
        "text-status ko\n"
        "area     total  translated  reviewed  stale  unaccepted  new  rejected  words  todo\n"
        "Alpha        2           0         0      0           0    2         0      2     2\n"
        "Common       1           0         0      0           0    1         0      1     1\n"
        "(total)      3           0         0      0           0    3         0      3     3\n");

    const StringView frArgs[] = {root.View(), "--culture=fr", "--format=table"};
    CapturedOutput fr;
    CHECK(RunStatus(Span<const StringView>(frArgs), fr) == TextStatusCommandSuccess);
    ExpectOut(
        fr,
        "text-status fr\n"
        "area     total  translated  reviewed  stale  unaccepted  new  rejected  words  todo\n"
        "Alpha        2           0         0      0           0    2         0      2     2\n"
        "Common       1           0         0      0           0    1         0      1     1\n"
        "(total)      3           0         0      0           0    3         0      3     3\n");

    CommandScratch bare;
    const String bareRoot = RootArgument(bare);
    bare.Write("Engine/Source/Runtime/Ui/Ui.Build.cs", "// rules\n");
    bare.Write("Engine/Source/Runtime/Ui/Private/Ui.cpp", "auto o = Loc(\"Common.Ok\", \"OK\");\n");
    const StringView tableArgs[] = {bareRoot.View()};
    CapturedOutput table;
    CHECK(RunStatus(Span<const StringView>(tableArgs), table) == TextStatusCommandSuccess);
    ExpectOut(table, "text-status: no cultures to report\n");
    const StringView csvArgs[] = {bareRoot.View(), "--format=csv"};
    CapturedOutput csv;
    CHECK(RunStatus(Span<const StringView>(csvArgs), csv) == TextStatusCommandSuccess);
    ExpectOut(csv,
              "culture,area,total,translated,reviewed,stale,unaccepted,new,rejected,words,todo\n");
}

// 원문 파일 둘의 같은 키가 다른 원문이면 표를 내지 않고 종료 1이다.
TEST(TextStatus_SourceMergeFailure) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    scratch.Write("Engine/Plugins/Tools/Zed/Zed.rocksplugin", PluginDescriptorText);
    MakeCleanRepository(scratch);
    Sync(root);
    scratch.Write("Engine/Plugins/Tools/Zed/Content/Localization/en/Zed.json5",
                  "{\n  format: 1,\n  culture: \"en\",\n  domain: \"Zed\",\n  texts: {\n"
                  "    \"Alpha.Hello\": { source: \"Hi {Name}\" },\n  },\n}\n");

    const StringView args[] = {root.View()};
    CapturedOutput captured;
    CHECK(RunStatus(Span<const StringView>(args), captured) == TextStatusCommandFailed);
    CHECK(captured.out.View().IsEmpty());
    CHECK(captured.err.View().EndsWith("text-status: error: the source language files could not "
                                       "be merged; run text-check to see the conflicting texts\n",
                                       StringComparison::CaseSensitive));

    const StringView csvArgs[] = {root.View(), "--format=csv"};
    CapturedOutput csv;
    CHECK(RunStatus(Span<const StringView>(csvArgs), csv) == TextStatusCommandFailed);
    CHECK(csv.out.View().IsEmpty());
}

// 태그를 벗기면 서식이 깨지는 원문은 0 단어로 세고, 언어가 둘이어도 경고는 한 번이다.
TEST(TextStatus_UncountableWordsWarnOnce) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp",
                  "auto a = Loc(\"Alpha.Hello\", \"Hello {Name}\");\n"
                  "auto b = Loc(\"Alpha.Bye\", \"Bye\");\n"
                  "auto z = Loc(\"Alpha.Odd\", \"'<b>'{'</>'\");\n");
    scratch.MakeFolder("Engine/Content/Localization/ja");
    Sync(root);

    const StringView args[] = {root.View(), "--format=csv"};
    CapturedOutput captured;
    CHECK(RunStatus(Span<const StringView>(args), captured) == TextStatusCommandSuccess);
    ExpectOut(captured,
              "culture,area,total,translated,reviewed,stale,unaccepted,new,rejected,words,todo\n"
              "ja,Alpha,3,0,0,0,0,3,0,2,2\n"
              "ja,Common,1,0,0,0,0,1,0,1,1\n"
              "ja,(total),4,0,0,0,0,4,0,3,3\n"
              "ko,Alpha,3,0,0,0,0,3,0,2,2\n"
              "ko,Common,1,0,0,0,0,1,0,1,1\n"
              "ko,(total),4,0,0,0,0,4,0,3,3\n");
    const StringView err = captured.err.View();
    const StringView warning = ": warning: the words of text 'Alpha.Odd' cannot be counted: its "
                               "source text pattern does not parse without the rich text tags\n";
    const usize first = err.Find(warning, StringComparison::CaseSensitive);
    CHECK(first != StringView::NotFound);
    CHECK(first ==
          err.Find(warning, StringComparison::CaseSensitive, StringSearchDirection::FromEnd));
    if (first == StringView::NotFound) {
        Show(captured);
    }
}

// 진단이 상한을 넘으면 넘친 수를 한 줄로 알린다(표는 낸다).
TEST(TextStatus_DiagnosticCapLine) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<1024> unknown(TextAllocator());
    for (usize index = 0; index < MaxTextCatalogDiagnostics + StatusExtraDiagnostics; ++index) {
        unknown.Append("    \"Gone.K")
            .AppendFormat("{}", index)
            .Append("\": { text: \"x\", translatedFrom: \"x\" },\n");
    }

    CHECK(unknown.Status());
    WriteKorean(scratch, "Alpha", unknown.View());

    const StringView args[] = {root.View(), "--format=csv"};
    CapturedOutput captured;
    CHECK(RunStatus(Span<const StringView>(args), captured) == TextStatusCommandSuccess);
    CHECK(captured.out.View().EndsWith("ko,(total),3,0,0,0,0,3,0,3,3\n",
                                       StringComparison::CaseSensitive));
    CHECK(captured.err.View().EndsWith(
        "text-status ko: 6 more translation file diagnostics are not shown\n",
        StringComparison::CaseSensitive));
    if (!captured.err.View().EndsWith(" more translation file diagnostics are not shown\n",
                                      StringComparison::CaseSensitive)) {
        Show(captured);
    }
}

// 루트를 찾다 폴더가 너무 깊으면 표를 내지 않고 종료 1이다.
TEST(TextStatus_TooDeepFoldersFail) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<256> deep(TextAllocator());
    deep.Append("Engine/Plugins");
    for (usize level = 0; level < StatusDeepFolders; ++level) {
        deep.Append("/d");
    }

    CHECK(deep.Status());
    scratch.MakeFolder(deep.View());

    const StringView args[] = {root.View()};
    CapturedOutput captured;
    CHECK(RunStatus(Span<const StringView>(args), captured) == TextStatusCommandFailed);
    CHECK(captured.out.View().IsEmpty());
    CHECK(captured.err.View().Contains("folders are nested deeper than 32",
                                       StringComparison::CaseSensitive));
}

TEST(TextStatus_UsageErrors) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    const String root = RootArgument(scratch);
    struct Misuse {
        StringView first;
        StringView second;
        StringView reason;
    };
    const Misuse misuses[] = {
        {"--culture=en", "", "--culture must not name the source language en"},
        {"--culture=en-XA", "", "--culture must not name the pseudo culture en-XA"},
        {"--culture=k!", "", "--culture has an invalid culture tag"},
        {"--culture=ko", "--culture=ja", "an option is given twice"},
        {"--format=xml", "", "--format must be table or csv"},
        {"--format=csv", "--format=table", "an option is given twice"},
        {"--culture=", "", "an option has an empty value"},
        {"--cultures=ko", "", "unknown argument"},
        {"--culture", "", "unknown argument"},
    };
    for (const Misuse& misuse : misuses) {
        StringView args[StatusUsageArgsCapacity] = {root.View(), misuse.first};
        const usize count = misuse.second.IsEmpty() ? 2 : 3;
        args[2] = misuse.second;

        CapturedOutput captured;
        CHECK(RunStatus(Span<const StringView>(args, count), captured) == TextStatusCommandUsage);
        CHECK(captured.err.View().Contains(misuse.reason, StringComparison::CaseSensitive));
        CHECK(captured.err.View().Contains("usage: text-status [--culture=",
                                           StringComparison::CaseSensitive));
        if (!captured.err.View().Contains(misuse.reason, StringComparison::CaseSensitive)) {
            Show(captured);
        }
    }
}

} // namespace text_status_command_tests_file
