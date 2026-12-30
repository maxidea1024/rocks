#include "TextImportTestSupport.h"

// text-import CSV(Docs/Design/Localization 7.7절 "LZ3j 구현 규칙" — CSV 읽기, 10장 "text-import
// CSV(LZ3j3b)"): 내보낸 CSV 왕복(PO와 같은 파일), state 칸 판정, 수식 막기 읽기 표와 칸 안 줄 끝,
// 손으로 고친 꼴(BOM 없음·열 순서·이름 대소문자와 공백·모르는 열·주석 행 자리·`#`로 시작하는 첫 열
// 번역문·빈 행·행 끝 셋·모자란 칸·빈 넘친 칸), 표 계산기가 다시 저장한 꼴(모든 칸 따옴표·끝 줄바꿈
// 없음·state 열 없음), 행 거부(키 없음·키 문법·넘친 칸 — 머리 끝 빈 칸 포함·중복·원문 칸 바뀜·
// 모르는 키), 기준 지문 없는 CSV와 --trust-unbased(원문 칸 줄 끝 정규화), 파일 오류(인코딩·NUL·
// 따옴표 셋·여러 줄 칸 뒤 자리·주석 행·머리 행·`;` 구분자).
using namespace rocks;

namespace text_import_csv_tests_file {

using namespace rocks::texttooltest;
using namespace rocks::textchecktest;
using namespace rocks::textimporttest;

namespace {

constexpr StringView CsvName = "ko.csv";

// 내보낸 CSV의 Alpha.Hello 행(번역 없음)과 Common.Ok 행(확인 요청)의 번역·상태 칸이다.
constexpr StringView HelloCells = "Hello {Name},,new,";
constexpr StringView OkCells = "확인,needs-review,";

// 언어 항목 한 줄이다(jsonText는 JSON5 문자열 안 표기, text는 그 값 — 해시의 입력).
void AppendAcceptedEscaped(StringBuilderBase& out, StringView key, StringView jsonText,
                           StringView text, StringView from) {
    out.Append("    \"")
        .Append(key)
        .Append("\": { text: \"")
        .Append(jsonText)
        .Append("\", translatedFrom: \"")
        .Append(from)
        .Append("\", state: \"translated\", accepted: \"")
        .Append(TextAcceptanceHash(text).View())
        .Append("\" },\n");
}

// ko.csv를 가져온다(--root·파일·--culture=ko, extra가 있으면 그 뒤에).
int32 ImportCsv(const CommandScratch& scratch, const String& root, StringView extra,
                CapturedOutput& captured) {
    const String csv = scratch.Path(CsvName);
    const StringView args[] = {root.View(), csv.View(), "--culture=ko", extra};
    const usize count = sizeof(args) / sizeof(args[0]);
    return RunImport(Span<const StringView>(args, extra.IsEmpty() ? count - 1 : count), captured);
}

// 내보낸 CSV의 Alpha.Hello 번역 칸을 cell로 바꿔 --apply로 가져오고 Alpha.json5가 jsonText(값
// text)를 쓴 꼴인지 본다.
void ExpectHelloCell(StringView cell, StringView jsonText, StringView text) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    (void)ExportKorean(scratch, root, CsvName, ExportCsvFormat);
    StringBuilder<256> cells(TextAllocator());
    cells.Append("Hello {Name},").Append(cell).Append(",new,");
    CHECK(cells.Status());
    ReplaceOnce(scratch, CsvName, HelloCells, cells.View());

    CapturedOutput captured;
    CHECK(ImportCsv(scratch, root, "--apply", captured) == TextImportCommandSuccess);
    ExpectEnd(captured, "text-import ko: 1 imported, 0 cleared, 1 unchanged, 1 not reviewed, 0 "
                        "empty, 0 conflicts, 0 refused\n");
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    AppendAcceptedEscaped(alpha, "Alpha.Hello", jsonText, text, "Hello {Name}");
    ExpectFile(scratch, KoreanAlpha, SyncedKorean("Alpha", alpha.View()).View());
    if (captured.err.View().Contains(": error: ", StringComparison::CaseSensitive)) {
        Show(captured);
    }
}

} // namespace

// 내보낸 CSV를 채워 돌려준다: 미리보기는 판정만, --apply는 PO 왕복과 같은 파일을 쓴다(확인 요청
// 번역을 state 칸 translated로 돌려준 것은 확정이고 경고가 없다). 같은 파일을 다시 가져오면 모두
// 같음이다.
TEST(TextImport_CsvRoundTrip) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    (void)ExportKorean(scratch, root, CsvName, ExportCsvFormat);
    ReplaceOnce(scratch, CsvName, HelloCells, "Hello {Name},안녕 {Name},new,");
    ReplaceOnce(scratch, CsvName, OkCells, "확인,translated,");
    const String alphaBefore = scratch.Read(KoreanAlpha);

    CapturedOutput previewed;
    CHECK(ImportCsv(scratch, root, StringView(), previewed) == TextImportCommandSuccess);
    CHECK(previewed.out.View() ==
          "would import Alpha.Hello (Engine/Content/Localization/ko/Alpha.json5)\n"
          "would import Common.Ok (Engine/Content/Localization/ko/Ui.json5)\n"
          "text-import ko: 2 imported, 0 cleared, 1 unchanged, 0 not reviewed, 0 empty, 0 "
          "conflicts, 0 refused (preview; add --apply to write)\n");
    CHECK(previewed.err.View().IsEmpty());
    CHECK(scratch.Read(KoreanAlpha).View() == alphaBefore.View());

    CapturedOutput applied;
    CHECK(ImportCsv(scratch, root, "--apply", applied) == TextImportCommandSuccess);
    CHECK(applied.err.View().IsEmpty());
    if (!applied.err.View().IsEmpty()) {
        Show(applied);
    }

    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    AppendAccepted(alpha, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    ExpectFile(scratch, KoreanAlpha, SyncedKorean("Alpha", alpha.View()).View());
    StringBuilder<1024> ui(TextAllocator());
    AppendAccepted(ui, "Common.Ok", "확인", "OK");
    ExpectFile(scratch, KoreanUi, SyncedKorean("Ui", ui.View()).View());

    CapturedOutput again;
    CHECK(ImportCsv(scratch, root, "--apply", again) == TextImportCommandSuccess);
    ExpectEnd(again, "text-import ko: 0 imported, 0 cleared, 3 unchanged, 0 not reviewed, 0 empty, "
                     "0 conflicts, 0 refused\n");
}

// state 칸: 확인 요청 번역을 그대로·빈 칸으로 돌려주면 검토 안 됨, 상태 이름이 아니면 거부,
// reviewed로 돌려주면 확정, 고친 번역은 state 칸과 상관없이 쓴다.
TEST(TextImport_CsvStateCell) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    (void)ExportKorean(scratch, root, CsvName, ExportCsvFormat);

    struct Case {
        StringView from;
        StringView to;
        int32 exit;
        StringView end;
        StringView error;
    };

    const Case cases[] = {
        {StringView(), StringView(), TextImportCommandSuccess,
         "0 imported, 0 cleared, 1 unchanged, 1 not reviewed, 1 empty, 0 conflicts, 0 refused",
         StringView()},
        {OkCells, "확인,,", TextImportCommandSuccess,
         "0 imported, 0 cleared, 1 unchanged, 1 not reviewed, 1 empty, 0 conflicts, 0 refused",
         StringView()},
        {"확인,,", "확인,Translated,", TextImportCommandFailed,
         "0 imported, 0 cleared, 1 unchanged, 0 not reviewed, 1 empty, 0 conflicts, 1 refused",
         ":6:1: error: text 'Common.Ok' has the state 'Translated', which is not a text state\n"},
        {"확인,Translated,", "확인,reviewed,", TextImportCommandSuccess,
         "1 imported, 0 cleared, 1 unchanged, 0 not reviewed, 1 empty, 0 conflicts, 0 refused",
         StringView()},
        {"확인,reviewed,", "승인,needs-review,", TextImportCommandSuccess,
         "1 imported, 0 cleared, 1 unchanged, 0 not reviewed, 1 empty, 0 conflicts, 0 refused",
         StringView()},
    };
    for (const Case& test : cases) {
        if (!test.from.IsEmpty()) {
            ReplaceOnce(scratch, CsvName, test.from, test.to);
        }

        CapturedOutput captured;
        CHECK(ImportCsv(scratch, root, StringView(), captured) == test.exit);
        StringBuilder<256> end(TextAllocator());
        end.Append("text-import ko: ")
            .Append(test.end)
            .Append(" (preview; add --apply to write)\n");
        ExpectEnd(captured, end.View());
        if (test.error.IsEmpty()) {
            CHECK(captured.err.View().IsEmpty());
        } else {
            const StringView lines[] = {test.error};
            ExpectLines(captured.err.View(), Span<const StringView>(lines));
        }
    }
}

// 수식 막기 읽기 표: `'` 뒤가 수식 글자면 맨 앞 `'` 하나를 떼고(Excel이 뗀 값도 같은 결과),
// 아니면 그대로다. 칸 안 CRLF·CR은 LF다.
TEST(TextImport_CsvCellValues) {
    ExpectHelloCell("'={Name}", "={Name}", "={Name}");
    ExpectHelloCell("={Name}", "={Name}", "={Name}");
    ExpectHelloCell("''={Name}", "'={Name}", "'={Name}");
    ExpectHelloCell("'quoted' {Name}", "'quoted' {Name}", "'quoted' {Name}");
    ExpectHelloCell("'@{Name}", "@{Name}", "@{Name}");
    ExpectHelloCell("'-{Name}", "-{Name}", "-{Name}");
    ExpectHelloCell("'+{Name}", "+{Name}", "+{Name}");
    ExpectHelloCell("\"안녕\r\n{Name}\"", "안녕\\n{Name}", "안녕\n{Name}");
    ExpectHelloCell("\"안녕\r{Name}\"", "안녕\\n{Name}", "안녕\n{Name}");
}

// 손으로 고친 꼴: BOM 없음, 열 순서·대소문자·앞뒤 공백 열 이름, 모르는 열, source·base 열 없음
// (기록이 기준), 머리 앞(쉼표 있는)·머리 뒤·항목 사이 주석 행, key 열이 첫 열이 아니면 `#`로
// 시작하는 첫 칸 번역문은 항목이다, 빈 행, 행 끝 LF·CR·CRLF, 모자란 칸, 빈 넘친 칸.
TEST(TextImport_CsvLayouts) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    const String id = ExportKorean(scratch, root, CsvName, ExportCsvFormat);
    StringBuilder<1024> csv(TextAllocator());
    csv.Append("# a note, with a comma\n  Translation ,KEY,Extra,state\n# Language: ko\r"
               "# x-rocks-export-id: ")
        .Append(id.View())
        .Append("\n,,,\r\n#1 {Name},Alpha.Hello\r\n# a note\n확인,Common.Ok,,translated,,\n");
    CHECK(csv.Status());
    scratch.Write(CsvName, csv.View());

    CapturedOutput applied;
    CHECK(ImportCsv(scratch, root, "--apply", applied) == TextImportCommandSuccess);
    CHECK(applied.out.View() ==
          "imported Alpha.Hello (Engine/Content/Localization/ko/Alpha.json5)\n"
          "imported Common.Ok (Engine/Content/Localization/ko/Ui.json5)\n"
          "text-import ko: 2 imported, 0 cleared, 0 unchanged, 0 not reviewed, 0 empty, 0 "
          "conflicts, 0 refused\n");
    CHECK(applied.err.View().IsEmpty());
    if (!applied.err.View().IsEmpty()) {
        Show(applied);
    }

    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    AppendAccepted(alpha, "Alpha.Hello", "#1 {Name}", "Hello {Name}");
    ExpectFile(scratch, KoreanAlpha, SyncedKorean("Alpha", alpha.View()).View());
    StringBuilder<1024> ui(TextAllocator());
    AppendAccepted(ui, "Common.Ok", "확인", "OK");
    ExpectFile(scratch, KoreanUi, SyncedKorean("Ui", ui.View()).View());
}

// 표 계산기가 다시 저장한 꼴: 모든 칸 따옴표(주석 행 포함), CRLF, 칸 안 줄바꿈, 끝 줄바꿈 없음,
// state 열 없음(확인 요청 번역을 그대로 돌려주면 검토 안 됨).
TEST(TextImport_CsvQuotedEverything) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    const String id = ExportKorean(scratch, root, CsvName, ExportCsvFormat);
    StringBuilder<1024> csv(TextAllocator());
    csv.Append("\"# Language: ko\"\r\n\"# X-Rocks-Export-Id: ")
        .Append(id.View())
        .Append("\"\r\n\"key\",\"translation\",\"source\"\r\n"
                "\"Alpha.Hello\",\"안녕\r\n{Name}\",\"Hello {Name}\"\r\n"
                "\"Common.Ok\",\"확인\",\"OK\"");
    CHECK(csv.Status());
    scratch.Write(CsvName, csv.View());

    CapturedOutput applied;
    CHECK(ImportCsv(scratch, root, "--apply", applied) == TextImportCommandSuccess);
    CHECK(applied.out.View() ==
          "imported Alpha.Hello (Engine/Content/Localization/ko/Alpha.json5)\n"
          "text-import ko: 1 imported, 0 cleared, 0 unchanged, 1 not reviewed, 0 empty, 0 "
          "conflicts, 0 refused\n");
    CHECK(applied.err.View().IsEmpty());
    if (!applied.err.View().IsEmpty()) {
        Show(applied);
    }

    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    AppendAcceptedEscaped(alpha, "Alpha.Hello", "안녕\\n{Name}", "안녕\n{Name}", "Hello {Name}");
    ExpectFile(scratch, KoreanAlpha, SyncedKorean("Alpha", alpha.View()).View());
}

// 행 거부(자리는 행 시작 줄): 키 없음, 키 문법 아님, 값 있는 넘친 칸(머리 행 끝의 빈 칸 — 표
// 계산기가 채운 폭 — 은 머리 폭이 아니다), 같은 키 두 번, 원문 칸 바뀜(Excel식 날짜), 모르는 키.
TEST(TextImport_CsvRowRefusals) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    const String id = ExportKorean(scratch, root, CsvName, ExportCsvFormat);
    StringBuilder<1024> csv(TextAllocator());
    csv.Append("# Language: ko\n# X-Rocks-Export-Id: ")
        .Append(id.View())
        .Append("\nkey,translation,source,,\n"
                ",x,\n"
                "bad key,x,\n"
                "Alpha.Hello,안녕 {Name},Hello {Name},extra\n"
                "Common.Ok,a,OK\n"
                "Common.Ok,b,OK\n"
                "Alpha.Bye,안녕히,2026-01-02\n"
                "Alpha.Nope,x,\n");
    CHECK(csv.Status());
    scratch.Write(CsvName, csv.View());

    CapturedOutput captured;
    CHECK(ImportCsv(scratch, root, "--apply", captured) == TextImportCommandFailed);
    const StringView lines[] = {
        "ko.csv:4:1: error: the row has no key\n",
        "ko.csv:5:1: error: key 'bad key' is not a text key or a text id in the standard form\n",
        "ko.csv:6:1: error: the row of text 'Alpha.Hello' has more cells than the header row\n",
        "ko.csv:7:1: error: text 'Common.Ok' is in the file more than once\n",
        "ko.csv:8:1: error: text 'Common.Ok' is in the file more than once\n",
        "ko.csv:9:1: error: text 'Alpha.Bye' has a source cell that was changed after the export "
        "(a spreadsheet may change numbers and dates); export again\n",
        "ko.csv:10:1: error: text 'Alpha.Nope' is not in the source language files\n",
    };
    ExpectLines(captured.err.View(), Span<const StringView>(lines));
    ExpectEnd(captured, "text-import ko: 0 imported, 0 cleared, 0 unchanged, 0 not reviewed, 0 "
                        "empty, 0 conflicts, 7 refused\n");
}

// id 행을 지운 CSV는 base 칸이 기준이다.
TEST(TextImport_CsvBaseCell) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    const String id = ExportKorean(scratch, root, CsvName, ExportCsvFormat);
    StringBuilder<128> idRow(TextAllocator());
    idRow.Append("# X-Rocks-Export-Id: ").Append(id.View()).Append("\r\n");
    CHECK(idRow.Status());
    ReplaceOnce(scratch, CsvName, idRow.View(), StringView());
    ReplaceOnce(scratch, CsvName, HelloCells, "Hello {Name},안녕 {Name},new,");

    CapturedOutput captured;
    CHECK(ImportCsv(scratch, root, StringView(), captured) == TextImportCommandSuccess);
    CHECK(captured.err.View().IsEmpty());
    ExpectEnd(captured, "text-import ko: 1 imported, 0 cleared, 1 unchanged, 1 not reviewed, 0 "
                        "empty, 0 conflicts, 0 refused (preview; add --apply to write)\n");
}

// 칸 안에 NUL이 있는 파일이다(끝 NUL은 뺀다).
constexpr char NulFile[] = "# Language: ko\nkey,translation\nAlpha.Bye,a\0b\n";

// 기준 지문 없는 CSV: --trust-unbased 없이는 기준 모름, 있으면 지금 저장소가 기준이다(원문 칸이
// 다르면 거부, 칸 안 CRLF는 원문의 LF와 같다). base 칸이 꼴이 아니면 없는 것이다.
TEST(TextImport_CsvTrustUnbased) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    scratch.Write("Engine/Source/Runtime/Beta/Beta.Build.cs", "// rules\n");
    scratch.Write("Engine/Source/Runtime/Beta/Private/Beta.cpp",
                  "auto t = Loc(\"Beta.Two\", \"Line\\nTwo\");\n");
    MakeImportRepository(scratch, root);
    scratch.Write(CsvName, "# Language: ko\nkey,translation,source,base\n"
                           "Beta.Two,\"줄\r\n둘\",\"Line\r\nTwo\",nope\n"
                           "Alpha.Hello,안녕 {Name},Hello {Name}!,\n");

    CapturedOutput unbased;
    CHECK(ImportCsv(scratch, root, StringView(), unbased) == TextImportCommandFailed);
    const StringView refused[] = {
        "ko.csv:3:1: error: text 'Beta.Two' has no base (not in the export record and no "
        "rocks-base comment); export again or use --trust-unbased\n",
        "ko.csv:6:1: error: text 'Alpha.Hello' has no base",
    };
    ExpectLines(unbased.err.View(), Span<const StringView>(refused));

    CapturedOutput trusted;
    CHECK(ImportCsv(scratch, root, "--trust-unbased", trusted) == TextImportCommandFailed);
    const StringView lines[] = {
        "ko.csv:6:1: error: text 'Alpha.Hello' has a source cell that is not the current source "
        "text\n",
    };
    ExpectLines(trusted.err.View(), Span<const StringView>(lines));
    CHECK(trusted.out.View().Contains("would import Beta.Two (", StringComparison::CaseSensitive));
    ExpectEnd(trusted, "text-import ko: 1 imported, 0 cleared, 0 unchanged, 0 not reviewed, 0 "
                       "empty, 0 conflicts, 1 refused (preview; add --apply to write)\n");
}

// 파일 오류: 아무것도 쓰지 않고 종료 1이다.
TEST(TextImport_CsvFileErrors) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    const String alphaBefore = scratch.Read(KoreanAlpha);

    struct Case {
        StringView file;
        StringView error;
    };

    const Case cases[] = {
        {"# Language: ko\nkey,translation\nAlpha.Bye,\xC7 \n",
         "ko.csv: error: the file is not UTF-8; save it as CSV UTF-8\n"},
        {StringView(NulFile, sizeof(NulFile) - 1), "ko.csv: error: the file contains NUL\n"},
        {"# Language: ko\nkey,translation\nAlpha.Bye,a\"b\n",
         "ko.csv:3:12: error: a quote is inside a cell that does not start with a quote\n"},
        {"# Language: ko\nkey,translation\nAlpha.Bye,\"a\"b\n",
         "ko.csv:3:14: error: unexpected text after the closing quote\n"},
        {"# Language: ko\nkey,translation\nAlpha.Bye,\"ab\nx,y\n",
         "ko.csv:3:11: error: the quote is not closed\n"},
        {"\xEF\xBB\xBFkey,\"x\n", "ko.csv:1:5: error: the quote is not closed\n"},
        {"# Language: ko\nkey,translation\nAlpha.Bye,\"a\r\nb\",x\"y\n",
         "ko.csv:4:5: error: a quote is inside a cell that does not start with a quote\n"},
        {"key,translation\nAlpha.Bye,x\n", "ko.csv: error: the file has no Language row\n"},
        {"# Language: ko\n# language : ko\nkey,translation\n",
         "ko.csv: error: the file has two Language rows\n"},
        {"# Language:\nkey,translation\n", "ko.csv: error: the Language row has no value\n"},
        {"# Language: ko_KR\nkey,translation\n",
         "ko.csv: error: the file is for the language 'ko_KR', not ko\n"},
        {"# Language: ko\n# X-Rocks-Export-Id: 20261215-0000abcd\n"
         "# X-Rocks-Export-Id: 20261215-0000abcd\nkey,translation\n",
         "ko.csv: error: the file has two export id rows\n"},
        {"# Language: ko\n# X-Rocks-Export-Id: nope\nkey,translation\n",
         "ko.csv: error: the export id row has 'nope', which is not an export id\n"},
        {"# Language: ko\n\n,,\n", "ko.csv: error: the file has no header row\n"},
        {"# Language: ko\nkey,text\n",
         "ko.csv: error: the header row needs the key and translation columns\n"},
        {"# Language: ko\nkey;translation\n",
         "ko.csv: error: the header row needs the key and translation columns; save it with "
         "comma separators\n"},
        {"# Language: ko\nkey,translation,MAXCHARS,maxChars\n",
         "ko.csv: error: the header row has the column maxChars twice\n"},
    };
    for (const Case& test : cases) {
        scratch.Write(CsvName, test.file);
        CapturedOutput captured;
        CHECK(ImportCsv(scratch, root, "--apply", captured) == TextImportCommandFailed);
        const StringView lines[] = {test.error};
        ExpectLines(captured.err.View(), Span<const StringView>(lines));
        CHECK(captured.out.View().IsEmpty());
        CHECK(scratch.Read(KoreanAlpha).View() == alphaBefore.View());
    }
}

} // namespace text_import_csv_tests_file
