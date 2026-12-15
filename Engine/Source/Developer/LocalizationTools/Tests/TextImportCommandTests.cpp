#include "TextCheckTestSupport.h"

#include <LocalizationTools/TextExportCommandlet.h>
#include <LocalizationTools/TextImportCommandlet.h>

// text-import(Docs/Design/Localization 7.7절 "LZ3j 구현 규칙" — text-import, 10장 "text-import
// PO(LZ3j2)"): 미리보기·--apply, 내보낸 PO 왕복, 기준 지문(기록·보조·기준 모름·--trust-unbased),
// msgid·원문 바뀜 거부, 충돌(표기·섞인 --apply·번역 없음과 빈 번역), 검토 표지·빈 번역·
// --allow-clear·표지 없이 돌아온 낡은 번역 경고, 항목 검사, 새 항목·새 파일·언어 폴더 없는 루트,
// 항목 거부, 언어 파일 둘·통째로 거부된 언어 파일, `ko_KR` 머리, 파일 오류(읽기 음성·기록 꼴·기록에
// 없는 키), 읽기 꼴(BOM·CRLF·이어진 줄·이스케이프·옛 항목), 검사 뒤 바뀐 파일, 사용법 오류.
using namespace rocks;

namespace text_import_command_tests_file {

using namespace rocks::texttooltest;
using namespace rocks::textchecktest;

namespace {

constexpr StringView KoreanAlpha = "Engine/Content/Localization/ko/Alpha.json5";
constexpr StringView KoreanUi = "Engine/Content/Localization/ko/Ui.json5";
constexpr StringView PoName = "ko.po";
constexpr StringView ZedKoreanFolder = "Engine/Plugins/Tools/Zed/Content/Localization/ko";

// 검사용 읽기 다음 다시 읽기가 언어 파일을 여는 차례다(첫 번째는 InspectCultureFiles).
constexpr usize ImportReadBackOpen = 2;

// 사용법 시험 한 번의 인자 수 상한이다(--root 뒤).
constexpr usize ImportUsageArgsCapacity = 4;

// 조립 버퍼 크기다.
constexpr usize ImportTextBytes = 4096;

// text-import를 부르고 종료 코드를 돌려준다. files가 있으면 그 파일 시스템으로 읽고 쓴다.
int32 RunImport(Span<const StringView> args, CapturedOutput& captured,
                platform::FileSystem* files = nullptr) {
    CommandletOutput output{&CapturedOutput::Write, &captured};
    auto ran = RunTextImportCommand(files, args, output);
    CHECK(ran);
    return ran ? ran.Value() : -1;
}

// ko.po로 내보내고 내보내기 id를 돌려준다.
String ExportPo(const CommandScratch& scratch, const String& root) {
    const String out = RootArgument(scratch, "--out=", PoName);
    const StringView args[] = {root.View(), "--culture=ko", out.View(), SyncDate};
    CapturedOutput captured;
    CommandletOutput output{&CapturedOutput::Write, &captured};
    auto ran = RunTextExportCommand(nullptr, Span<const StringView>(args), output);
    CHECK(ran);
    CHECK(ran && ran.Value() == TextExportCommandSuccess);
    const StringView marker = "(export ";
    const StringView text = captured.out.View();
    const usize at = text.Find(marker, StringComparison::CaseSensitive);
    String id(TextAllocator());
    CHECK(at != StringView::NotFound);
    if (at == StringView::NotFound) {
        Show(captured);
        return id;
    }

    const usize start = at + marker.ByteCount();
    const usize end = text.Find(")", StringComparison::CaseSensitive);
    CHECK(id.TryAssign(text.SliceBytes(start, end - start)));
    return id;
}

// 파일의 from 한 곳을 to로 바꾼다(정확히 한 곳이어야 한다).
void ReplaceOnce(const CommandScratch& scratch, StringView relative, StringView from,
                 StringView to) {
    const String bytes = scratch.Read(relative);
    const StringView text = bytes.View();
    const usize at = text.Find(from, StringComparison::CaseSensitive);
    CHECK(at != StringView::NotFound);
    if (at == StringView::NotFound) {
        printf("--- not found: %.*s\n%.*s", static_cast<int>(from.ByteCount()), from.Data(),
               static_cast<int>(text.ByteCount()), text.Data());
        return;
    }

    CHECK(text.Find(from, StringComparison::CaseSensitive, StringSearchDirection::FromStart,
                    at + 1) == StringView::NotFound);
    StringBuilder<ImportTextBytes> edited(TextAllocator());
    edited.Append(text.SliceBytes(0, at))
        .Append(to)
        .Append(text.SliceBytes(at + from.ByteCount(), text.ByteCount() - at - from.ByteCount()));
    CHECK(edited.Status());
    scratch.Write(relative, edited.View());
}

// prefix로 시작하는 줄을 모두 지운다.
void RemoveLines(const CommandScratch& scratch, StringView relative, StringView prefix) {
    const String bytes = scratch.Read(relative);
    const StringView text = bytes.View();
    StringBuilder<ImportTextBytes> kept(TextAllocator());
    usize start = 0;
    while (start < text.ByteCount()) {
        usize end = start;
        while (end < text.ByteCount() && text.Data()[end] != '\n') {
            ++end;
        }

        end = end < text.ByteCount() ? end + 1 : end;
        const StringView line = text.SliceBytes(start, end - start);
        if (!line.StartsWith(prefix, StringComparison::CaseSensitive)) {
            kept.Append(line);
        }

        start = end;
    }

    CHECK(kept.Status());
    scratch.Write(relative, kept.View());
}

void Delete(const CommandScratch& scratch, StringView relative) {
    const String path = scratch.Path(relative);
    CHECK(platform::PhysicalFileSystem().Delete(path.View().Data(), path.View().ByteCount()));
}

// 끝 줄을 본다(다르면 출력 전체를 보여 준다).
void ExpectEnd(const CapturedOutput& captured, StringView end) {
    CHECK(captured.out.View().EndsWith(end, StringComparison::CaseSensitive));
    if (!captured.out.View().EndsWith(end, StringComparison::CaseSensitive)) {
        Show(captured);
    }
}

// 줄마다 text에 있는지 본다(없는 줄은 보여 준다).
void ExpectLines(StringView text, Span<const StringView> lines) {
    for (const StringView line : lines) {
        CHECK(text.Contains(line, StringComparison::CaseSensitive));
        if (!text.Contains(line, StringComparison::CaseSensitive)) {
            printf("missing: %.*s\n--- in\n%.*s", static_cast<int>(line.ByteCount()), line.Data(),
                   static_cast<int>(text.ByteCount()), text.Data());
        }
    }
}

// text-sync가 entries(언어 항목 줄들)를 domain 파일에 쓴 모양이다(가져오기가 쓴 파일과 견준다).
// 원문에 없는 항목을 하나 더 두어 text-sync가 그 파일을 다시 쓰게 한다.
String SyncedKorean(StringView domain, StringView entries) {
    CommandScratch expected;
    const String root = RootArgument(expected);
    MakeCleanRepository(expected);
    Sync(root);
    StringBuilder<ImportTextBytes> all(TextAllocator());
    all.Append(entries);
    AppendAccepted(all, "Alpha.Old", "옛", "Old");
    WriteKorean(expected, domain, all.View());
    Sync(root);
    StringBuilder<256> path(TextAllocator());
    path.Append("Engine/Content/Localization/ko/").Append(domain).Append(".json5");
    return expected.Read(path.View());
}

void ExpectFile(const CommandScratch& scratch, StringView relative, StringView expected) {
    const String actual = scratch.Read(relative);
    CHECK(actual.View() == expected);
    if (actual.View() != expected) {
        printf("--- actual\n%.*s--- expected\n%.*s", static_cast<int>(actual.View().ByteCount()),
               actual.View().Data(), static_cast<int>(expected.ByteCount()), expected.Data());
    }
}

// 확정한 Alpha.Bye("잘 가" — state는 byeState), 번역 없는 Alpha.Hello, 확정 뒤 확인 요청인
// Common.Ok("확인")인 ko 저장소 꼴이다.
void MakeImportRepository(const CommandScratch& scratch, const String& root,
                          StringView byeState = "translated") {
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<1024> alpha(TextAllocator());
    alpha.Append("    \"Alpha.Bye\": { text: \"잘 가\", translatedFrom: \"Bye\", state: \"")
        .Append(byeState)
        .Append("\", accepted: \"")
        .Append(TextAcceptanceHash("잘 가").View())
        .Append("\" },\n    \"Alpha.Hello\": { state: \"new\" },\n");
    WriteKorean(scratch, "Alpha", alpha.View());
    StringBuilder<1024> ui(TextAllocator());
    ui.Append(
          "    \"Common.Ok\": { text: \"확인\", translatedFrom: \"OK\", state: \"needs-review\", "
          "accepted: \"")
        .Append(TextAcceptanceHash("확인").View())
        .Append("\" },\n");
    WriteKorean(scratch, "Ui", ui.View());
}

constexpr StringView HelloEmpty = "msgctxt \"Alpha.Hello\"\nmsgid \"Hello {Name}\"\nmsgstr \"\"\n";
constexpr StringView HelloFilled =
    "msgctxt \"Alpha.Hello\"\nmsgid \"Hello {Name}\"\nmsgstr \"안녕 {Name}\"\n";

// 손으로 쓴 PO의 머리다(내보내기 id 없음).
constexpr StringView KoreanHeader = "msgid \"\"\nmsgstr \"\"\n\"Language: ko\\n\"\n\n";

// 확인 요청 항목 Common.Ok를 fuzzy만 지워 그대로 돌려준 경고다(7.7절 판정 12).
constexpr StringView ConfirmedOkWarning =
    ": warning: text 'Common.Ok' came back unchanged without the fuzzy flag; the old translation "
    "is confirmed for the current source\n";

} // namespace

// 내보낸 PO를 채워 돌려준다: 미리보기는 파일을 바꾸지 않고 같은 판정을 알리며, --apply는 번역을
// 쓴다(text-sync가 같은 내용으로 쓴 파일과 byte가 같다). 확인 요청 항목을 fuzzy만 지워 돌려준 것은
// 확정이다. 다음 text-check가 깨끗하다.
TEST(TextImport_PreviewThenApply) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    (void)ExportPo(scratch, root);
    ReplaceOnce(scratch, PoName, HelloEmpty, HelloFilled);
    ReplaceOnce(scratch, PoName, "#, fuzzy\n", "");
    const String alphaBefore = scratch.Read(KoreanAlpha);
    const String uiBefore = scratch.Read(KoreanUi);
    const String po = scratch.Path(PoName);

    const StringView preview[] = {root.View(), po.View(), "--culture=ko"};
    CapturedOutput previewed;
    CHECK(RunImport(Span<const StringView>(preview), previewed) == TextImportCommandSuccess);
    CHECK(previewed.out.View() ==
          "would import Alpha.Hello (Engine/Content/Localization/ko/Alpha.json5)\n"
          "would import Common.Ok (Engine/Content/Localization/ko/Ui.json5)\n"
          "text-import ko: 2 imported, 0 cleared, 1 unchanged, 0 not reviewed, 0 empty, 0 "
          "conflicts, 0 refused (preview; add --apply to write)\n");
    CHECK(previewed.err.View().EndsWith(ConfirmedOkWarning, StringComparison::CaseSensitive));
    CHECK(!previewed.err.View().Contains(": error: ", StringComparison::CaseSensitive));
    CHECK(scratch.Read(KoreanAlpha).View() == alphaBefore.View());
    CHECK(scratch.Read(KoreanUi).View() == uiBefore.View());

    const StringView apply[] = {root.View(), po.View(), "--culture=ko", "--apply"};
    CapturedOutput applied;
    CHECK(RunImport(Span<const StringView>(apply), applied) == TextImportCommandSuccess);
    CHECK(applied.out.View() ==
          "imported Alpha.Hello (Engine/Content/Localization/ko/Alpha.json5)\n"
          "imported Common.Ok (Engine/Content/Localization/ko/Ui.json5)\n"
          "text-import ko: 2 imported, 0 cleared, 1 unchanged, 0 not reviewed, 0 empty, 0 "
          "conflicts, 0 refused\n");
    CHECK(applied.err.View().EndsWith(ConfirmedOkWarning, StringComparison::CaseSensitive));
    CHECK(!applied.err.View().Contains(": error: ", StringComparison::CaseSensitive));
    if (!applied.err.View().EndsWith(ConfirmedOkWarning, StringComparison::CaseSensitive)) {
        Show(applied);
    }

    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    AppendAccepted(alpha, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    ExpectFile(scratch, KoreanAlpha, SyncedKorean("Alpha", alpha.View()).View());
    StringBuilder<1024> ui(TextAllocator());
    AppendAccepted(ui, "Common.Ok", "확인", "OK");
    ExpectFile(scratch, KoreanUi, SyncedKorean("Ui", ui.View()).View());

    const StringView checkArgs[] = {root.View()};
    CapturedOutput check;
    CHECK(RunCheck(Span<const StringView>(checkArgs), check) == TextCheckCommandSuccess);
    CHECK(check.out.View() == "text-check ko: 3 texts, current 3, stale 0, new 0, unaccepted 0, "
                              "rejected 0, waived 0\n");

    // 같은 파일을 다시 가져오면 모두 같음이다(저장소가 이미 그 번역이다).
    CapturedOutput again;
    CHECK(RunImport(Span<const StringView>(apply), again) == TextImportCommandSuccess);
    CHECK(again.out.View() == "text-import ko: 0 imported, 0 cleared, 3 unchanged, 0 not "
                              "reviewed, 0 empty, 0 conflicts, 0 refused\n");
}

// 기준 지문: 기록이 없으면 경고 뒤 항목의 rocks-base, 둘 다 없으면 거부(--trust-unbased면 지금
// 저장소가 기준).
TEST(TextImport_Bases) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    const String id = ExportPo(scratch, root);
    ReplaceOnce(scratch, PoName, HelloEmpty, HelloFilled);
    StringBuilder<256> record(TextAllocator());
    record.Append("Engine/Content/Localization/ko/Exports/").Append(id.View()).Append(".json5");
    Delete(scratch, record.View());
    const String po = scratch.Path(PoName);

    const StringView args[] = {root.View(), po.View(), "--culture=ko"};
    CapturedOutput aux;
    CHECK(RunImport(Span<const StringView>(args), aux) == TextImportCommandSuccess);
    StringBuilder<256> warning(TextAllocator());
    warning.Append("text-import: warning: the export record ")
        .Append(id.View())
        .Append(" is not in any root; using the bases in the entries\n");
    CHECK(aux.err.View() == warning.View());
    ExpectEnd(aux, "text-import ko: 1 imported, 0 cleared, 1 unchanged, 1 not reviewed, 0 empty, "
                   "0 conflicts, 0 refused (preview; add --apply to write)\n");

    RemoveLines(scratch, PoName, "#. rocks-base: ");
    CapturedOutput unbased;
    CHECK(RunImport(Span<const StringView>(args), unbased) == TextImportCommandFailed);
    const StringView lines[] = {
        ": error: text 'Alpha.Bye' has no base (not in the export record and no rocks-base "
        "comment); export again or use --trust-unbased\n",
        ": error: text 'Alpha.Hello' has no base (not in the export record and no rocks-base "
        "comment); export again or use --trust-unbased\n",
    };
    ExpectLines(unbased.err.View(), Span<const StringView>(lines));
    ExpectEnd(unbased, "text-import ko: 0 imported, 0 cleared, 0 unchanged, 1 not reviewed, 0 "
                       "empty, 0 conflicts, 2 refused (preview; add --apply to write)\n");

    const StringView trusted[] = {root.View(), po.View(), "--culture=ko", "--trust-unbased",
                                  "--apply"};
    CapturedOutput trust;
    CHECK(RunImport(Span<const StringView>(trusted), trust) == TextImportCommandSuccess);
    ExpectEnd(trust, "text-import ko: 1 imported, 0 cleared, 1 unchanged, 1 not reviewed, 0 "
                     "empty, 0 conflicts, 0 refused\n");
    CHECK(scratch.Read(KoreanAlpha)
              .View()
              .Contains("\"text\": \"안녕 {Name}\"", StringComparison::CaseSensitive));
}

// msgid를 고친 항목과 내보낸 뒤 원문이 바뀐 항목은 거부한다(옛 원문 기준 번역).
TEST(TextImport_ChangedSourceIsRefused) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    (void)ExportPo(scratch, root);
    ReplaceOnce(scratch, PoName, HelloEmpty, HelloFilled);
    ReplaceOnce(scratch, PoName, "msgid \"Bye\"\nmsgstr \"잘 가\"",
                "msgid \"Bye!\"\nmsgstr \"잘 가!\"");
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp",
                  "auto a = Loc(\"Alpha.Hello\", \"Hello there {Name}\");\n"
                  "auto b = Loc(\"Alpha.Bye\", \"Bye\");\n");
    Sync(root);
    const String before = scratch.Read(KoreanAlpha);

    const String po = scratch.Path(PoName);
    const StringView args[] = {root.View(), po.View(), "--culture=ko", "--apply"};
    CapturedOutput captured;
    CHECK(RunImport(Span<const StringView>(args), captured) == TextImportCommandFailed);
    const StringView lines[] = {
        ": error: text 'Alpha.Bye' has a msgid that was changed after the export\n",
        ": error: the source text of 'Alpha.Hello' changed after the export; export again\n",
    };
    ExpectLines(captured.err.View(), Span<const StringView>(lines));
    ExpectEnd(captured, "text-import ko: 0 imported, 0 cleared, 0 unchanged, 1 not reviewed, 0 "
                        "empty, 0 conflicts, 2 refused\n");
    CHECK(scratch.Read(KoreanAlpha).View() == before.View());
}

// 내보낸 뒤 저장소 번역이 바뀌었으면 충돌이다(두 번역문을 보인다). 충돌이 있어도 통과한 항목은
// 쓰고 종료 1이다. 가져온 번역이 저장소와 같으면 같음이다(번역 없음과 빈 msgstr도 같다).
TEST(TextImport_RepositoryChangeIsConflict) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    (void)ExportPo(scratch, root);
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Bye", "잘 가요", "Bye");
    alpha.Append("    \"Alpha.Hello\": { state: \"new\" },\n");
    WriteKorean(scratch, "Alpha", alpha.View());
    ReplaceOnce(scratch, PoName, "msgstr \"잘 가\"", "msgstr \"안녕히\"");
    ReplaceOnce(scratch, PoName, HelloEmpty, HelloFilled);

    const String po = scratch.Path(PoName);
    const StringView args[] = {root.View(), po.View(), "--culture=ko", "--apply"};
    CapturedOutput captured;
    CHECK(RunImport(Span<const StringView>(args), captured) == TextImportCommandFailed);
    const StringView lines[] = {
        ": error: text 'Alpha.Bye' was changed in the repository after the export; repository "
        "\"잘 가요\", file \"안녕히\"; edit the file to the one to keep and import again\n",
    };
    ExpectLines(captured.err.View(), Span<const StringView>(lines));
    ExpectEnd(captured, "imported Alpha.Hello (Engine/Content/Localization/ko/Alpha.json5)\n"
                        "text-import ko: 1 imported, 0 cleared, 0 unchanged, 1 not reviewed, 0 "
                        "empty, 1 conflicts, 0 refused\n");
    const String before = scratch.Read(KoreanAlpha);
    CHECK(before.View().Contains("\"text\": \"잘 가요\"", StringComparison::CaseSensitive));
    CHECK(before.View().Contains("\"text\": \"안녕 {Name}\"", StringComparison::CaseSensitive));

    // 같은 내보내기 파일을 다시 가져오면 앞서 쓴 항목도 같음이다.
    ReplaceOnce(scratch, PoName, "msgstr \"안녕히\"", "msgstr \"잘 가요\"");
    CapturedOutput same;
    CHECK(RunImport(Span<const StringView>(args), same) == TextImportCommandSuccess);
    ExpectEnd(same, "text-import ko: 0 imported, 0 cleared, 2 unchanged, 1 not reviewed, 0 "
                    "empty, 0 conflicts, 0 refused\n");
    CHECK(scratch.Read(KoreanAlpha).View() == before.View());

    // 저장소에서 번역을 지웠으면: 번역문을 가져오면 충돌((no translation)), 빈 msgstr을
    // --allow-clear로 가져오면 같음이다. 저장소 번역이 바뀌었는데 비우면 충돌((empty))이다.
    WriteKorean(scratch, "Alpha",
                "    \"Alpha.Bye\": { state: \"new\" },\n"
                "    \"Alpha.Hello\": { state: \"new\" },\n");
    const String removed = scratch.Read(KoreanAlpha);
    ReplaceOnce(scratch, PoName, HelloFilled, HelloEmpty);
    CapturedOutput missing;
    CHECK(RunImport(Span<const StringView>(args), missing) == TextImportCommandFailed);
    const StringView missingLines[] = {
        ": error: text 'Alpha.Bye' was changed in the repository after the export; repository "
        "(no translation), file \"잘 가요\"; edit the file to the one to keep and import again\n",
    };
    ExpectLines(missing.err.View(), Span<const StringView>(missingLines));

    CHECK(scratch.Read(KoreanAlpha).View() == removed.View());

    ReplaceOnce(scratch, PoName, "msgstr \"잘 가요\"", "msgstr \"\"");
    const StringView clear[] = {root.View(), po.View(), "--culture=ko", "--apply", "--allow-clear"};
    CapturedOutput bothEmpty;
    CHECK(RunImport(Span<const StringView>(clear), bothEmpty) == TextImportCommandSuccess);
    ExpectEnd(bothEmpty, "text-import ko: 0 imported, 0 cleared, 2 unchanged, 1 not reviewed, 0 "
                         "empty, 0 conflicts, 0 refused\n");
    CHECK(scratch.Read(KoreanAlpha).View() == removed.View());

    StringBuilder<1024> changed(TextAllocator());
    AppendAccepted(changed, "Alpha.Bye", "또 봐요", "Bye");
    changed.Append("    \"Alpha.Hello\": { state: \"new\" },\n");
    WriteKorean(scratch, "Alpha", changed.View());
    CapturedOutput emptied;
    CHECK(RunImport(Span<const StringView>(clear), emptied) == TextImportCommandFailed);
    const StringView emptiedLines[] = {
        ": error: text 'Alpha.Bye' was changed in the repository after the export; repository "
        "\"또 봐요\", file (empty); edit the file to the one to keep and import again\n",
    };
    ExpectLines(emptied.err.View(), Span<const StringView>(emptiedLines));
}

// 검토 표지와 빈 번역: fuzzy는 쓰지 않고, 빈 msgstr은 건드리지 않으며, 검수 끝 항목을 같은 번역으로
// 돌려주면 그대로다. --allow-clear는 빈 번역으로 저장소 번역을 지운다. 낡은 번역을 fuzzy만 지워
// 돌려주면 확정이다.
TEST(TextImport_ReviewMarksAndClear) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root, "reviewed");
    StringBuilder<1024> ui(TextAllocator());
    AppendAccepted(ui, "Common.Ok", "확인", "Old OK");
    WriteKorean(scratch, "Ui", ui.View());
    (void)ExportPo(scratch, root);
    const String alphaBefore = scratch.Read(KoreanAlpha);
    const String uiBefore = scratch.Read(KoreanUi);

    const String po = scratch.Path(PoName);
    const StringView args[] = {root.View(), po.View(), "--culture=ko", "--apply"};
    CapturedOutput kept;
    CHECK(RunImport(Span<const StringView>(args), kept) == TextImportCommandSuccess);
    CHECK(kept.out.View() == "text-import ko: 0 imported, 0 cleared, 1 unchanged, 1 not "
                             "reviewed, 1 empty, 0 conflicts, 0 refused\n");
    CHECK(scratch.Read(KoreanAlpha).View() == alphaBefore.View());
    CHECK(scratch.Read(KoreanUi).View() == uiBefore.View());

    ReplaceOnce(scratch, PoName, "msgstr \"잘 가\"", "msgstr \"\"");
    ReplaceOnce(scratch, PoName, "#, fuzzy\n", "");
    const StringView clear[] = {root.View(), po.View(), "--culture=ko", "--apply", "--allow-clear"};
    CapturedOutput cleared;
    CHECK(RunImport(Span<const StringView>(clear), cleared) == TextImportCommandSuccess);
    CHECK(cleared.out.View() ==
          "cleared Alpha.Bye (Engine/Content/Localization/ko/Alpha.json5)\n"
          "imported Common.Ok (Engine/Content/Localization/ko/Ui.json5)\n"
          "text-import ko: 1 imported, 1 cleared, 1 unchanged, 0 not reviewed, 0 empty, 0 "
          "conflicts, 0 refused\n");
    CHECK(cleared.err.View().Contains(ConfirmedOkWarning, StringComparison::CaseSensitive));
    ExpectFile(scratch, KoreanAlpha,
               SyncedKorean("Alpha", "    \"Alpha.Bye\": { state: \"new\" },\n"
                                     "    \"Alpha.Hello\": { state: \"new\" },\n")
                   .View());
    StringBuilder<1024> confirmed(TextAllocator());
    AppendAccepted(confirmed, "Common.Ok", "확인", "OK");
    ExpectFile(scratch, KoreanUi, SyncedKorean("Ui", confirmed.View()).View());
}

// 항목 검사: 오류면 거부(발견 진단), 경고는 진단 뒤 쓴다. 거부가 있어도 통과한 항목은 쓰고 종료 1.
TEST(TextImport_ItemCheckAndPartialApply) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    (void)ExportPo(scratch, root);
    ReplaceOnce(scratch, PoName, HelloEmpty,
                "msgctxt \"Alpha.Hello\"\nmsgid \"Hello {Name}\"\nmsgstr \"안녕 {Nom}\"\n");
    ReplaceOnce(scratch, PoName, "#, fuzzy\n", "");
    ReplaceOnce(scratch, PoName, "msgstr \"확인\"", "msgstr \"OK\"");
    const String alphaBefore = scratch.Read(KoreanAlpha);

    const String po = scratch.Path(PoName);
    const StringView args[] = {root.View(), po.View(), "--culture=ko", "--apply"};
    CapturedOutput captured;
    CHECK(RunImport(Span<const StringView>(args), captured) == TextImportCommandFailed);
    const StringView lines[] = {
        ": error: text 'Alpha.Hello' uses argument 'Nom' that the source text does not have\n",
        ": warning: text 'Common.Ok' ",
    };
    ExpectLines(captured.err.View(), Span<const StringView>(lines));
    ExpectEnd(captured, "imported Common.Ok (Engine/Content/Localization/ko/Ui.json5)\n"
                        "text-import ko: 1 imported, 0 cleared, 1 unchanged, 0 not reviewed, 0 "
                        "empty, 0 conflicts, 1 refused\n");
    CHECK(scratch.Read(KoreanAlpha).View() == alphaBefore.View());
    CHECK(scratch.Read(KoreanUi).View().Contains("\"text\": \"OK\"",
                                                 StringComparison::CaseSensitive));
}

// 언어 항목이 없는 키는 원문 domain의 언어 파일에 새로 쓴다(없는 파일은 만든다). 언어 폴더가 없는
// 루트의 키는 거부한다(가져오기는 언어를 더하지 않는다).
TEST(TextImport_NewEntriesAndFiles) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    scratch.Write("Engine/Plugins/Tools/Zed/Zed.rocksplugin", "{}\n");
    scratch.Write("Engine/Plugins/Tools/Zed/Source/ZedMod/ZedMod.Build.cs", "// rules\n");
    scratch.Write("Engine/Plugins/Tools/Zed/Source/ZedMod/Zed.cpp",
                  "auto z = Loc(\"Zed.Name\", \"Zed\");\n");
    MakeCleanRepository(scratch);
    Sync(root);
    Delete(scratch, KoreanAlpha);
    (void)ExportPo(scratch, root);
    ReplaceOnce(scratch, PoName, HelloEmpty, HelloFilled);
    ReplaceOnce(scratch, PoName, "msgid \"Bye\"\nmsgstr \"\"", "msgid \"Bye\"\nmsgstr \"잘 가\"");
    ReplaceOnce(scratch, PoName, "msgid \"Zed\"\nmsgstr \"\"", "msgid \"Zed\"\nmsgstr \"제드\"");

    const String po = scratch.Path(PoName);
    const StringView args[] = {root.View(), po.View(), "--culture=ko", "--apply"};
    CapturedOutput captured;
    CHECK(RunImport(Span<const StringView>(args), captured) == TextImportCommandFailed);
    const StringView lines[] = {
        ": error: text 'Zed.Name' has no ko entry and Engine/Plugins/Tools/Zed/Content/"
        "Localization has no ko folder\n",
    };
    ExpectLines(captured.err.View(), Span<const StringView>(lines));
    CHECK(captured.out.View() ==
          "imported Alpha.Bye (Engine/Content/Localization/ko/Alpha.json5)\n"
          "imported Alpha.Hello (Engine/Content/Localization/ko/Alpha.json5)\n"
          "text-import ko: 2 imported, 0 cleared, 0 unchanged, 0 not reviewed, 1 empty, 0 "
          "conflicts, 1 refused\n");
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    AppendAccepted(alpha, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    ExpectFile(scratch, KoreanAlpha, SyncedKorean("Alpha", alpha.View()).View());
    CHECK(scratch.Read("Engine/Plugins/Tools/Zed/Content/Localization/ko/ZedMod.json5").View() ==
          "<missing>");

    // 플러그인에 ko 폴더가 생기면 그 루트에 새 파일로 쓴다.
    scratch.MakeFolder(ZedKoreanFolder);
    CapturedOutput plugin;
    CHECK(RunImport(Span<const StringView>(args), plugin) == TextImportCommandSuccess);
    CHECK(plugin.out.View().Contains(
        "imported Zed.Name (Engine/Plugins/Tools/Zed/Content/Localization/ko/ZedMod.json5)\n",
        StringComparison::CaseSensitive));
    CHECK(scratch.Read("Engine/Plugins/Tools/Zed/Content/Localization/ko/ZedMod.json5")
              .View()
              .Contains("\"text\": \"제드\"", StringComparison::CaseSensitive));
}

// 항목 거부: msgctxt 없음·키 문법 아님·파일 안 같은 키(둘 다)·원문에 없는 키·gettext 복수형·저장소
// 항목이 필드 검사 거부.
TEST(TextImport_EntryRefusals) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    WriteKorean(scratch, "Ui", "    \"Common.Ok\": { text: 5, translatedFrom: \"OK\" },\n");
    StringBuilder<ImportTextBytes> file(TextAllocator());
    file.Append(KoreanHeader)
        .Append("msgid \"Bye\"\nmsgstr \"a\"\n\n")                                   // 5
        .Append("msgctxt \"bad key!\"\nmsgid \"Bye\"\nmsgstr \"a\"\n\n")             // 8
        .Append("msgctxt \"Alpha.Hello\"\nmsgid \"Hello {Name}\"\nmsgstr \"a\"\n\n") // 12
        .Append("msgctxt \"Alpha.Hello\"\nmsgid \"Hello {Name}\"\nmsgstr \"b\"\n\n") // 16
        .Append("msgctxt \"Alpha.Gone\"\nmsgid \"Gone\"\nmsgstr \"a\"\n\n")          // 20
        .Append("msgctxt \"Alpha.Bye\"\nmsgid \"Bye\"\nmsgid_plural \"Byes\"\n"      // 24
                "msgstr[0] \"a\"\nmsgstr[1] \"b\"\n\n")
        .Append("msgctxt \"Common.Ok\"\nmsgid \"OK\"\nmsgstr \"좋아\"\n"); // 30
    CHECK(file.Status());
    scratch.Write(PoName, file.View());

    const String po = scratch.Path(PoName);
    const StringView args[] = {root.View(), po.View(), "--culture=ko", "--trust-unbased"};
    CapturedOutput captured;
    CHECK(RunImport(Span<const StringView>(args), captured) == TextImportCommandFailed);
    const StringView lines[] = {
        ":5:1: error: the entry has no msgctxt (text key)\n",
        ":8:1: error: msgctxt 'bad key!' is not a text key\n",
        ":12:1: error: text 'Alpha.Hello' is in the file more than once\n",
        ":16:1: error: text 'Alpha.Hello' is in the file more than once\n",
        ":20:1: error: text 'Alpha.Gone' is not in the source language files\n",
        ":24:1: error: text 'Alpha.Bye' uses gettext plural forms; keep the ICU plural in msgstr\n",
        ":30:1: error: the ko entry of text 'Common.Ok' is rejected; fix it with text-check "
        "first\n",
    };
    ExpectLines(captured.err.View(), Span<const StringView>(lines));
    ExpectEnd(captured, "text-import ko: 0 imported, 0 cleared, 0 unchanged, 0 not reviewed, 0 "
                        "empty, 0 conflicts, 7 refused (preview; add --apply to write)\n");
}

// 판정 6: 키의 언어 항목이 언어 파일 둘에 있으면 거부, 언어 항목이 없는데 그 언어의 파일이 통째로
// 거부됐으면 새로 쓰지 않는다. msgid_plural 없이 msgstr[N]만 있어도 복수형으로 거부한다.
TEST(TextImport_LanguageFileRefusals) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    StringBuilder<1024> ui(TextAllocator());
    AppendAccepted(ui, "Alpha.Bye", "잘 가", "Bye");
    WriteKorean(scratch, "Ui", ui.View());
    StringBuilder<ImportTextBytes> file(TextAllocator());
    file.Append(KoreanHeader)
        .Append("msgctxt \"Alpha.Bye\"\nmsgid \"Bye\"\nmsgstr \"안녕히\"\n\n")  // 5
        .Append("msgctxt \"Common.Ok\"\nmsgid \"OK\"\nmsgstr[0] \"좋아\"\n\n"); // 9
    CHECK(file.Status());
    scratch.Write(PoName, file.View());

    const String po = scratch.Path(PoName);
    const StringView args[] = {root.View(), po.View(), "--culture=ko", "--trust-unbased"};
    CapturedOutput several;
    CHECK(RunImport(Span<const StringView>(args), several) == TextImportCommandFailed);
    const StringView severalLines[] = {
        ":5:1: error: text 'Alpha.Bye' is in more than one ko translation file; fix it with "
        "text-check first\n",
        ":9:1: error: text 'Common.Ok' uses gettext plural forms; keep the ICU plural in msgstr\n",
    };
    ExpectLines(several.err.View(), Span<const StringView>(severalLines));
    ExpectEnd(several, "text-import ko: 0 imported, 0 cleared, 0 unchanged, 0 not reviewed, 0 "
                       "empty, 0 conflicts, 2 refused (preview; add --apply to write)\n");

    // Alpha 파일이 통째로 거부되면 Alpha.Bye는 언어 항목이 없지만 새로 쓰지 않는다.
    WriteKorean(scratch, "Ui", "");
    scratch.Write(KoreanAlpha, "{ broken");
    CapturedOutput rejected;
    CHECK(RunImport(Span<const StringView>(args), rejected) == TextImportCommandFailed);
    const StringView rejectedLines[] = {
        ":5:1: error: text 'Alpha.Bye' has no ko entry, but a ko translation file is rejected and "
        "may have it; fix it with text-check first\n",
    };
    ExpectLines(rejected.err.View(), Span<const StringView>(rejectedLines));
    ExpectEnd(rejected, "text-import ko: 0 imported, 0 cleared, 0 unchanged, 0 not reviewed, 0 "
                        "empty, 0 conflicts, 2 refused (preview; add --apply to write)\n");
}

// Poedit처럼 Language를 `ko_KR`로 쓴 파일은 `--culture=ko-KR`(그 언어 폴더)로 가져온다.
TEST(TextImport_RegionLanguageHeader) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    scratch.MakeFolder("Engine/Content/Localization/ko-KR");
    StringBuilder<ImportTextBytes> file(TextAllocator());
    file.Append("msgid \"\"\nmsgstr \"\"\n\"Language: ko_KR\\n\"\n\n").Append(HelloFilled);
    CHECK(file.Status());
    scratch.Write(PoName, file.View());

    const String po = scratch.Path(PoName);
    const StringView args[] = {root.View(), po.View(), "--culture=ko-KR", "--trust-unbased",
                               "--apply"};
    CapturedOutput captured;
    CHECK(RunImport(Span<const StringView>(args), captured) == TextImportCommandSuccess);
    CHECK(captured.out.View() ==
          "imported Alpha.Hello (Engine/Content/Localization/ko-KR/Alpha.json5)\n"
          "text-import ko-KR: 1 imported, 0 cleared, 0 unchanged, 0 not reviewed, 0 empty, 0 "
          "conflicts, 0 refused\n");
    if (!captured.err.View().IsEmpty()) {
        Show(captured);
    }

    CHECK(scratch.Read("Engine/Content/Localization/ko-KR/Alpha.json5")
              .View()
              .Contains("\"text\": \"안녕 {Name}\"", StringComparison::CaseSensitive));

    const StringView korean[] = {root.View(), po.View(), "--culture=ko"};
    CapturedOutput other;
    CHECK(RunImport(Span<const StringView>(korean), other) == TextImportCommandFailed);
    CHECK(other.err.View().Contains(": error: the file is for the language 'ko_KR', not ko\n",
                                    StringComparison::CaseSensitive));
}

// 파일 오류는 아무것도 쓰지 않고 끝 줄도 없이 종료 1이다.
TEST(TextImport_FileErrors) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    const String alphaBefore = scratch.Read(KoreanAlpha);
    const String po = scratch.Path(PoName);

    struct Case {
        StringView file;
        StringView error;
    };

    const Case cases[] = {
        {"msgid \"\"\nmsgstr \"\"\n\"Language: ko\\n\"\n\nmsgctxt \"Alpha.Hello\"\n"
         "msgid \"Hello {Name}\"\nmsgstr \"x\" junk\n",
         ":7:12: error: unexpected text after the string\n"},
        {"msgid \"\"\nmsgstr \"\"\n\"Language: ko\\n\"\n\nmsgctxt \"Alpha.Hello\"\n"
         "msgid \"Hello {Name}\"\nmsgstr \"a\\qb\"\n",
         ":7:10: error: unknown escape\n"},
        {"msgid \"\"\nmsgstr \"\"\n\"Language: ko\\n\"\n\nmsgctxt \"Alpha.Hello\"\n"
         "msgid \"Hello {Name}\"\nmsgstr \"open\n",
         ":7:8: error: the string is not closed\n"},
        {"msgid \"\"\nmsgstr \"\"\n\"Language: ko\\n\"\n\nmsgctxt \"Alpha.Hello\"\n"
         "msgid \"Hello {Name}\"\nmsgstr \"\\377\"\n",
         ":7:1: error: the string is not valid UTF-8\n"},
        {"msgid \"\"\nmsgstr \"\"\n\"Language: ko\\n\"\n\nmsgctxt \"Alpha.Hello\"\n"
         "msgid \"Hello {Name}\"\nmsgfoo \"x\"\n",
         ":7:1: error: unknown keyword\n"},
        {"msgid \"\"\nmsgstr \"\"\n\"Language: ko\\n\"\n\nmsgctxt \"Alpha.Hello\"\n"
         "#. note\nmsgid \"Hello {Name}\"\nmsgstr \"x\"\n",
         ":6:1: error: a comment is inside an entry\n"},
        {"msgid \"\"\nmsgstr \"\"\n\"Language: ko\\n\"\n\nmsgctxt \"Alpha.Hello\"\n",
         ":5:1: error: the file ends inside an entry\n"},
        {"msgid \"\"\nmsgstr \"\"\n\"Language: ko\\n\"\n\nmsgctxt \"Alpha.Hello\"\n"
         "msgid \"Hello {Name}\"\nmsgstr \"a\\0b\"\n",
         ":7:1: error: the string contains NUL\n"},
        {"msgid \"\"\nmsgstr \"\"\n\"Language: ko\\n\"\n\nmsgctxt \"Alpha.Hello\"\n"
         "msgid \"Hello {Name}\"\nmsgstr \"\\xg\"\n",
         ": error: \\x needs a hexadecimal digit\n"},
        {"msgid \"\"\nmsgstr \"\"\n\"Language: ko\\n\"\n\nmsgctxt \"Alpha.Hello\"\n"
         "msgid \"Hello {Name}\"\nmsgstr \"\\777\"\n",
         ": error: an octal escape is larger than one byte\n"},
        {"\"x\"\nmsgid \"\"\nmsgstr \"\"\n\"Language: ko\\n\"\n",
         ":1:1: error: a string has no keyword before it\n"},
        {"msgid \"\"\nmsgstr \"\"\n\"Language: ko\\n\"\n\nmsgctxt \"Alpha.Hello\"\nmsgstr \"x\"\n",
         ": error: msgstr must follow msgid\n"},
        {"msgid \"\"\nmsgstr \"\"\n\"Language: ko\\n\"\n\nmsgctxt \"Alpha.Hello\"\n"
         "msgid \"Hello {Name}\"\nmsgctxt \"Alpha.Bye\"\n",
         ": error: msgctxt must start an entry\n"},
        {"msgid \"\"\nmsgstr \"\"\n\"Language: ko\\n\"\n\nmsgid \"\"\nmsgstr \"\"\n",
         ":5:1: error: the file has two header entries\n"},
        {"msgctxt \"Alpha.Hello\"\nmsgid \"Hello {Name}\"\nmsgstr \"x\"\n",
         ": error: the file has no header entry (msgid \"\")\n"},
        {"msgid \"\"\nmsgstr \"\"\n\"Project-Id-Version: Rocks\\n\"\n",
         ": error: the header has no Language field\n"},
        {"msgid \"\"\nmsgstr \"\"\n\"Language: ja_JP\\n\"\n",
         ": error: the file is for the language 'ja_JP', not ko\n"},
        {"msgid \"\"\nmsgstr \"\"\n\"Language: ko\\n\"\n"
         "\"Content-Type: text/plain; charset=ISO-8859-1\\n\"\n",
         ": error: the file is not UTF-8 (charset ISO-8859-1)\n"},
        {"msgid \"\"\nmsgstr \"\"\n\"Language: ko\\n\"\n\"X-Rocks-Export-Id: 2026-1\\n\"\n",
         ": error: the header field X-Rocks-Export-Id '2026-1' is not an export id\n"},
    };
    for (const Case& test : cases) {
        scratch.Write(PoName, test.file);
        const StringView args[] = {root.View(), po.View(), "--culture=ko", "--apply"};
        CapturedOutput captured;
        CHECK(RunImport(Span<const StringView>(args), captured) == TextImportCommandFailed);
        const StringView lines[] = {test.error};
        ExpectLines(captured.err.View(), Span<const StringView>(lines));
        CHECK(captured.out.View().IsEmpty());
        CHECK(scratch.Read(KoreanAlpha).View() == alphaBefore.View());
    }

    // 없는 파일, 언어 폴더가 없는 언어, 깨진 내보내기 기록.
    const String missing = scratch.Path("missing.po");
    const StringView missingArgs[] = {root.View(), missing.View(), "--culture=ko"};
    CapturedOutput noFile;
    CHECK(RunImport(Span<const StringView>(missingArgs), noFile) == TextImportCommandFailed);
    CHECK(noFile.err.View().StartsWith("text-import: error: the file does not exist: ",
                                       StringComparison::CaseSensitive));

    scratch.Write(PoName, "msgid \"\"\nmsgstr \"\"\n\"Language: fr\\n\"\n");
    const StringView frenchArgs[] = {root.View(), po.View(), "--culture=fr"};
    CapturedOutput noFolder;
    CHECK(RunImport(Span<const StringView>(frenchArgs), noFolder) == TextImportCommandFailed);
    CHECK(noFolder.err.View() == "text-import: error: no root has the culture folder fr; create "
                                 "Content/Localization/fr in the project or the engine first\n");

    const String id = ExportPo(scratch, root);
    StringBuilder<256> record(TextAllocator());
    record.Append("Engine/Content/Localization/ko/Exports/").Append(id.View()).Append(".json5");
    const String original = scratch.Read(record.View());
    StringBuilder<256> otherExport(TextAllocator());
    otherExport.Append("it is not export ").Append(id.View()).Append(" of ko");
    CHECK(otherExport.Status());
    const TextAcceptance byeHash = TextAcceptanceHash("잘 가");

    struct RecordCase {
        StringView from;
        StringView to;
        StringView error;
    };

    const RecordCase records[] = {
        {"\"format\": 1", "\"format\": 2", "format is not 1"},
        {"\"culture\": \"ko\"", "\"culture\": \"ja\"", otherExport.View()},
        {byeHash.View(), "zz",
         "text 'Alpha.Bye' needs sourceRevision (16 lowercase hexadecimal digits) and translation "
         "(8 or none)"},
        {"\"format\": 1,", "\"format\": 1, \"extra\": 0,",
         "it needs exactly format, culture, id, date and texts"},
    };
    for (const RecordCase& test : records) {
        scratch.Write(record.View(), original.View());
        ReplaceOnce(scratch, record.View(), test.from, test.to);
        const StringView recordArgs[] = {root.View(), po.View(), "--culture=ko", "--apply"};
        CapturedOutput broken;
        CHECK(RunImport(Span<const StringView>(recordArgs), broken) == TextImportCommandFailed);
        StringBuilder<512> expected(TextAllocator());
        expected.Append(record.View())
            .Append(": error: the export record is malformed: ")
            .Append(test.error)
            .Append("\n");
        CHECK(broken.err.View() == expected.View());
        if (broken.err.View() != expected.View()) {
            Show(broken);
        }

        CHECK(broken.out.View().IsEmpty());
    }

    // 기록에 그 키가 없으면 항목의 rocks-base로 간다(둘 다 없으면 기준 모름).
    scratch.Write(record.View(), original.View());
    ReplaceOnce(scratch, record.View(), "\"Alpha.Hello\"", "\"Alpha.Other\"");
    ReplaceOnce(scratch, PoName, HelloEmpty, HelloFilled);
    const StringView aux[] = {root.View(), po.View(), "--culture=ko"};
    CapturedOutput fromComment;
    CHECK(RunImport(Span<const StringView>(aux), fromComment) == TextImportCommandSuccess);
    ExpectEnd(fromComment, "text-import ko: 1 imported, 0 cleared, 1 unchanged, 1 not reviewed, "
                           "0 empty, 0 conflicts, 0 refused (preview; add --apply to write)\n");
    RemoveLines(scratch, PoName, "#. rocks-base: ");
    CapturedOutput noBase;
    CHECK(RunImport(Span<const StringView>(aux), noBase) == TextImportCommandFailed);
    ExpectEnd(noBase, "text-import ko: 0 imported, 0 cleared, 1 unchanged, 1 not reviewed, 0 "
                      "empty, 0 conflicts, 1 refused (preview; add --apply to write)\n");
    CHECK(noBase.err.View().Contains(": error: text 'Alpha.Hello' has no base",
                                     StringComparison::CaseSensitive));
}

// 읽기 꼴: BOM·CRLF·들여쓰기·이어진 줄·이스케이프(`\t`·`\\`·`\"`·`\x`·8진)·여러 표지(`#, c-format,
// fuzzy`)·옛 항목(`#~` — 같은 키로 세지 않고, 그 앞의 fuzzy는 다음 항목으로 넘어가지 않는다)·번역자
// 주석.
TEST(TextImport_ReadingForms) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    scratch.Write(PoName, "\xEF\xBB\xBF# translator comment\r\n"
                          "msgid \"\"\r\n"
                          "msgstr \"\"\r\n"
                          "\"Language: ko\\n\"\r\n"
                          "\"Content-Type: text/plain; charset=utf-8\\n\"\r\n"
                          "\r\n"
                          "#, c-format, fuzzy\r\n"
                          "msgctxt \"Alpha.Bye\"\r\n"
                          "msgid \"Bye\"\r\n"
                          "msgstr \"x\"\r\n"
                          "\r\n"
                          "#, fuzzy\r\n"
                          "#~ msgctxt \"Alpha.Hello\"\r\n"
                          "#~ msgid \"Hello {Name}\"\r\n"
                          "#~ msgstr \"old\"\r\n"
                          "\r\n"
                          "  msgctxt \"Alpha.Hello\"\r\n"
                          "  msgid \"\"\r\n"
                          "  \"Hello \"\r\n"
                          "\t\"{Name}\"\r\n"
                          "  msgstr \"\\x41\\102\"\r\n"
                          "  \"\\t\\\\\\\"{Name}\\\"\"  \r\n");

    const String po = scratch.Path(PoName);
    const StringView args[] = {root.View(), po.View(), "--culture=ko", "--trust-unbased",
                               "--apply"};
    CapturedOutput captured;
    CHECK(RunImport(Span<const StringView>(args), captured) == TextImportCommandSuccess);
    ExpectEnd(captured, "text-import ko: 1 imported, 0 cleared, 0 unchanged, 1 not reviewed, 0 "
                        "empty, 0 conflicts, 0 refused\n");
    CHECK(scratch.Read(KoreanAlpha)
              .View()
              .Contains("\"text\": \"AB\\t\\\\\\\"{Name}\\\"\"", StringComparison::CaseSensitive));
    if (!scratch.Read(KoreanAlpha)
             .View()
             .Contains("\"text\": \"AB\\t\\\\\\\"{Name}\\\"\"", StringComparison::CaseSensitive)) {
        Show(captured);
        printf("%.*s", static_cast<int>(scratch.Read(KoreanAlpha).View().ByteCount()),
               scratch.Read(KoreanAlpha).View().Data());
    }
}

// 검사한 뒤 다시 읽을 때 대상 항목이 바뀌었으면 쓰지 않는다(그사이 고친 것은 남긴다).
TEST(TextImport_ChangedAfterCheckIsRefused) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    (void)ExportPo(scratch, root);
    ReplaceOnce(scratch, PoName, HelloEmpty, HelloFilled);
    constexpr StringView edited =
        "{\n  format: 1,\n  culture: \"ko\",\n  domain: \"Alpha\",\n  texts: {\n"
        "    \"Alpha.Hello\": { text: \"안녕하세요 {Name}\", translatedFrom: \"Hello {Name}\" },\n"
        "  },\n}\n";
    EditingFileSystem files(scratch, KoreanAlpha, edited, ImportReadBackOpen);

    const String po = scratch.Path(PoName);
    const StringView args[] = {root.View(), po.View(), "--culture=ko", "--apply"};
    CapturedOutput captured;
    CHECK(RunImport(Span<const StringView>(args), captured, &files) == TextImportCommandFailed);
    CHECK(files.Opens() == ImportReadBackOpen);
    CHECK(captured.err.View().Contains(
        ": error: text 'Alpha.Hello' changed in Engine/Content/Localization/ko/Alpha.json5 after "
        "it was checked; run text-import again\n",
        StringComparison::CaseSensitive));
    ExpectEnd(captured, "text-import ko: 0 imported, 0 cleared, 1 unchanged, 1 not reviewed, 0 "
                        "empty, 0 conflicts, 1 refused\n");
    CHECK(scratch.Read(KoreanAlpha).View() == edited);
}

TEST(TextImport_UsageErrors) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);

    struct Case {
        StringView args[ImportUsageArgsCapacity];
        usize count;
        StringView reason;
    };

    const Case cases[] = {
        {{"--culture=ko"}, 1, "a file to import is required"},
        {{"a.po"}, 1, "--culture is required"},
        {{"a.po", "b.po", "--culture=ko"}, 3, "give exactly one file to import"},
        {{"a.txt", "--culture=ko"}, 2, "the file must end in .po, .csv, .xlf or .xliff"},
        {{"a.csv", "--culture=ko"}, 2, "csv and xliff files are not supported yet"},
        {{"a.XLIFF", "--culture=ko"}, 2, "csv and xliff files are not supported yet"},
        {{"a.xlf", "--culture=ko"}, 2, "csv and xliff files are not supported yet"},
        {{"a.po", "--culture=en"}, 2, "--culture must not name the source language en"},
        {{"a.po", "--culture=!!"}, 2, "--culture has an invalid culture tag"},
        {{"a.po", "--culture="}, 2, "an option has an empty value"},
        {{"a.po", "--culture=ko", "--culture=ja"}, 3, "an option is given twice"},
        {{"a.po", "--culture=ko", "--apply", "--apply"}, 4, "an option is given twice"},
        {{"a.po", "--culture=ko", "--force"}, 3, "unknown argument"},
    };
    for (const Case& test : cases) {
        StringView given[ImportUsageArgsCapacity + 1] = {root.View()};
        for (usize index = 0; index < test.count; ++index) {
            given[index + 1] = test.args[index];
        }

        CapturedOutput captured;
        CHECK(RunImport(Span<const StringView>(given, test.count + 1), captured) ==
              TextImportCommandUsage);
        StringBuilder<256> expected(TextAllocator());
        expected.Append("text-import: ").Append(test.reason).Append("\n");
        CHECK(captured.err.View().StartsWith(expected.View(), StringComparison::CaseSensitive));
        CHECK(captured.err.View().Contains("usage: text-import <file> --culture=<tag>",
                                           StringComparison::CaseSensitive));
        if (!captured.err.View().StartsWith(expected.View(), StringComparison::CaseSensitive)) {
            Show(captured);
        }

        CHECK(captured.out.View().IsEmpty());
    }
}

} // namespace text_import_command_tests_file
