#include "TextCheckTestSupport.h"

#include <LocalizationTools/TextExportCommandlet.h>
#include <Localization/CodeTextId.h>
#include <TextCatalog/CatalogInspection.h>

// text-export(Docs/Design/Localization 7.7절 "LZ3j 구현 규칙" — 내보내기 상태·내보내기 기록·
// text-export·PO 쓰기, 10.3절 "text-export PO(LZ3j1)"): 상태 일곱, PO 머리·메모(여러 줄)·인자·
// 한도·상태·발견·보조 지문·쓰인 자리(최대 5개, 같은 자리 한 번, 공백 경로), fuzzy·이전 원문,
// 이스케이프(`\ooo` 포함)·여러 줄, 기록 내용과 id(같은 날 같은 내용이면 같은 id, 충돌은 거부),
// 기록 루트, 언어·--out 폴더가 없으면 쓰지 않음, --only, Exports 폴더를 읽지 않음, lexer 오류·원문
// 합치기 실패면 쓰지 않음, 사용법 오류. CSV(10.3절 "text-export CSV(LZ3j3a)"): 주석 행·머리·열
// 열하나·따옴표·수식 막기, PO와 같은 id.
using namespace rocks;

namespace text_export_command_tests_file {

using namespace rocks::texttooltest;
using namespace rocks::textchecktest;

namespace {

// 시험 날짜(SyncDate와 같은 날)와 그 id 머리다.
constexpr StringView ExportDate = "--date=2026-12-15";
constexpr StringView ExportDateValue = "2026-12-15";
constexpr StringView ExportIdPrefix = "20261215-";

// 사용법 시험 한 번의 인자 수 상한이다.
constexpr usize ExportUsageArgsCapacity = 4;

// golden 조립 버퍼 크기다.
constexpr usize ExportGoldenBytes = 8192;

// text-export를 부르고 종료 코드를 돌려준다.
int32 RunExport(Span<const StringView> args, CapturedOutput& captured) {
    CommandletOutput output{&CapturedOutput::Write, &captured};
    auto ran = RunTextExportCommand(nullptr, args, output);
    CHECK(ran);
    return ran ? ran.Value() : -1;
}

// 원문의 보조 지문(16 hex)이다.
String Revision(StringView source) {
    StringBuilder<64> hex(TextAllocator());
    hex.AppendFormat("{:016x}", CodeTextSourceRevision(source));
    String out(TextAllocator());
    CHECK(out.TryAssign(hex.View()));
    return out;
}

// 상태 일곱을 모두 쓰는 저장소다(키 byte 순):
//   Alpha.Bye — translated
//   Alpha.Files — stale(translatedFrom이 여러 줄이고 제어 문자·DEL — `#|`의 `\ooo`), 인자
//                 Count: number
//   Alpha.Hello — reviewed, 메모 세 줄(빈 줄, 주석 안 `\r`), maxChars 20
//   Alpha.Lines — new, 여러 줄 원문·이스케이프, 인자 Gender: text
//   Beta.Bad — rejected(필드 거부 — 번역문 없음)
//   Beta.Go — unaccepted(translatedFrom 빈 값)
//   Beta.Stop — rejected(항목 검사 오류 — 번역문 있음)
//   Common.Ok — needs-review, 쓰인 자리 일곱(같은 줄 둘, 공백 경로 하나)
void MakeExportRepository(const CommandScratch& scratch, const String& root) {
    const StringView rules = "// rules\n";
    scratch.MakeFolder("Engine/Content/Localization/ko");
    scratch.Write("Core/Source/Runtime/Alpha/Alpha.Build.cs", rules);
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp",
                  "auto a = Loc(\"Alpha.Hello\", \"Hello {Name}\", {.note = \"Greets\\r the "
                  "player.\\n\\nShown once.\", .maxChars = 20});\n"
                  "auto b = Loc(\"Alpha.Bye\", \"Bye\");\n"
                  "auto c = Loc(\"Alpha.Lines\", \"{Gender, select, female {She} other {They}} "
                  "said \\\"q\\\"\\n\\tTwo\\\\\");\n"
                  "auto f = Loc(\"Alpha.Files\", \"{Count, plural, one {# file} other {# "
                  "files}}\");\n");
    scratch.Write("Engine/Source/Runtime/Beta/Beta.Build.cs", rules);
    scratch.Write("Engine/Source/Runtime/Beta/Private/Beta.cpp",
                  "auto g = Loc(\"Beta.Go\", \"Go home\");\n"
                  "auto s = Loc(\"Beta.Stop\", \"Stop\");\n"
                  "auto x = Loc(\"Beta.Bad\", \"Bad\");\n");
    scratch.Write("Engine/Source/Runtime/Ui/Ui.Build.cs", rules);
    scratch.Write("Engine/Source/Runtime/Ui/Private/Ui.cpp",
                  "auto o = Loc(\"Common.Ok\", \"OK\"); auto p = Loc(\"Common.Ok\", \"OK\");\n"
                  "auto o2 = Loc(\"Common.Ok\", \"OK\");\n"
                  "auto o3 = Loc(\"Common.Ok\", \"OK\");\n"
                  "auto o4 = Loc(\"Common.Ok\", \"OK\");\n"
                  "auto o5 = Loc(\"Common.Ok\", \"OK\");\n"
                  "auto o6 = Loc(\"Common.Ok\", \"OK\");\n");
    scratch.Write("Engine/Source/Runtime/Ui/Private/My Panel/Panel.cpp",
                  "auto o = Loc(\"Common.Ok\", \"OK\");\n");
    Sync(root);

    StringBuilder<1024> alpha(TextAllocator());
    alpha
        .Append("    \"Alpha.Hello\": { text: \"안녕 {Name}\", translatedFrom: \"Hello {Name}\", "
                "state: \"reviewed\", accepted: \"")
        .Append(TextAcceptanceHash("안녕 {Name}").View())
        .Append("\" },\n");
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    AppendAccepted(alpha, "Alpha.Files", "{Count, plural, other {파일 #개}}",
                   "Old\\u0001\\nnew\\u007f");
    WriteKorean(scratch, "Alpha", alpha.View());

    // Beta.Go는 translatedFrom이 빈 값이다(손으로 넣은 번역 — `#|` 없음).
    StringBuilder<1024> beta(TextAllocator());
    beta.Append("    \"Beta.Go\": { text: \"집에 가\", translatedFrom: \"\" },\n"
                "    \"Beta.Stop\": { text: \"멈춤 {Nom}\", translatedFrom: \"Stop\" },\n"
                "    \"Beta.Bad\": { text: 5, translatedFrom: \"Bad\" },\n");
    WriteKorean(scratch, "Beta", beta.View());

    StringBuilder<1024> ui(TextAllocator());
    ui.Append(
          "    \"Common.Ok\": { text: \"확인\", translatedFrom: \"OK\", state: \"needs-review\", "
          "accepted: \"")
        .Append(TextAcceptanceHash("확인").View())
        .Append("\" },\n");
    WriteKorean(scratch, "Ui", ui.View());
}

// 기록 항목 하나다(text가 없으면 translation은 빈 값).
void AppendRecordText(StringBuilderBase& out, StringView key, StringView source, StringView text,
                      bool hasText, bool last) {
    out.Append("    \"")
        .Append(key)
        .Append("\": {\n      \"sourceRevision\": \"")
        .Append(Revision(source).View())
        .Append("\",\n      \"translation\": \"")
        .Append(hasText ? StringView(TextAcceptanceHash(text).View()) : StringView())
        .Append(last ? StringView("\"\n    }\n") : StringView("\"\n    },\n"));
}

// 기록 파일 내용이다. id가 비면 id 줄을 뺀다(id 해시의 입력).
void AppendRecord(StringBuilderBase& out, StringView id, StringView texts) {
    out.Append("{\n  \"format\": 1,\n  \"culture\": \"ko\",\n");
    if (!id.IsEmpty()) {
        out.Append("  \"id\": \"").Append(id).Append("\",\n");
    }

    out.Append("  \"date\": \"")
        .Append(ExportDateValue)
        .Append("\",\n  \"texts\": {\n")
        .Append(texts)
        .Append("  }\n}\n");
}

// texts로 id(`20261215-<id를 뺀 기록의 해시>`)를 만든다.
String RecordId(StringView texts) {
    StringBuilder<ExportGoldenBytes> body(TextAllocator());
    AppendRecord(body, StringView(), texts);
    CHECK(body.Status());
    String id(TextAllocator());
    CHECK(id.TryAssign(ExportIdPrefix));
    CHECK(id.TryAppend(TextAcceptanceHash(body.View()).View()));
    return id;
}

String RecordPath(StringView id) {
    String path(TextAllocator());
    CHECK(path.TryAssign("Engine/Content/Localization/ko/Exports/"));
    CHECK(path.TryAppend(id));
    CHECK(path.TryAppend(".json5"));
    return path;
}

// 출력·파일이 golden과 같은지 본다(다르면 내용을 보여 준다).
void ExpectText(StringView actual, StringView golden, const CapturedOutput& captured) {
    CHECK(actual == golden);
    if (actual != golden) {
        printf("--- actual\n%.*s--- golden\n%.*s", static_cast<int>(actual.ByteCount()),
               actual.Data(), static_cast<int>(golden.ByteCount()), golden.Data());
        Show(captured);
    }
}

// 출력 줄 `(export <id>)`의 id다(없으면 빈 값).
String ExportedId(const CapturedOutput& captured) {
    const StringView marker = "(export ";
    const StringView text = captured.out.View();
    String id(TextAllocator());
    const usize at = text.Find(marker, StringComparison::CaseSensitive);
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

bool FolderExists(const CommandScratch& scratch, StringView relative) {
    const String path = scratch.Path(relative);
    bool exists = false;
    CHECK(platform::PhysicalFileSystem().DirectoryExists(path.View().Data(),
                                                         path.View().ByteCount(), exists));
    return exists;
}

// PO 항목의 `#. rocks-base:` 줄이다.
void AppendBase(StringBuilderBase& out, StringView source, StringView text, bool hasText) {
    out.Append("#. rocks-base: ")
        .Append(Revision(source).View())
        .Append(" ")
        .Append(hasText ? StringView(TextAcceptanceHash(text).View()) : StringView("-"))
        .Append("\n");
}

constexpr StringView AlphaFile = "Core/Source/Runtime/Alpha/Private/Alpha.cpp";
constexpr StringView BetaFile = "Engine/Source/Runtime/Beta/Private/Beta.cpp";
constexpr StringView UiFile = "Engine/Source/Runtime/Ui/Private/Ui.cpp";
constexpr StringView LinesSource =
    "{Gender, select, female {She} other {They}} said \"q\"\n\tTwo\\";
constexpr StringView FilesSource = "{Count, plural, one {# file} other {# files}}";
constexpr StringView FilesText = "{Count, plural, other {파일 #개}}";
constexpr StringView CalcFile = "Engine/Source/Runtime/Calc/Private/Calc.cpp";
constexpr StringView TwoSource = "{Count, plural, other {#}} {Gender, select, other {x}}";

} // namespace

// PO 전체와 기록: 상태 일곱, 항목 차례(메모·인자·한도·상태·발견·보조 지문·쓰인 자리·fuzzy·이전
// 원문), 이스케이프·여러 줄, 쓰인 자리 최대 5개(같은 자리 한 번, 공백 경로는 `#. used:`).
TEST(TextExport_PoAndRecordGolden) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeExportRepository(scratch, root);
    const String out = RootArgument(scratch, "--out=", "ko.po");

    const StringView args[] = {root.View(), "--culture=ko", out.View(), ExportDate};
    CapturedOutput captured;
    CHECK(RunExport(Span<const StringView>(args), captured) == TextExportCommandSuccess);

    StringBuilder<ExportGoldenBytes> texts(TextAllocator());
    AppendRecordText(texts, "Alpha.Bye", "Bye", "잘 가", true, false);
    AppendRecordText(texts, "Alpha.Files", FilesSource, FilesText, true, false);
    AppendRecordText(texts, "Alpha.Hello", "Hello {Name}", "안녕 {Name}", true, false);
    AppendRecordText(texts, "Alpha.Lines", LinesSource, StringView(), false, false);
    AppendRecordText(texts, "Beta.Bad", "Bad", StringView(), false, false);
    AppendRecordText(texts, "Beta.Go", "Go home", "집에 가", true, false);
    AppendRecordText(texts, "Beta.Stop", "Stop", "멈춤 {Nom}", true, false);
    AppendRecordText(texts, "Common.Ok", "OK", "확인", true, true);
    CHECK(texts.Status());
    const String id = RecordId(texts.View());

    StringBuilder<ExportGoldenBytes> record(TextAllocator());
    AppendRecord(record, id.View(), texts.View());
    CHECK(record.Status());
    ExpectText(scratch.Read(RecordPath(id.View()).View()).View(), record.View(), captured);

    StringBuilder<ExportGoldenBytes> po(TextAllocator());
    po.Append("msgid \"\"\nmsgstr \"\"\n"
              "\"Project-Id-Version: Rocks\\n\"\n"
              "\"Language: ko\\n\"\n"
              "\"MIME-Version: 1.0\\n\"\n"
              "\"Content-Type: text/plain; charset=UTF-8\\n\"\n"
              "\"Content-Transfer-Encoding: 8bit\\n\"\n"
              "\"X-Generator: Rocks text-export\\n\"\n"
              "\"X-Rocks-Export-Id: ")
        .Append(id.View())
        .Append("\\n\"\n\n");
    po.Append("#. rocks-state: translated\n");
    AppendBase(po, "Bye", "잘 가", true);
    po.Append("#: ").Append(AlphaFile).Append(":2\n");
    po.Append("msgctxt \"Alpha.Bye\"\nmsgid \"Bye\"\nmsgstr \"잘 가\"\n\n");

    po.Append("#. arg Count: number\n#. rocks-state: stale\n");
    AppendBase(po, FilesSource, FilesText, true);
    po.Append("#: ").Append(AlphaFile).Append(":4\n");
    po.Append("#, fuzzy\n"
              "#| msgid \"\"\n"
              "#| \"Old\\001\\n\"\n"
              "#| \"new\\177\"\n"
              "msgctxt \"Alpha.Files\"\n"
              "msgid \"{Count, plural, one {# file} other {# files}}\"\n"
              "msgstr \"{Count, plural, other {파일 #개}}\"\n\n");

    po.Append("#. Greets\\015 the player.\n#.\n#. Shown once.\n#. MaxChars: 20\n"
              "#. rocks-state: reviewed\n");
    AppendBase(po, "Hello {Name}", "안녕 {Name}", true);
    po.Append("#: ").Append(AlphaFile).Append(":1\n");
    po.Append("msgctxt \"Alpha.Hello\"\nmsgid \"Hello {Name}\"\nmsgstr \"안녕 {Name}\"\n\n");

    po.Append("#. arg Gender: text\n#. rocks-state: new\n");
    AppendBase(po, LinesSource, StringView(), false);
    po.Append("#: ").Append(AlphaFile).Append(":3\n");
    po.Append("msgctxt \"Alpha.Lines\"\n"
              "msgid \"\"\n"
              "\"{Gender, select, female {She} other {They}} said \\\"q\\\"\\n\"\n"
              "\"\\tTwo\\\\\"\n"
              "msgstr \"\"\n\n");

    po.Append("#. rocks-state: rejected\n");
    AppendBase(po, "Bad", StringView(), false);
    po.Append("#: ").Append(BetaFile).Append(":3\n");
    po.Append("msgctxt \"Beta.Bad\"\nmsgid \"Bad\"\nmsgstr \"\"\n\n");

    po.Append("#. rocks-state: unaccepted\n");
    AppendBase(po, "Go home", "집에 가", true);
    po.Append("#: ").Append(BetaFile).Append(":1\n");
    po.Append("#, fuzzy\nmsgctxt \"Beta.Go\"\nmsgid \"Go home\"\nmsgstr \"집에 가\"\n\n");

    po.Append("#. rocks-state: rejected\n"
              "#. error: text 'Beta.Stop' uses argument 'Nom' that the source text does not "
              "have\n");
    AppendBase(po, "Stop", "멈춤 {Nom}", true);
    po.Append("#: ").Append(BetaFile).Append(":2\n");
    po.Append("#, fuzzy\nmsgctxt \"Beta.Stop\"\nmsgid \"Stop\"\nmsgstr \"멈춤 {Nom}\"\n\n");

    po.Append("#. rocks-state: needs-review\n");
    AppendBase(po, "OK", "확인", true);
    po.Append("#. used: Engine/Source/Runtime/Ui/Private/My Panel/Panel.cpp:1\n");
    for (uint32 line = 1; line <= 4; ++line) {
        po.Append("#: ").Append(UiFile).AppendFormat(":{}\n", line);
    }

    po.Append("#, fuzzy\nmsgctxt \"Common.Ok\"\nmsgid \"OK\"\nmsgstr \"확인\"\n");
    CHECK(po.Status());
    ExpectText(scratch.Read("ko.po").View(), po.View(), captured);

    StringBuilder<256> line(TextAllocator());
    line.Append("text-export ko: 8 texts to ")
        .Append(scratch.View())
        .Append("/ko.po (export ")
        .Append(id.View())
        .Append(")\n");
    ExpectText(captured.out.View(), line.View(), captured);
}

// CSV 한 행의 base 칸이다.
String CsvBase(StringView source, StringView text, bool hasText) {
    StringBuilder<64> base(TextAllocator());
    base.Append(Revision(source).View())
        .Append(" ")
        .Append(hasText ? StringView(TextAcceptanceHash(text).View()) : StringView("-"));
    String out(TextAllocator());
    CHECK(out.TryAssign(base.View()));
    return out;
}

// CSV 전체: BOM·CRLF, 주석 행 둘·머리, 상태 일곱과 열 열하나(메모만·발견만·메모와 오류·경고,
// 인자 하나·둘, 한도, 쓰인 자리, 이전 원문, 보조 지문), 따옴표가 필요한 칸(`,`·`"`·줄바꿈·CR),
// 수식 막기(`=`·`@`·`-`·탭으로 시작하는 값, `'=`로 시작하는 번역문, 막지 않는 `'quoted'`). 기록과
// id는 PO와 같다. --only도 CSV에 같다.
TEST(TextExport_CsvGolden) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    scratch.Write("Engine/Source/Runtime/Calc/Calc.Build.cs", "// rules\n");
    scratch.Write("Engine/Source/Runtime/Calc/Private/Calc.cpp",
                  "auto a = Loc(\"Calc.At\", \"@home\");\n"
                  "auto q = Loc(\"Calc.Quote\", \"'quoted'\");\n"
                  "auto s = Loc(\"Calc.Sum\", \"=SUM(A1)\");\n"
                  "auto t = Loc(\"Calc.Tab\", \"\\tTab\");\n"
                  "auto w = Loc(\"Calc.Two\", \"{Count, plural, other {#}} {Gender, select, other "
                  "{x}}\", {.note = \"Two.\"});\n");
    MakeExportRepository(scratch, root);
    StringBuilder<1024> calc(TextAllocator());
    AppendAccepted(calc, "Calc.At", "-집", "@home");
    AppendAccepted(calc, "Calc.Quote", "'인용'", "'quoted'");
    AppendAccepted(calc, "Calc.Sum", "'=합계", "=SUM(A1)");
    calc.Append("    \"Calc.Two\": { text: \"{Count, plural, other {#}} {Nom}\", translatedFrom: "
                "\"{Count, plural, other {#}} {Gender, select, other {x}}\" },\n");
    WriteKorean(scratch, "Calc", calc.View());
    const String out = RootArgument(scratch, "--out=", "ko.csv");
    const String po = RootArgument(scratch, "--out=", "ko.po");

    const StringView args[] = {root.View(), "--culture=ko", out.View(), ExportDate, "--format=csv"};
    CapturedOutput captured;
    CHECK(RunExport(Span<const StringView>(args), captured) == TextExportCommandSuccess);
    const String id = ExportedId(captured);
    const StringView poArgs[] = {root.View(), "--culture=ko", po.View(), ExportDate};
    CapturedOutput poCaptured;
    CHECK(RunExport(Span<const StringView>(poArgs), poCaptured) == TextExportCommandSuccess);
    CHECK(ExportedId(poCaptured).View() == id.View());

    StringBuilder<ExportGoldenBytes> csv(TextAllocator());
    csv.Append("\xEF\xBB\xBF# Language: ko\r\n# X-Rocks-Export-Id: ")
        .Append(id.View())
        .Append("\r\nkey,area,source,translation,state,note,args,maxChars,used,previousSource,"
                "base\r\n");
    csv.Append("Alpha.Bye,Alpha,Bye,잘 가,translated,,,,")
        .Append(AlphaFile)
        .Append(":2,,")
        .Append(CsvBase("Bye", "잘 가", true).View())
        .Append("\r\n");
    csv.Append("Alpha.Files,Alpha,\"{Count, plural, one {# file} other {# files}}\","
               "\"{Count, plural, other {파일 #개}}\",stale,,Count: number,,")
        .Append(AlphaFile)
        .Append(":4,\"Old\x01\nnew\x7f\",")
        .Append(CsvBase(FilesSource, FilesText, true).View())
        .Append("\r\n");
    csv.Append("Alpha.Hello,Alpha,Hello {Name},안녕 {Name},reviewed,"
               "\"Greets\r the player.\n\nShown once.\",,20,")
        .Append(AlphaFile)
        .Append(":1,,")
        .Append(CsvBase("Hello {Name}", "안녕 {Name}", true).View())
        .Append("\r\n");
    csv.Append("Alpha.Lines,Alpha,\"{Gender, select, female {She} other {They}} said "
               "\"\"q\"\"\n\tTwo\\\",,new,,Gender: text,,")
        .Append(AlphaFile)
        .Append(":3,,")
        .Append(CsvBase(LinesSource, StringView(), false).View())
        .Append("\r\n");
    csv.Append("Beta.Bad,Beta,Bad,,rejected,,,,")
        .Append(BetaFile)
        .Append(":3,,")
        .Append(CsvBase("Bad", StringView(), false).View())
        .Append("\r\n");
    csv.Append("Beta.Go,Beta,Go home,집에 가,unaccepted,,,,")
        .Append(BetaFile)
        .Append(":1,,")
        .Append(CsvBase("Go home", "집에 가", true).View())
        .Append("\r\n");
    csv.Append("Beta.Stop,Beta,Stop,멈춤 {Nom},rejected,error: text 'Beta.Stop' uses argument "
               "'Nom' that the source text does not have,,,")
        .Append(BetaFile)
        .Append(":2,,")
        .Append(CsvBase("Stop", "멈춤 {Nom}", true).View())
        .Append("\r\n");
    csv.Append("Calc.At,Calc,'@home,'-집,translated,,,,")
        .Append(CalcFile)
        .Append(":1,,")
        .Append(CsvBase("@home", "-집", true).View())
        .Append("\r\n");
    csv.Append("Calc.Quote,Calc,'quoted','인용',translated,,,,")
        .Append(CalcFile)
        .Append(":2,,")
        .Append(CsvBase("'quoted'", "'인용'", true).View())
        .Append("\r\n");
    csv.Append("Calc.Sum,Calc,'=SUM(A1),''=합계,translated,,,,")
        .Append(CalcFile)
        .Append(":3,,")
        .Append(CsvBase("=SUM(A1)", "'=합계", true).View())
        .Append("\r\n");
    csv.Append("Calc.Tab,Calc,'\tTab,,new,,,,")
        .Append(CalcFile)
        .Append(":4,,")
        .Append(CsvBase("\tTab", StringView(), false).View())
        .Append("\r\n");
    csv.Append("Calc.Two,Calc,\"")
        .Append(TwoSource)
        .Append("\",\"{Count, plural, other {#}} {Nom}\",rejected,\"Two.\n"
                "error: text 'Calc.Two' uses argument 'Nom' that the source text does not have\n"
                "warning: text 'Calc.Two' does not use argument 'Gender' of the source text\","
                "\"Count: number\nGender: text\",,")
        .Append(CalcFile)
        .Append(":5,,")
        .Append(CsvBase(TwoSource, "{Count, plural, other {#}} {Nom}", true).View())
        .Append("\r\n");
    csv.Append("Common.Ok,Common,OK,확인,needs-review,,,,"
               "\"Engine/Source/Runtime/Ui/Private/My Panel/Panel.cpp:1\n")
        .Append(UiFile)
        .Append(":1\n")
        .Append(UiFile)
        .Append(":2\n")
        .Append(UiFile)
        .Append(":3\n")
        .Append(UiFile)
        .Append(":4\",,")
        .Append(CsvBase("OK", "확인", true).View())
        .Append("\r\n");
    CHECK(csv.Status());
    ExpectText(scratch.Read("ko.csv").View(), csv.View(), captured);

    StringBuilder<256> line(TextAllocator());
    line.Append("text-export ko: 13 texts to ")
        .Append(scratch.View())
        .Append("/ko.csv (export ")
        .Append(id.View())
        .Append(")\n");
    ExpectText(captured.out.View(), line.View(), captured);

    // --only는 CSV에도 같다: new 둘만 행이 된다.
    const String onlyOut = RootArgument(scratch, "--out=", "new.csv");
    const StringView onlyArgs[] = {root.View(), "--culture=ko", onlyOut.View(),
                                   ExportDate,  "--format=csv", "--only=new"};
    CapturedOutput only;
    CHECK(RunExport(Span<const StringView>(onlyArgs), only) == TextExportCommandSuccess);
    CHECK(only.out.View().Contains("text-export ko: 2 texts to ", StringComparison::CaseSensitive));
    const String onlyCsv = scratch.Read("new.csv");
    CHECK(onlyCsv.View().Contains("base\r\nAlpha.Lines,", StringComparison::CaseSensitive));
    CHECK(onlyCsv.View().Contains("\r\nCalc.Tab,", StringComparison::CaseSensitive));
    CHECK(!onlyCsv.View().Contains("Calc.Sum", StringComparison::CaseSensitive));
    CHECK(!onlyCsv.View().Contains("Alpha.Bye", StringComparison::CaseSensitive));
}

// 같은 날 같은 내용이면 같은 id·같은 byte이고, 날짜가 다르면 id가 다르다. 빈 내보내기(넣을 항목
// 없음)도 기록과 파일을 쓴다. `\` 경로는 `/`로 읽는다.
TEST(TextExport_IdIsDeterministic) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    const String out = RootArgument(scratch, "--out=", "ko.po");

    const StringView args[] = {root.View(), "--culture=ko", out.View(), ExportDate};
    CapturedOutput first;
    CHECK(RunExport(Span<const StringView>(args), first) == TextExportCommandSuccess);
    const String firstPo = scratch.Read("ko.po");
    CapturedOutput second;
    CHECK(RunExport(Span<const StringView>(args), second) == TextExportCommandSuccess);
    CHECK(first.out.View() == second.out.View());
    CHECK(scratch.Read("ko.po").View() == firstPo.View());

    StringBuilder<ExportGoldenBytes> texts(TextAllocator());
    AppendRecordText(texts, "Alpha.Bye", "Bye", StringView(), false, false);
    AppendRecordText(texts, "Alpha.Hello", "Hello {Name}", StringView(), false, false);
    AppendRecordText(texts, "Common.Ok", "OK", StringView(), false, true);
    CHECK(texts.Status());
    const String id = RecordId(texts.View());
    CHECK(first.out.View().Contains(id.View(), StringComparison::CaseSensitive));
    CHECK(scratch.Read(RecordPath(id.View()).View()).View() != "<missing>");

    // 다른 날짜는 다른 id다(머리가 날짜). `\`·UTF-8 이름 경로도 쓴다.
    String backslash(TextAllocator());
    CHECK(backslash.TryAssign("--out="));
    CHECK(backslash.TryAppend(scratch.View()));
    CHECK(backslash.TryAppend("\\번역 other.po"));
    const StringView later[] = {root.View(), "--culture=ko", backslash.View(), "--date=2027-01-02",
                                "--only=reviewed"};
    CapturedOutput third;
    CHECK(RunExport(Span<const StringView>(later), third) == TextExportCommandSuccess);
    CHECK(
        third.out.View().Contains("text-export ko: 0 texts to ", StringComparison::CaseSensitive));
    CHECK(third.out.View().Contains("/번역 other.po (export 20270102-",
                                    StringComparison::CaseSensitive));
    const String other = scratch.Read("번역 other.po");
    CHECK(other.View().Contains("\"X-Rocks-Export-Id: 20270102-", StringComparison::CaseSensitive));
    CHECK(!other.View().Contains("msgctxt", StringComparison::CaseSensitive));
}

// --only: 상태 이름 목록과 todo(translated·reviewed를 뺀 다섯).
TEST(TextExport_OnlyStates) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeExportRepository(scratch, root);
    const String out = RootArgument(scratch, "--out=", "ko.po");

    struct Case {
        StringView only;
        StringView count;
        StringView keys;
    };

    const Case cases[] = {
        {"--only=todo", "6 texts", "Alpha.Files,Alpha.Lines,Beta.Bad,Beta.Go,Beta.Stop,Common.Ok,"},
        {"--only=reviewed,new", "2 texts", "Alpha.Hello,Alpha.Lines,"},
        {"--only=translated", "1 texts", "Alpha.Bye,"},
        {"--only=needs-review,stale", "2 texts", "Alpha.Files,Common.Ok,"},
        {"--only=rejected,unaccepted", "3 texts", "Beta.Bad,Beta.Go,Beta.Stop,"},
    };
    for (const Case& test : cases) {
        const StringView args[] = {root.View(), "--culture=ko", out.View(), ExportDate, test.only};
        CapturedOutput captured;
        CHECK(RunExport(Span<const StringView>(args), captured) == TextExportCommandSuccess);
        CHECK(captured.out.View().Contains(test.count, StringComparison::CaseSensitive));

        // msgctxt 키를 차례대로 모은다.
        const String po = scratch.Read("ko.po");
        StringBuilder<256> keys(TextAllocator());
        const StringView marker = "msgctxt \"";
        StringView rest = po.View();
        for (usize at = rest.Find(marker, StringComparison::CaseSensitive);
             at != StringView::NotFound; at = rest.Find(marker, StringComparison::CaseSensitive)) {
            rest = rest.SliceBytes(at + marker.ByteCount(),
                                   rest.ByteCount() - at - marker.ByteCount());
            const usize end = rest.Find("\"", StringComparison::CaseSensitive);
            keys.Append(rest.SliceBytes(0, end)).Append(",");
        }

        CHECK(keys.View() == test.keys);
        if (keys.View() != test.keys) {
            printf("--only case %.*s gave %.*s\n", static_cast<int>(test.only.ByteCount()),
                   test.only.Data(), static_cast<int>(keys.View().ByteCount()), keys.View().Data());
        }
    }
}

// 기록은 Exports 폴더에 있고 실행 중 읽기·검사용 읽기·text-sync·text-check가 읽지 않는다.
TEST(TextExport_ExportsFolderIsNotRead) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    const String out = RootArgument(scratch, "--out=", "ko.po");
    const StringView args[] = {root.View(), "--culture=ko", out.View(), ExportDate};
    CapturedOutput captured;
    CHECK(RunExport(Span<const StringView>(args), captured) == TextExportCommandSuccess);

    const String record = RecordPath(ExportedId(captured).View());
    const String recorded = scratch.Read(record.View());
    CHECK(recorded.View() != "<missing>");
    const String alpha = scratch.Read("Engine/Content/Localization/ko/Alpha.json5");
    Sync(root);
    CHECK(scratch.Read("Engine/Content/Localization/ko/Alpha.json5").View() == alpha.View());
    CHECK(scratch.Read(record.View()).View() == recorded.View());
    const StringView checkArgs[] = {root.View()};
    CapturedOutput checked;
    CHECK(RunCheck(Span<const StringView>(checkArgs), checked) == TextCheckCommandSuccess);
    if (!checked.err.View().IsEmpty()) {
        Show(checked);
    }

    CHECK(!checked.err.View().Contains("Exports", StringComparison::CaseSensitive));

    const String engine = scratch.Path("Engine/Content/Localization");
    const StringView roots[] = {engine.View()};
    auto ko = CultureTag::Parse("ko");
    CHECK(ko);
    auto read = ReadCultureCatalog(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                                   ko.Value(), TextCatalogReadMode::Preview);
    CHECK(read);
    CHECK(read && read.Value().diagnostics.IsEmpty());
    auto inspected = InspectCultureFiles(platform::PhysicalFileSystem(),
                                         Span<const StringView>(roots), ko.Value());
    CHECK(inspected);
    if (inspected) {
        CHECK(inspected.Value().diagnostics.IsEmpty());
        for (const String& file : inspected.Value().files) {
            CHECK(!file.View().Contains("Exports", StringComparison::CaseSensitive));
        }
    }
}

// --project가 있으면 기록은 프로젝트의 Exports 폴더에 쓴다(엔진에는 쓰지 않는다).
TEST(TextExport_RecordGoesToProject) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    scratch.Write("Game/Game.rocksproject", "{}\n");
    scratch.Write("Game/Source/Shooter/Shooter.Build.cs", "// rules\n");
    scratch.Write("Game/Source/Shooter/Private/Shooter.cpp",
                  "auto f = Loc(\"Shooter.Fire\", \"Fire\");\n");
    const String project = RootArgument(scratch, "--project=", "Game");
    const StringView syncArgs[] = {root.View(), project.View(), SyncDate};
    CapturedOutput synced;
    CommandletOutput output{&CapturedOutput::Write, &synced};
    auto ran = RunTextSyncCommand(nullptr, Span<const StringView>(syncArgs), output);
    CHECK(ran && ran.Value() == TextSyncCommandSuccess);

    // 프로젝트에 ko 폴더가 없으면 엔진에 쓴다(프로젝트에 ko를 만들지 않는다).
    const String out = RootArgument(scratch, "--out=", "ko.po");
    const StringView args[] = {root.View(), project.View(), "--culture=ko", out.View(), ExportDate};
    CapturedOutput inEngine;
    CHECK(RunExport(Span<const StringView>(args), inEngine) == TextExportCommandSuccess);
    CHECK(inEngine.out.View().Contains("text-export ko: 4 texts to ",
                                       StringComparison::CaseSensitive));
    const String id = ExportedId(inEngine);
    CHECK(scratch.Read(RecordPath(id.View()).View()).View() != "<missing>");
    CHECK(!FolderExists(scratch, "Game/Content/Localization/ko"));

    scratch.MakeFolder("Game/Content/Localization/ko");
    CapturedOutput captured;
    CHECK(RunExport(Span<const StringView>(args), captured) == TextExportCommandSuccess);
    CHECK(ExportedId(captured).View() == id.View());
    String inProject(TextAllocator());
    CHECK(inProject.TryAssign("Game/Content/Localization/ko/Exports/"));
    CHECK(inProject.TryAppend(id.View()));
    CHECK(inProject.TryAppend(".json5"));
    CHECK(scratch.Read(inProject.View()).View() ==
          scratch.Read(RecordPath(id.View()).View()).View());
}

// 어느 루트에도 언어 폴더가 없거나 --out 폴더가 없으면 아무것도 쓰지 않고 종료 1이다. --culture는
// 정규화하고 PO `Language`는 `_`로 쓴다.
TEST(TextExport_TargetsMustExist) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    const String out = RootArgument(scratch, "--out=", "ko.po");

    const StringView french[] = {root.View(), "--culture=fr", out.View(), ExportDate};
    CapturedOutput noCulture;
    CHECK(RunExport(Span<const StringView>(french), noCulture) == TextExportCommandFailed);
    ExpectText(noCulture.err.View(),
               "text-export: error: no root has the culture folder fr; create "
               "Content/Localization/fr in the project or the engine first\n",
               noCulture);
    CHECK(!FolderExists(scratch, "Engine/Content/Localization/fr"));
    CHECK(scratch.Read("ko.po").View() == "<missing>");

    const String missing = RootArgument(scratch, "--out=", "missing/ko.po");
    const StringView noFolder[] = {root.View(), "--culture=ko", missing.View(), ExportDate};
    CapturedOutput noOut;
    CHECK(RunExport(Span<const StringView>(noFolder), noOut) == TextExportCommandFailed);
    StringBuilder<256> expected(TextAllocator());
    expected.Append("text-export: error: the folder of --out does not exist: ")
        .Append(scratch.View())
        .Append("/missing\n");
    ExpectText(noOut.err.View(), expected.View(), noOut);
    CHECK(!FolderExists(scratch, "Engine/Content/Localization/ko/Exports"));
    CHECK(noOut.out.View().IsEmpty());

    scratch.MakeFolder("Engine/Content/Localization/pt-BR");
    const StringView portuguese[] = {root.View(), "--culture=PT_br", out.View(), ExportDate};
    CapturedOutput normalized;
    CHECK(RunExport(Span<const StringView>(portuguese), normalized) == TextExportCommandSuccess);
    CHECK(normalized.out.View().StartsWith("text-export pt-BR: 3 texts to ",
                                           StringComparison::CaseSensitive));
    CHECK(scratch.Read("ko.po").View().Contains("\"Language: pt_BR\\n\"",
                                                StringComparison::CaseSensitive));
    CHECK(FolderExists(scratch, "Engine/Content/Localization/pt-BR/Exports"));
}

// 같은 이름의 기록이 다른 내용이면(id 충돌) 덮어쓰지 않고 아무것도 쓰지 않는다.
TEST(TextExport_IdCollisionIsRefused) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    const String out = RootArgument(scratch, "--out=", "ko.po");
    const StringView args[] = {root.View(), "--culture=ko", out.View(), ExportDate};
    CapturedOutput first;
    CHECK(RunExport(Span<const StringView>(args), first) == TextExportCommandSuccess);
    const String id = ExportedId(first);
    const String record = RecordPath(id.View());
    scratch.Write(record.View(), "{}\n");

    const String other = RootArgument(scratch, "--out=", "other.po");
    const StringView again[] = {root.View(), "--culture=ko", other.View(), ExportDate};
    CapturedOutput captured;
    CHECK(RunExport(Span<const StringView>(again), captured) == TextExportCommandFailed);
    StringBuilder<256> expected(TextAllocator());
    expected.Append("text-export: error: the export record ")
        .Append(record.View())
        .Append(" already exists with other content (id collision); nothing was exported\n");
    ExpectText(captured.err.View(), expected.View(), captured);
    CHECK(scratch.Read(record.View()).View() == "{}\n");
    CHECK(scratch.Read("other.po").View() == "<missing>");
}

// lexer 오류가 있으면 아무것도 쓰지 않고 종료 1이다.
TEST(TextExport_ScanErrorWritesNothing) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp", "auto b = Loc(name, \"x\");\n");
    const String out = RootArgument(scratch, "--out=", "ko.po");
    const StringView args[] = {root.View(), "--culture=ko", out.View(), ExportDate};
    CapturedOutput captured;
    CHECK(RunExport(Span<const StringView>(args), captured) == TextExportCommandFailed);
    ExpectText(captured.err.View(),
               "Core/Source/Runtime/Alpha/Private/Alpha.cpp:1:14: error: argument 1 (key) of Loc "
               "is not a string literal\n"
               "text-export: 1 errors in code texts; nothing was exported\n",
               captured);
    CHECK(captured.out.View().IsEmpty());
    CHECK(scratch.Read("ko.po").View() == "<missing>");
}

// 원문 파일 둘의 같은 키가 다른 원문이면 쓰지 않고 종료 1이다.
TEST(TextExport_SourceMergeFailureWritesNothing) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    scratch.Write("Engine/Plugins/Tools/Zed/Zed.rocksplugin", "{}\n");
    MakeCleanRepository(scratch);
    Sync(root);
    scratch.Write("Engine/Plugins/Tools/Zed/Content/Localization/en/Zed.json5",
                  "{\n  format: 1,\n  culture: \"en\",\n  domain: \"Zed\",\n  texts: {\n"
                  "    \"Alpha.Hello\": { source: \"Hi {Name}\" },\n  },\n}\n");
    const String out = RootArgument(scratch, "--out=", "ko.po");
    const StringView args[] = {root.View(), "--culture=ko", out.View(), ExportDate};
    CapturedOutput captured;
    CHECK(RunExport(Span<const StringView>(args), captured) == TextExportCommandFailed);
    CHECK(captured.out.View().IsEmpty());
    CHECK(captured.err.View().Contains(
        "text-export: error: the source language files could not be merged; run text-check to "
        "see the conflicting texts\n",
        StringComparison::CaseSensitive));
    CHECK(scratch.Read("ko.po").View() == "<missing>");
}

// 사용법 오류는 종료 2이고 아무것도 쓰지 않는다.
TEST(TextExport_UsageErrors) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    const String out = RootArgument(scratch, "--out=", "ko.po");

    struct Case {
        StringView args[ExportUsageArgsCapacity];
        usize count;
        StringView reason;
    };

    const Case cases[] = {
        {{out.View()}, 1, "--culture is required"},
        {{"--culture=ko"}, 1, "--out is required"},
        {{"--culture=en", out.View()}, 2, "--culture must not name the source language en"},
        {{"--culture=!!", out.View()}, 2, "--culture has an invalid culture tag"},
        {{"--culture=ko", "--culture=ja", out.View()}, 3, "an option is given twice"},
        {{"--culture=ko", out.View(), "--only="}, 3, "an option has an empty value"},
        {{"--culture=ko", out.View(), "--format=xliff"}, 3, "--format xliff is not supported yet"},
        {{"--culture=ko", out.View(), "--format=CSV"}, 3, "--format must be po, xliff or csv"},
        {{"--culture=ko", out.View(), "--format=mo"}, 3, "--format must be po, xliff or csv"},
        {{"--culture=ko", out.View(), "--only=bogus"}, 3, "--only names an unknown state"},
        {{"--culture=ko", out.View(), "--only=new,"}, 3, "--only names an unknown state"},
        {{"--culture=ko", out.View(), "--only=todo,new"}, 3, "--only names a state twice"},
        {{"--culture=ko", out.View(), "--date=2026-13-01"},
         3,
         "--date must be a calendar date YYYY-MM-DD"},
        {{"--culture=ko", out.View(), "--verbose"}, 3, "unknown argument"},
        {{"--culture", out.View()}, 2, "unknown argument"},
    };
    for (const Case& test : cases) {
        StringView given[ExportUsageArgsCapacity + 1] = {root.View()};
        for (usize index = 0; index < test.count; ++index) {
            given[index + 1] = test.args[index];
        }

        CapturedOutput captured;
        CHECK(RunExport(Span<const StringView>(given, test.count + 1), captured) ==
              TextExportCommandUsage);
        StringBuilder<256> expected(TextAllocator());
        expected.Append("text-export: ").Append(test.reason).Append("\n");
        CHECK(captured.err.View().StartsWith(expected.View(), StringComparison::CaseSensitive));
        CHECK(captured.err.View().Contains("usage: text-export --culture=<tag> --out=<file>",
                                           StringComparison::CaseSensitive));
        if (!captured.err.View().StartsWith(expected.View(), StringComparison::CaseSensitive)) {
            Show(captured);
        }

        CHECK(captured.out.View().IsEmpty());
        CHECK(scratch.Read("ko.po").View() == "<missing>");
    }
}

} // namespace text_export_command_tests_file
