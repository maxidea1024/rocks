#include "TextCheckTestSupport.h"

#include <Localization/CodeTextId.h>

// text-check --strict와 Waivers.json5(Docs/Design/Localization 7.7절 "LZ3i 구현 규칙" —
// `--strict`와 Waivers, 10.3절 "text-check --strict·Waivers(LZ3i3)"): 출시 문의 오류와 통과, 승인한
// 경고는 조용함, 원문이나 번역문이 바뀌면 승인이 풀림, 승인이 드는 범위(플러그인 루트·언어),
// Waivers 파일·항목 오류, 두 자리의 같은 승인, 안 쓰이는 승인의 이유.
using namespace rocks;

namespace text_check_strict_tests_file {

using namespace rocks::texttooltest;
using namespace rocks::textchecktest;

namespace {

constexpr StringView KoreanFolder = "Engine/Content/Localization/ko";
constexpr StringView JapaneseFolder = "Engine/Content/Localization/ja";
constexpr StringView ZedKoreanFolder = "Engine/Plugins/Tools/Zed/Content/Localization/ko";

// 진단 상한(MaxTextCatalogDiagnostics)을 넘기려고 쓰는 틀린 승인 키 수다.
constexpr usize OverflowWaiverExtra = 6;
constexpr usize OverflowWaiverKeys = MaxTextCatalogDiagnostics + OverflowWaiverExtra;

// 원문의 revision 16진수 16자다(Waivers의 sourceRevision — 도구와 따로 계산한다).
String RevisionOf(StringView source) {
    StringBuilder<32> hex(TextAllocator());
    hex.AppendFormat("{:016x}", CodeTextSourceRevision(source));
    CHECK(hex.Status());
    String text(TextAllocator());
    CHECK(text.TryAssign(hex.View()));
    return text;
}

// 번역문의 확정 해시 8자다(Waivers의 translation).
String HashOf(StringView text) {
    String hash(TextAllocator());
    CHECK(hash.TryAssign(TextAcceptanceHash(text).View()));
    return hash;
}

// 승인 하나의 JSON5 조각이다(`"<키>": { "<종류>": { … } }`).
String WaiverEntry(StringView key, StringView kind, StringView revision, StringView translation,
                   StringView reason) {
    StringBuilder<256> entry(TextAllocator());
    entry.Append("    \"")
        .Append(key)
        .Append("\": { \"")
        .Append(kind)
        .Append("\": { sourceRevision: \"")
        .Append(revision)
        .Append("\", translation: \"")
        .Append(translation)
        .Append("\", reason: \"")
        .Append(reason)
        .Append("\" } },\n");
    CHECK(entry.Status());
    String text(TextAllocator());
    CHECK(text.TryAssign(entry.View()));
    return text;
}

// Alpha.Hello("Hello {Name}" → "안녕")의 missing-argument 경고를 끄는 승인이다.
String HelloWaiver() {
    return WaiverEntry("Alpha.Hello", "missing-argument", RevisionOf("Hello {Name}").View(),
                       HashOf("안녕").View(), "the name is shown above");
}

// folder(언어 폴더)에 Waivers.json5를 쓴다.
void WriteWaivers(const CommandScratch& scratch, StringView folder, StringView culture,
                  StringView entries) {
    StringBuilder<256> path(TextAllocator());
    path.Append(folder).Append("/Waivers.json5");
    StringBuilder<4096> file(TextAllocator());
    file.Append("{\n  format: 1,\n  culture: \"")
        .Append(culture)
        .Append("\",\n  waivers: {\n")
        .Append(entries)
        .Append("  },\n}\n");
    CHECK(path.Status());
    CHECK(file.Status());
    scratch.Write(path.View(), file.View());
}

// 경고 하나(Alpha.Hello missing-argument), 확정 전 하나(Alpha.Bye), 번역 없는 하나(Common.Ok)인
// ko 저장소 꼴이다.
void MakeKoreanRepository(const CommandScratch& scratch, const String& root) {
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Hello", "안녕", "Hello {Name}");
    alpha.Append("    \"Alpha.Bye\": { text: \"잘 가\", translatedFrom: \"Bye\" },\n");
    WriteKorean(scratch, "Alpha", alpha.View());
    Sync(root);
}

// 플러그인 Zed(키 Zed.Name)와 그 ko 폴더다.
void MakeZedPlugin(const CommandScratch& scratch) {
    scratch.Write("Engine/Plugins/Tools/Zed/Zed.rocksplugin", PluginDescriptorText);
    scratch.Write("Engine/Plugins/Tools/Zed/Source/ZedMod/ZedMod.Build.cs", "// rules\n");
    scratch.Write("Engine/Plugins/Tools/Zed/Source/ZedMod/Zed.cpp",
                  "auto z = Loc(\"Zed.Name\", \"Zed\");\n");
    scratch.MakeFolder(ZedKoreanFolder);
}

// 줄마다 출력에 있는지 본다(없는 줄은 보여 준다).
void ExpectLines(StringView err, Span<const StringView> lines) {
    for (const StringView line : lines) {
        CHECK(err.Contains(line, StringComparison::CaseSensitive));
        if (!err.Contains(line, StringComparison::CaseSensitive)) {
            printf("missing: %.*s\n", static_cast<int>(line.ByteCount()), line.Data());
        }
    }
}

// 끝줄을 본다(다르면 출력 전체를 보여 준다).
void ExpectEnd(const CapturedOutput& captured, StringView end) {
    CHECK(captured.err.View().EndsWith(end, StringComparison::CaseSensitive));
    if (!captured.err.View().EndsWith(end, StringComparison::CaseSensitive)) {
        Show(captured);
    }
}

} // namespace

// --strict가 없으면 언어 경고는 경고이고 확정 전 항목(낡지 않음)은 조용하다. --strict면 승인하지
// 않은 경고(승인 예시와 함께), 확정 전 항목, 번역 없는 문구, 낡은 번역이 오류다.
TEST(TextCheckStrict_ReleaseGateErrors) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeKoreanRepository(scratch, root);

    const StringView args[] = {root.View()};
    CapturedOutput relaxed;
    CHECK(RunCheck(Span<const StringView>(args), relaxed) == TextCheckCommandSuccess);
    CHECK(relaxed.out.View() == "text-check ko: 3 texts, current 1, stale 0, new 1, unaccepted 1, "
                                "rejected 0, waived 0\n");
    CHECK(relaxed.err.View().Contains(": warning: text 'Alpha.Hello' does not use argument "
                                      "'Name' of the source text\n",
                                      StringComparison::CaseSensitive));
    ExpectEnd(relaxed, "text-check: 0 errors, 1 warnings\n");

    const StringView strictArgs[] = {root.View(), "--strict"};
    CapturedOutput strict;
    CHECK(RunCheck(Span<const StringView>(strictArgs), strict) == TextCheckCommandFailed);
    StringBuilder<512> hint(TextAllocator());
    hint.Append(": error: text 'Alpha.Hello' does not use argument 'Name' of the source text; "
                "waive it in ko/Waivers.json5: \"Alpha.Hello\": { \"missing-argument\": { "
                "sourceRevision: \"")
        .Append(RevisionOf("Hello {Name}").View())
        .Append("\", translation: \"")
        .Append(HashOf("안녕").View())
        .Append("\", reason: \"...\" } }\n");
    CHECK(hint.Status());
    const StringView lines[] = {
        hint.View(),
        ": error: text 'Alpha.Bye' is not accepted; check it and run text-accept\n",
        "text-check ko: error: 1 texts have no ko translation\n",
    };
    ExpectLines(strict.err.View(), Span<const StringView>(lines));
    CHECK(!strict.err.View().Contains("are stale", StringComparison::CaseSensitive));
    ExpectEnd(strict, "text-check: 3 errors, 0 warnings\n");

    // 낡은 번역은 언어마다 한 줄이다.
    scratch.Write("Engine/Source/Runtime/Ui/Private/Ui.cpp",
                  "auto o = Loc(\"Common.Ok\", \"OK\");\n");
    StringBuilder<512> ui(TextAllocator());
    AppendAccepted(ui, "Common.Ok", "확인", "Okay");
    WriteKorean(scratch, "Ui", ui.View());
    Sync(root);
    CapturedOutput stale;
    CHECK(RunCheck(Span<const StringView>(strictArgs), stale) == TextCheckCommandFailed);
    CHECK(stale.err.View().Contains("text-check ko: error: 1 ko translations are stale\n",
                                    StringComparison::CaseSensitive));
    CHECK(!stale.err.View().Contains("texts have no ko translation",
                                     StringComparison::CaseSensitive));
}

// --strict는 text-sync가 붙인 확인 요청(state: needs-review)인 확정 항목과 낡은 원문 위에서 고친
// 확정 전 항목을 오류로 낸다. --strict가 없으면 needs-review는 조용하다.
TEST(TextCheckStrict_NeedsReviewAndOldEdits) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    alpha
        .Append("    \"Alpha.Bye\": { text: \"잘 가\", translatedFrom: \"Bye\", state: "
                "\"needs-review\", accepted: \"")
        .Append(HashOf("잘 가").View())
        .Append("\" },\n");
    WriteKorean(scratch, "Alpha", alpha.View());
    StringBuilder<512> ui(TextAllocator());
    AppendAccepted(ui, "Common.Ok", "확인", "OK");
    WriteKorean(scratch, "Ui", ui.View());
    Sync(root);

    const StringView args[] = {root.View()};
    CapturedOutput relaxed;
    CHECK(RunCheck(Span<const StringView>(args), relaxed) == TextCheckCommandSuccess);
    CHECK(relaxed.out.View() == "text-check ko: 3 texts, current 3, stale 0, new 0, unaccepted 0, "
                                "rejected 0, waived 0\n");
    ExpectEnd(relaxed, "text-check: 0 errors, 0 warnings\n");

    const StringView strictArgs[] = {root.View(), "--strict"};
    CapturedOutput review;
    CHECK(RunCheck(Span<const StringView>(strictArgs), review) == TextCheckCommandFailed);
    CHECK(review.err.View().Contains("Engine/Content/Localization/ko/Alpha.json5:",
                                     StringComparison::CaseSensitive));
    CHECK(review.err.View().Contains(": error: text 'Alpha.Bye' needs review (state: "
                                     "needs-review); check it and run text-accept\n",
                                     StringComparison::CaseSensitive));
    ExpectEnd(review, "text-check: 1 errors, 0 warnings\n");

    alpha.Clear();
    AppendAccepted(alpha, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    alpha.Append("    \"Alpha.Bye\": { text: \"잘 가요\", translatedFrom: \"Old Bye\" },\n");
    WriteKorean(scratch, "Alpha", alpha.View());
    Sync(root);
    CapturedOutput old;
    CHECK(RunCheck(Span<const StringView>(strictArgs), old) == TextCheckCommandFailed);
    CHECK(old.err.View().Contains(": error: text 'Alpha.Bye' was edited on an old source and is "
                                  "not accepted; check it against the new source and run "
                                  "text-accept\n",
                                  StringComparison::CaseSensitive));
    ExpectEnd(old, "text-check: 1 errors, 0 warnings\n");
}

// 도구 모듈만 쓰는 문구는 게임에 쿠킹되지 않아 --strict의 언어 몫 규칙을 받지 않는다(번역 없음·
// 낡음·확정 전·needs-review·승인하지 않은 경고). 개수 줄에는 든다. 게임 모듈이 같은 키를 쓰면 그
// 문구는 게임 문구라 다시 출시 문에 든다.
TEST(TextCheckStrict_ToolTextsAreNotGated) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    scratch.Write("Engine/Source/Editor/Panel/Panel.Build.cs", "// rules\n");
    scratch.Write("Engine/Source/Editor/Panel/Panel.cpp",
                  "auto a = Loc(\"Panel.New\", \"New\");\n"
                  "auto b = Loc(\"Panel.Edit\", \"Edit\");\n"
                  "auto c = Loc(\"Panel.Hint\", \"Hint {Name}\");\n"
                  "auto d = Loc(\"Panel.Old\", \"Old\");\n"
                  "auto e = Loc(\"Panel.Review\", \"Review\");\n");
    Sync(root);
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    WriteKorean(scratch, "Alpha", alpha.View());
    StringBuilder<512> ui(TextAllocator());
    AppendAccepted(ui, "Common.Ok", "확인", "OK");
    WriteKorean(scratch, "Ui", ui.View());
    StringBuilder<1024> panel(TextAllocator());
    AppendAccepted(panel, "Panel.Hint", "도움말", "Hint {Name}");
    AppendAccepted(panel, "Panel.Old", "옛것", "Older");
    panel
        .Append("    \"Panel.Edit\": { text: \"편집\", translatedFrom: \"Edit\" },\n"
                "    \"Panel.Review\": { text: \"검토\", translatedFrom: \"Review\", state: "
                "\"needs-review\", accepted: \"")
        .Append(HashOf("검토").View())
        .Append("\" },\n");
    WriteKorean(scratch, "Panel", panel.View());
    Sync(root);

    const StringView strictArgs[] = {root.View(), "--strict"};
    CapturedOutput pass;
    CHECK(RunCheck(Span<const StringView>(strictArgs), pass) == TextCheckCommandSuccess);
    CHECK(pass.out.View() == "text-check ko: 8 texts, current 5, stale 1, new 1, unaccepted 1, "
                             "rejected 0, waived 0\n");
    CHECK(pass.err.View().Contains(": warning: text 'Panel.Hint' does not use argument 'Name' of "
                                   "the source text\n",
                                   StringComparison::CaseSensitive));
    ExpectEnd(pass, "text-check: 0 errors, 1 warnings\n");

    scratch.Write("Engine/Source/Runtime/Ui/Private/Ui.cpp",
                  "auto o = Loc(\"Common.Ok\", \"OK\");\n"
                  "auto n = Loc(\"Panel.New\", \"New\");\n"
                  "auto d = Loc(\"Panel.Old\", \"Old\");\n");
    Sync(root);
    CapturedOutput gated;
    CHECK(RunCheck(Span<const StringView>(strictArgs), gated) == TextCheckCommandFailed);
    const StringView lines[] = {
        "text-check ko: error: 1 texts have no ko translation\n",
        "text-check ko: error: 1 ko translations are stale\n",
    };
    ExpectLines(gated.err.View(), Span<const StringView>(lines));
    ExpectEnd(gated, "text-check: 2 errors, 1 warnings\n");
}

// 모두 확정했고 경고를 승인했으면 --strict가 통과한다. 코드 문구 경고(문장 조각)는 --strict에서도
// 경고다. 승인은 --strict 없이도 경고를 끄고 waived로 센다. 번역문을 고치면 같은 경고가 있어도
// 승인이 풀린다.
TEST(TextCheckStrict_StrictPassAndTranslationChange) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp",
                  "auto a = Loc(\"Alpha.Hello\", \"Hello {Name}\");\n"
                  "auto b = Loc(\"Alpha.Bye\", \"Bye\");\n"
                  "auto c = Loc(\"Alpha.Tail\", \"Name: \");\n");
    Sync(root);
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Hello", "안녕", "Hello {Name}");
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    AppendAccepted(alpha, "Alpha.Tail", "이름: ", "Name: ");
    WriteKorean(scratch, "Alpha", alpha.View());
    StringBuilder<512> ui(TextAllocator());
    AppendAccepted(ui, "Common.Ok", "확인", "OK");
    WriteKorean(scratch, "Ui", ui.View());
    Sync(root);
    WriteWaivers(scratch, KoreanFolder, "ko", HelloWaiver().View());

    const StringView strictArgs[] = {root.View(), "--strict"};
    CapturedOutput pass;
    CHECK(RunCheck(Span<const StringView>(strictArgs), pass) == TextCheckCommandSuccess);
    CHECK(pass.out.View() == "text-check ko: 4 texts, current 4, stale 0, new 0, unaccepted 0, "
                             "rejected 0, waived 1\n");
    CHECK(pass.err.View().Contains(": warning: text 'Alpha.Tail' looks like a sentence fragment",
                                   StringComparison::CaseSensitive));
    CHECK(!pass.err.View().Contains("'Alpha.Hello'", StringComparison::CaseSensitive));
    ExpectEnd(pass, "text-check: 0 errors, 1 warnings\n");

    const StringView args[] = {root.View()};
    CapturedOutput relaxed;
    CHECK(RunCheck(Span<const StringView>(args), relaxed) == TextCheckCommandSuccess);
    CHECK(relaxed.out.View() == pass.out.View());
    ExpectEnd(relaxed, "text-check: 0 errors, 1 warnings\n");

    // 번역문을 고치면(같은 경고가 남아도) 승인이 풀린다.
    alpha.Clear();
    AppendAccepted(alpha, "Alpha.Hello", "안녕하세요", "Hello {Name}");
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    AppendAccepted(alpha, "Alpha.Tail", "이름: ", "Name: ");
    WriteKorean(scratch, "Alpha", alpha.View());
    Sync(root);
    CapturedOutput changed;
    CHECK(RunCheck(Span<const StringView>(args), changed) == TextCheckCommandSuccess);
    const StringView changedLines[] = {
        ": warning: text 'Alpha.Hello' does not use argument 'Name' of the source text\n",
        "Engine/Content/Localization/ko/Waivers.json5:5:",
        ": warning: the waiver for 'Alpha.Hello' missing-argument no longer applies (the "
        "translation has changed since it was waived)\n",
    };
    ExpectLines(changed.err.View(), Span<const StringView>(changedLines));
    CHECK(changed.out.View() == "text-check ko: 4 texts, current 4, stale 0, new 0, unaccepted 0, "
                                "rejected 0, waived 0\n");
    ExpectEnd(changed, "text-check: 0 errors, 3 warnings\n");

    CapturedOutput strictChanged;
    CHECK(RunCheck(Span<const StringView>(strictArgs), strictChanged) == TextCheckCommandFailed);
    StringBuilder<64> translation(TextAllocator());
    translation.Append("translation: \"").Append(HashOf("안녕하세요").View()).Append("\"");
    CHECK(translation.Status());
    CHECK(strictChanged.err.View().Contains(translation.View(), StringComparison::CaseSensitive));
    ExpectEnd(strictChanged, "text-check: 1 errors, 2 warnings\n");
}

// 플러그인 루트의 Waivers도 그 키(어느 루트의 키든)에 든다. 다른 언어의 Waivers는 그 언어에만 든다.
// 원문 revision이 다른 승인은 경고를 끄지 않는다.
TEST(TextCheckStrict_WaiverScope) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeZedPlugin(scratch);
    scratch.MakeFolder(JapaneseFolder);
    MakeKoreanRepository(scratch, root);
    // culture는 정규화해 폴더와 비교한다("KO"도 ko다).
    WriteWaivers(scratch, ZedKoreanFolder, "KO", HelloWaiver().View());
    WriteWaivers(scratch, JapaneseFolder, "ja", HelloWaiver().View());

    const StringView args[] = {root.View()};
    CapturedOutput scoped;
    CHECK(RunCheck(Span<const StringView>(args), scoped) == TextCheckCommandSuccess);
    CHECK(scoped.out.View().Contains("text-check ko: 4 texts, current 1, stale 0, new 2, "
                                     "unaccepted 1, rejected 0, waived 1\n",
                                     StringComparison::CaseSensitive));
    CHECK(scoped.out.View().Contains("text-check ja: 4 texts, current 0, stale 0, new 4, "
                                     "unaccepted 0, rejected 0, waived 0\n",
                                     StringComparison::CaseSensitive));
    const StringView scopedLines[] = {
        "Engine/Content/Localization/ja/Waivers.json5:5:",
        ": warning: the waiver for 'Alpha.Hello' missing-argument no longer applies (the "
        "translation was not checked (no translation))\n",
    };
    ExpectLines(scoped.err.View(), Span<const StringView>(scopedLines));
    CHECK(!scoped.err.View().Contains("does not use argument", StringComparison::CaseSensitive));
    ExpectEnd(scoped, "text-check: 0 errors, 1 warnings\n");

    // 원문 revision이 다르면 경고가 그대로 나오고 승인은 안 쓰인다.
    WriteWaivers(scratch, ZedKoreanFolder, "ko",
                 WaiverEntry("Alpha.Hello", "missing-argument", RevisionOf("Hello").View(),
                             HashOf("안녕").View(), "old source")
                     .View());
    const StringView koArgs[] = {root.View(), "--cultures=ko"};
    CapturedOutput mismatch;
    CHECK(RunCheck(Span<const StringView>(koArgs), mismatch) == TextCheckCommandSuccess);
    const StringView mismatchLines[] = {
        ": warning: text 'Alpha.Hello' does not use argument 'Name' of the source text\n",
        "Engine/Plugins/Tools/Zed/Content/Localization/ko/Waivers.json5:5:",
        ": warning: the waiver for 'Alpha.Hello' missing-argument no longer applies (the source "
        "text has changed since it was waived)\n",
    };
    ExpectLines(mismatch.err.View(), Span<const StringView>(mismatchLines));
    ExpectEnd(mismatch, "text-check: 0 errors, 2 warnings\n");
}

// 안 쓰인 승인의 이유는 7.7절 순서대로 처음 맞는 것이다.
TEST(TextCheckStrict_UnusedWaiverReasons) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeKoreanRepository(scratch, root);
    String entries(TextAllocator());
    const String revision = RevisionOf("Hello {Name}");
    const String parts[] = {
        WaiverEntry("Gone.Key", "whitespace", revision.View(), HashOf("x").View(), "gone"),
        WaiverEntry("Common.Ok", "whitespace", RevisionOf("OK").View(), HashOf("x").View(),
                    "not translated"),
        WaiverEntry("Alpha.Bye", "whitespace", RevisionOf("Bye").View(), HashOf("잘 가").View(),
                    "spacing"),
    };
    for (const String& part : parts) {
        CHECK(entries.TryAppend(part.View()));
    }

    // Alpha.Hello는 한 키에 둘: revision이 다름, 번역문 해시가 다름.
    StringBuilder<512> hello(TextAllocator());
    hello.Append("    \"Alpha.Hello\": { \"missing-argument\": { sourceRevision: \"")
        .Append(RevisionOf("Hello").View())
        .Append("\", translation: \"")
        .Append(HashOf("안녕").View())
        .Append("\", reason: \"r\" }, \"whitespace\": { sourceRevision: \"")
        .Append(revision.View())
        .Append("\", translation: \"")
        .Append(HashOf("다른").View())
        .Append("\", reason: \"r\" } },\n");
    CHECK(hello.Status());
    CHECK(entries.TryAppend(hello.View()));
    WriteWaivers(scratch, KoreanFolder, "ko", entries.View());

    const StringView args[] = {root.View()};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandSuccess);
    const StringView lines[] = {
        "warning: the waiver for 'Gone.Key' whitespace no longer applies (the key is not in the "
        "source language files)\n",
        "warning: the waiver for 'Common.Ok' whitespace no longer applies (the translation was "
        "not checked (no translation))\n",
        "warning: the waiver for 'Alpha.Bye' whitespace no longer applies (the translation no "
        "longer has this warning)\n",
        "warning: the waiver for 'Alpha.Hello' missing-argument no longer applies (the source "
        "text has changed since it was waived)\n",
        "warning: the waiver for 'Alpha.Hello' whitespace no longer applies (the translation has "
        "changed since it was waived)\n",
    };
    ExpectLines(captured.err.View(), Span<const StringView>(lines));
    ExpectEnd(captured, "text-check: 0 errors, 6 warnings\n");

    // 검사하지 않은 항목은 그 상태를 적는다: 거부(text가 문자열 아님), 낡음, 중복(두 언어 파일).
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Hello", "안녕", "Hello {Name}");
    alpha.Append("    \"Alpha.Bye\": { text: 5, translatedFrom: \"Bye\" },\n");
    WriteKorean(scratch, "Alpha", alpha.View());
    StringBuilder<1024> ui(TextAllocator());
    AppendAccepted(ui, "Alpha.Hello", "안녕", "Hello {Name}");
    AppendAccepted(ui, "Common.Ok", "확인", "Okay");
    WriteKorean(scratch, "Ui", ui.View());
    String statuses(TextAllocator());
    const String statusParts[] = {
        WaiverEntry("Alpha.Bye", "whitespace", RevisionOf("Bye").View(), HashOf("x").View(),
                    "rejected"),
        WaiverEntry("Common.Ok", "whitespace", RevisionOf("OK").View(), HashOf("확인").View(),
                    "stale"),
        HelloWaiver(),
    };
    for (const String& part : statusParts) {
        CHECK(statuses.TryAppend(part.View()));
    }

    WriteWaivers(scratch, KoreanFolder, "ko", statuses.View());
    CapturedOutput unchecked;
    CHECK(RunCheck(Span<const StringView>(args), unchecked) == TextCheckCommandFailed);
    const StringView uncheckedLines[] = {
        "warning: the waiver for 'Alpha.Bye' whitespace no longer applies (the translation was "
        "not checked (rejected))\n",
        "warning: the waiver for 'Common.Ok' whitespace no longer applies (the translation was "
        "not checked (stale))\n",
        "warning: the waiver for 'Alpha.Hello' missing-argument no longer applies (the "
        "translation was not checked (duplicate))\n",
    };
    ExpectLines(unchecked.err.View(), Span<const StringView>(uncheckedLines));

    // 원문 항목이 필드 검사에서 거부되면 그것이 이유다 — 그 키의 언어 항목도 거부됐어도(손으로
    // 고친 원문 파일 — 비교도 오류다).
    const StringView english = "Engine/Content/Localization/en/Alpha.json5";
    String bytes = scratch.Read(english);
    auto replaced = bytes.TryReplace("\"source\": \"Bye\"", "\"note\": \"Bye\"",
                                     StringComparison::CaseSensitive);
    CHECK(replaced);
    CHECK(replaced && replaced.Value() == 1);
    scratch.Write(english, bytes.View());
    CapturedOutput rejected;
    CHECK(RunCheck(Span<const StringView>(args), rejected) == TextCheckCommandFailed);
    CHECK(rejected.err.View().Contains("warning: the waiver for 'Alpha.Bye' whitespace no longer "
                                       "applies (the source entry was rejected)\n",
                                       StringComparison::CaseSensitive));
}

// waived는 문구 수다: 한 항목의 경고 둘(missing-argument·whitespace)을 승인해도 1이다.
TEST(TextCheckStrict_WaivedCountsTexts) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Hello", "안녕 ", "Hello {Name}");
    alpha.Append("    \"Alpha.Bye\": { text: \"잘 가\", translatedFrom: \"Bye\" },\n");
    WriteKorean(scratch, "Alpha", alpha.View());
    Sync(root);

    const StringView args[] = {root.View()};
    CapturedOutput open;
    CHECK(RunCheck(Span<const StringView>(args), open) == TextCheckCommandSuccess);
    ExpectEnd(open, "text-check: 0 errors, 2 warnings\n");

    const String revision = RevisionOf("Hello {Name}");
    const String hash = HashOf("안녕 ");
    StringBuilder<512> entries(TextAllocator());
    entries.Append("    \"Alpha.Hello\": { \"missing-argument\": { sourceRevision: \"")
        .Append(revision.View())
        .Append("\", translation: \"")
        .Append(hash.View())
        .Append("\", reason: \"name\" }, \"whitespace\": { sourceRevision: \"")
        .Append(revision.View())
        .Append("\", translation: \"")
        .Append(hash.View())
        .Append("\", reason: \"spacing\" } },\n");
    CHECK(entries.Status());
    WriteWaivers(scratch, KoreanFolder, "ko", entries.View());
    CapturedOutput waived;
    CHECK(RunCheck(Span<const StringView>(args), waived) == TextCheckCommandSuccess);
    CHECK(waived.out.View() == "text-check ko: 3 texts, current 1, stale 0, new 1, unaccepted 1, "
                               "rejected 0, waived 1\n");
    ExpectEnd(waived, "text-check: 0 errors, 0 warnings\n");
}

// Waivers 항목 오류: 거부 종류, 모르는 종류, 틀린 revision(길이·대문자·문자열 아님), 틀린
// translation, 빈 이유·문자열 아닌 이유, 다른 필드, 없는 필드, 빈 종류 객체, 객체가 아닌 키·종류
// 항목, 키 문법, 두 루트의 같은 승인(오류 난 사본도 센다). 오류 난 항목은 쓰지 않는다.
TEST(TextCheckStrict_WaiverEntryErrors) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeZedPlugin(scratch);
    MakeKoreanRepository(scratch, root);
    const String hello = RevisionOf("Hello {Name}");
    const String bye = RevisionOf("Bye");
    const String ok = RevisionOf("OK");
    const String hash = HashOf("x");

    StringBuilder<4096> entries(TextAllocator());
    entries.Append("    \"Alpha.Hello\": { \"unknown-argument\": { sourceRevision: \"")
        .Append(hello.View())
        .Append("\", translation: \"")
        .Append(hash.View())
        .Append("\", reason: \"x\" } },\n    \"Alpha.Bye\": { \"no-such\": { sourceRevision: \"")
        .Append(bye.View())
        .Append("\", translation: \"")
        .Append(hash.View())
        .Append(
            "\", reason: \"x\" }, \"whitespace\": { sourceRevision: \"abcdef\", translation: \"")
        .Append(hash.View())
        .Append("\", reason: \"x\" }, \"untranslated-copy\": { sourceRevision: "
                "\"ABCDEF0123456789\", translation: \"")
        .Append(hash.View())
        .Append("\", reason: \"x\" }, \"missing-argument\": { sourceRevision: 5, translation: \"")
        .Append(hash.View())
        .Append("\", reason: \"x\" } },\n    \"Common.Ok\": { \"whitespace\": { sourceRevision: \"")
        .Append(ok.View())
        .Append("\", translation: \"")
        .Append(hash.View())
        .Append("\", reason: \" \\t\" }, \"untranslated-copy\": { sourceRevision: \"")
        .Append(ok.View())
        .Append("\", translation: \"")
        .Append(hash.View())
        .Append("\", reason: \"r\", extra: 1 }, \"missing-argument\": { sourceRevision: \"")
        .Append(ok.View())
        .Append("\", translation: \"ABCD1234\", reason: \"r\" }, \"josa-outside-korean\": { "
                "sourceRevision: \"")
        .Append(ok.View())
        .Append("\", translation: \"")
        .Append(hash.View())
        .Append("\", reason: 5 } },\n    \"Alpha.Hash\": { \"whitespace\": { sourceRevision: \"")
        .Append(hello.View())
        .Append("\", translation: \"abc\", reason: \"r\" }, \"untranslated-copy\": { "
                "sourceRevision: \"")
        .Append(hello.View())
        .Append("\", translation: 5, reason: \"r\" }, \"missing-argument\": { sourceRevision: \"")
        .Append(hello.View())
        .Append("\", translation: \"")
        .Append(hash.View())
        .Append("\" } },\n"
                "    \"Alpha.Gone\": { \"whitespace\": { reason: \"only a reason\" } },\n"
                "    \"Alpha.Empty\": { },\n"
                "    \"Alpha.Odd\": { \"whitespace\": 3 },\n"
                "    \"bad key!\": { },\n"
                "    \"Gone.Obj\": 5,\n")
        .Append(
            WaiverEntry("Zed.Name", "missing-argument", RevisionOf("Zed").View(), hash.View(), " ")
                .View());
    CHECK(entries.Status());
    WriteWaivers(scratch, KoreanFolder, "ko", entries.View());
    WriteWaivers(
        scratch, ZedKoreanFolder, "ko",
        WaiverEntry("Zed.Name", "missing-argument", RevisionOf("Zed").View(), hash.View(), "both")
            .View());

    const StringView args[] = {root.View(), "--cultures=ko"};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandFailed);
    const StringView lines[] = {
        "error: the waiver of 'Alpha.Hello' names 'unknown-argument', an error; errors cannot be "
        "waived\n",
        "error: the waiver of 'Alpha.Bye' names an unknown finding 'no-such'\n",
        "error: the waiver of 'Alpha.Bye' whitespace needs 'sourceRevision' as 16 lowercase "
        "hexadecimal digits\n",
        "error: the waiver of 'Alpha.Bye' untranslated-copy needs 'sourceRevision' as 16 "
        "lowercase hexadecimal digits\n",
        "error: the waiver of 'Alpha.Bye' missing-argument needs 'sourceRevision' as 16 "
        "lowercase hexadecimal digits\n",
        "error: the waiver of 'Common.Ok' whitespace needs a 'reason' with words\n",
        "error: the waiver of 'Common.Ok' untranslated-copy has unknown field 'extra'\n",
        "error: the waiver of 'Common.Ok' missing-argument needs 'translation' as 8 lowercase "
        "hexadecimal digits\n",
        "error: the waiver of 'Common.Ok' josa-outside-korean needs a 'reason' with words\n",
        "error: the waiver of 'Alpha.Hash' whitespace needs 'translation' as 8 lowercase "
        "hexadecimal digits\n",
        "error: the waiver of 'Alpha.Hash' untranslated-copy needs 'translation' as 8 lowercase "
        "hexadecimal digits\n",
        "error: the waiver of 'Alpha.Hash' missing-argument has no 'reason'\n",
        "error: the waiver of 'Alpha.Gone' whitespace has no 'sourceRevision'\n",
        "error: the waiver of 'Alpha.Gone' whitespace has no 'translation'\n",
        "error: the waivers of 'Alpha.Empty' name no finding kind; remove the key or name a "
        "warning\n",
        "error: the waiver of 'Alpha.Odd' whitespace must be an object with 'sourceRevision', "
        "'translation' and 'reason'\n",
        "error: the waiver key 'bad key!' is not a text key\n",
        "error: the waivers of 'Gone.Obj' must be an object of finding kinds\n",
        "error: the waiver of 'Zed.Name' missing-argument needs a 'reason' with words\n",
        "Engine/Content/Localization/ko/Waivers.json5:",
        "error: the waiver of 'Zed.Name' missing-argument is in 2 Waivers.json5 places; none of "
        "them is used\n",
        "Engine/Plugins/Tools/Zed/Content/Localization/ko/Waivers.json5:",
    };
    ExpectLines(captured.err.View(), Span<const StringView>(lines));

    // 오류가 난 항목과 두 자리의 승인은 쓰지 않으니 Alpha.Hello 경고도 그대로이고 승인된 것은 없다.
    CHECK(captured.err.View().Contains(": warning: text 'Alpha.Hello' does not use argument 'Name'",
                                       StringComparison::CaseSensitive));
    CHECK(captured.out.View() == "text-check ko: 4 texts, current 1, stale 0, new 2, unaccepted 1, "
                                 "rejected 0, waived 0\n");
    ExpectEnd(captured, "text-check: 21 errors, 1 warnings\n");

    // 두 자리 진단은 루트 순이다(엔진 루트의 사본이 먼저).
    const StringView err = captured.err.View();
    const usize twice = err.Find("is in 2 Waivers.json5 places", StringComparison::CaseSensitive);
    REQUIRE(twice != IndexNone);
    usize lineStart = twice;
    while (lineStart > 0 && err.Data()[lineStart - 1] != '\n') {
        --lineStart;
    }

    CHECK(err.SliceBytes(lineStart, twice - lineStart)
              .StartsWith("Engine/Content/Localization/ko/Waivers.json5:",
                          StringComparison::CaseSensitive));
}

// Waivers 파일 오류: 머리(format·culture·waivers·다른 필드·없는 필드), JSON5 문법, 최상위가 객체
// 아님. 파일 전체를 쓰지 않는다.
TEST(TextCheckStrict_WaiverFileErrors) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeZedPlugin(scratch);
    MakeKoreanRepository(scratch, root);
    scratch.Write("Engine/Content/Localization/ko/Waivers.json5",
                  "{ format: 2, culture: \"ja\", waivers: [], note: 1 }\n");
    scratch.Write("Engine/Plugins/Tools/Zed/Content/Localization/ko/Waivers.json5",
                  "{ culture: \"ko\" }\n");

    const StringView args[] = {root.View(), "--cultures=ko"};
    CapturedOutput header;
    CHECK(RunCheck(Span<const StringView>(args), header) == TextCheckCommandFailed);
    const StringView headerErrors[] = {
        "error: unknown file field 'note'\n",
        "error: 'format' must be 1\n",
        "error: 'culture' must be the folder culture 'ko'\n",
        "error: 'waivers' must be an object of text keys\n",
        "error: missing file field 'format'\n",
        "error: missing file field 'waivers'\n",
    };
    ExpectLines(header.err.View(), Span<const StringView>(headerErrors));
    ExpectEnd(header, "text-check: 6 errors, 1 warnings\n");

    scratch.Write("Engine/Content/Localization/ko/Waivers.json5", "{ format: 1, \n");
    scratch.Write("Engine/Plugins/Tools/Zed/Content/Localization/ko/Waivers.json5", "[1]\n");
    CapturedOutput syntax;
    CHECK(RunCheck(Span<const StringView>(args), syntax) == TextCheckCommandFailed);
    const StringView syntaxErrors[] = {
        "Engine/Content/Localization/ko/Waivers.json5:",
        ": error: invalid JSON5: ",
        "Engine/Plugins/Tools/Zed/Content/Localization/ko/Waivers.json5:1:1: error: a waiver file "
        "must be an object with 'format', 'culture' and 'waivers'\n",
    };
    ExpectLines(syntax.err.View(), Span<const StringView>(syntaxErrors));
    ExpectEnd(syntax, "text-check: 2 errors, 1 warnings\n");

    // format은 정수 1이어야 한다(1.0·"1"은 아니다).
    scratch.Write("Engine/Content/Localization/ko/Waivers.json5",
                  "{ format: 1.0, culture: \"ko\", waivers: {} }\n");
    scratch.Write("Engine/Plugins/Tools/Zed/Content/Localization/ko/Waivers.json5",
                  "{ format: \"1\", culture: \"ko\", waivers: {} }\n");
    CapturedOutput format;
    CHECK(RunCheck(Span<const StringView>(args), format) == TextCheckCommandFailed);
    const StringView formatErrors[] = {
        "Engine/Content/Localization/ko/Waivers.json5:1:11: error: 'format' must be 1\n",
        "Engine/Plugins/Tools/Zed/Content/Localization/ko/Waivers.json5:1:11: error: 'format' "
        "must be 1\n",
    };
    ExpectLines(format.err.View(), Span<const StringView>(formatErrors));
    ExpectEnd(format, "text-check: 2 errors, 1 warnings\n");
}

// 진단 상한을 넘은 승인 진단은 한 줄로 알리고 오류 수에 센다.
TEST(TextCheckStrict_WaiverDiagnosticCap) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeKoreanRepository(scratch, root);
    StringBuilder<4096> entries(TextAllocator());
    for (usize index = 0; index < OverflowWaiverKeys; ++index) {
        entries.AppendFormat("    \"Bad{}!\": {{ }},\n", index);
    }

    CHECK(entries.Status());
    WriteWaivers(scratch, KoreanFolder, "ko", entries.View());
    const StringView args[] = {root.View()};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandFailed);
    StringBuilder<64> omitted(TextAllocator());
    omitted.AppendFormat("text-check ko: {} more waiver diagnostics are not shown\n",
                         OverflowWaiverExtra);
    CHECK(omitted.Status());
    CHECK(captured.err.View().Contains(omitted.View(), StringComparison::CaseSensitive));
    StringBuilder<64> end(TextAllocator());
    end.AppendFormat("text-check: {} errors, 1 warnings\n", OverflowWaiverKeys);
    CHECK(end.Status());
    ExpectEnd(captured, end.View());
}

// Waivers 파일을 읽지 못하면(IO 오류) 그 경로와 함께 실패한다.
TEST(TextCheckStrict_WaiverReadFailureNamesPath) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeKoreanRepository(scratch, root);
    scratch.MakeFolder("Engine/Content/Localization/ko/Waivers.json5");
    const StringView args[] = {root.View()};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandFailed);
    CHECK(captured.err.View().Contains("text-check: failed (", StringComparison::CaseSensitive));
    CHECK(captured.err.View().EndsWith("Engine/Content/Localization/ko/Waivers.json5\n",
                                       StringComparison::CaseSensitive));
    if (!captured.err.View().EndsWith("Engine/Content/Localization/ko/Waivers.json5\n",
                                      StringComparison::CaseSensitive)) {
        Show(captured);
    }
}

TEST(TextCheckStrict_StrictTwiceIsUsage) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    const String root = RootArgument(scratch);
    const StringView args[] = {root.View(), "--strict", "--strict"};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandUsage);
    CHECK(captured.err.View().Contains("--strict is given twice"));
    CHECK(captured.err.View().Contains("[--strict]"));
}

} // namespace text_check_strict_tests_file
