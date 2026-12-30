#include "TextExportTestSupport.h"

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
using namespace rocks::textexporttest;

// 날짜·기간·금액 인자의 형식은 PO·CSV의 인자 설명에 "date"·"duration"·"currency"로 나온다.
TEST(TextExport_ValueArgumentsAreDescribed) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    scratch.MakeFolder("Engine/Content/Localization/ko");
    scratch.Write("Core/Source/Runtime/Alpha/Alpha.Build.cs", "// rules\n");
    scratch.Write(
        "Core/Source/Runtime/Alpha/Private/Alpha.cpp",
        "auto a = Loc(\"Alpha.Saved\", \"Saved {When, date, ::MMMd} {Ratio, number, percent}\");\n"
        "auto b = Loc(\"Alpha.Took\", \"{Took, duration} {Price, number, currency}\");\n");
    Sync(root);

    const String po = RootArgument(scratch, "--out=", "ko.po");
    const StringView poArgs[] = {root.View(), "--culture=ko", po.View(), ExportDate};
    CapturedOutput captured;
    CHECK(RunExport(Span<const StringView>(poArgs), captured) == TextExportCommandSuccess);
    CHECK(scratch.Read("ko.po").View().Contains("#. arg Ratio: number\n#. arg When: date\n"));
    CHECK(scratch.Read("ko.po").View().Contains("#. arg Price: currency\n#. arg Took: duration\n"));

    const String csv = RootArgument(scratch, "--out=", "ko.csv");
    const StringView csvArgs[] = {root.View(), "--culture=ko", csv.View(), ExportDate,
                                  "--format=csv"};
    CHECK(RunExport(Span<const StringView>(csvArgs), captured) == TextExportCommandSuccess);
    CHECK(scratch.Read("ko.csv").View().Contains("\"Ratio: number\nWhen: date\""));
}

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
    scratch.Write("Game/Game.rocksproject", "{\"fileVersion\": 1, \"engineVersion\": \"0.1\"}\n");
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
               "text-export: 1 errors in code texts or module descriptors; nothing was exported\n",
               captured);
    CHECK(captured.out.View().IsEmpty());
    CHECK(scratch.Read("ko.po").View() == "<missing>");
}

// 원문 파일 둘의 같은 키가 다른 원문이면 쓰지 않고 종료 1이다.
TEST(TextExport_SourceMergeFailureWritesNothing) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    scratch.Write("Engine/Plugins/Tools/Zed/Zed.rocksplugin", PluginDescriptorText);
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
        {{"--culture=en-XA", out.View()},
         2,
         "--culture must not name the pseudo culture en-XA"
         " (pseudo text is generated from the source text and has no translation files)"},
        {{"--culture=!!", out.View()}, 2, "--culture has an invalid culture tag"},
        {{"--culture=ko", "--culture=ja", out.View()}, 3, "an option is given twice"},
        {{"--culture=ko", out.View(), "--only="}, 3, "an option has an empty value"},
        {{"--culture=ko", out.View(), "--format=XLIFF"}, 3, "--format must be po, xliff or csv"},
        {{"--culture=ko", out.View(), "--format=CSV"}, 3, "--format must be po, xliff or csv"},
        {{"--culture=ko", out.View(), "--format=mo"}, 3, "--format must be po, xliff or csv"},
        {{"--culture=ko", out.View(), "--only=bogus"}, 3, "--only names an unknown state"},
        {{"--culture=ko", out.View(), "--only=new,"}, 3, "--only names an unknown state"},
        {{"--culture=ko", out.View(), "--only=todo,new"}, 3, "--only names a state twice"},
        {{"--culture=ko", out.View(), "--scope=Code"},
         3,
         "--scope must be code, metadata or assets"},
        {{"--culture=ko", out.View(), "--scope=all"},
         3,
         "--scope must be code, metadata or assets"},
        {{"--culture=ko", out.View(), "--scope=asset"},
         3,
         "--scope must be code, metadata or assets"},
        {{"--culture=ko", out.View(), "--scope="}, 3, "an option has an empty value"},
        {{"--culture=ko", out.View(), "--scope=code", "--scope=metadata"},
         4,
         "an option is given twice"},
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
