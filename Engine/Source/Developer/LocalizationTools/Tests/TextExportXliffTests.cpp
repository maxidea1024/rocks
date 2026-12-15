#include "TextExportTestSupport.h"

#include <Core/Text/Xml.h>

// text-export XLIFF(Docs/Design/Localization 7.7절 "XLIFF 쓰기", 10.3절 "text-export XLIFF
// (LZ3j4b)"): 파일 머리·trans-unit 차례(원문·번역문 state·메모·인자·발견·쓰인 자리 최대 5개·이전
// 원문), 한도, 글자·속성 이스케이프(`&`·`<`·`>`·CR), 기록과 id는 PO와 같음, Core XML로 되읽기,
// --only·빈 내보내기, XML이 담을 수 없는 글자면 기록도 --out도 쓰지 않음.
using namespace rocks;

namespace text_export_xliff_tests_file {

using namespace rocks::texttooltest;
using namespace rocks::textchecktest;
using namespace rocks::textexporttest;

constexpr StringView XliffNamespace = "urn:oasis:names:tc:xliff:document:1.2";
constexpr StringView XliffUnitEnd = "      </trans-unit>\n";
constexpr StringView XliffFooter = "    </body>\n  </file>\n</xliff>\n";
constexpr StringView XliffMarkSource = "<b>A & B</b>";
constexpr StringView XliffMarkText = "<b>가 & 나</b>";
constexpr StringView XliffTwoText = "{Count, plural, other {#}} {Nom}";
constexpr StringView XliffHelloNote = "Greets\r the player.\n\nShown once.";

// 파일 머리(`<body>` 줄까지)다.
void AppendXliffHeader(StringBuilderBase& out, StringView id) {
    out.Append("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               "<xliff version=\"1.2\" xmlns=\"urn:oasis:names:tc:xliff:document:1.2\" "
               "xmlns:rocks=\"urn:rocks:localization\">\n"
               "  <file original=\"Rocks\" datatype=\"plaintext\" source-language=\"en\" "
               "target-language=\"ko\" rocks:export-id=\"")
        .Append(id)
        .Append("\">\n"
                "    <header>\n"
                "      <tool tool-id=\"rocks-text-export\" tool-name=\"Rocks text-export\"/>\n"
                "    </header>\n"
                "    <body>\n");
}

// trans-unit 시작 줄이다(maxChars가 0이면 maxwidth가 없다).
void AppendXliffUnit(StringBuilderBase& out, StringView key, StringView state, StringView source,
                     StringView text, bool hasText, uint32 maxChars) {
    out.Append("      <trans-unit id=\"")
        .Append(key)
        .Append("\" resname=\"")
        .Append(key)
        .Append("\" xml:space=\"preserve\"");
    if (maxChars != 0) {
        out.AppendFormat(" maxwidth=\"{}\" size-unit=\"char\"", maxChars);
    }

    out.Append(" rocks:state=\"")
        .Append(state)
        .Append("\" rocks:base=\"")
        .Append(Revision(source).View())
        .Append(" ")
        .Append(hasText ? StringView(TextAcceptanceHash(text).View()) : StringView("-"))
        .Append("\">\n");
}

// 쓰인 자리 하나다.
void AppendXliffContext(StringBuilderBase& out, StringView path, uint32 line) {
    out.Append("        <context-group purpose=\"location\"><context context-type=\"sourcefile\">")
        .Append(path)
        .AppendFormat("</context><context context-type=\"linenumber\">{}</context>"
                      "</context-group>\n",
                      line);
}

// 내보내기 저장소에 `<`·`&`·`>`가 든 번역(Calc.Mark)과 메모·인자 둘·발견 둘(Calc.Two)을 더하고,
// Alpha.Files의 이전 원문에서 XML이 담을 수 없는 U+0001을 뺀다(DEL은 담는다).
void MakeXliffRepository(const CommandScratch& scratch, const String& root) {
    scratch.Write("Engine/Source/Runtime/Calc/Calc.Build.cs", "// rules\n");
    scratch.Write("Engine/Source/Runtime/Calc/Private/Calc.cpp",
                  "auto m = Loc(\"Calc.Mark\", \"<b>A & B</b>\", {.note = \"x > y\"});\n"
                  "auto w = Loc(\"Calc.Two\", \"{Count, plural, other {#}} {Gender, select, other "
                  "{x}}\", {.note = \"Two.\"});\n");
    MakeExportRepository(scratch, root);
    StringBuilder<1024> alpha(TextAllocator());
    alpha
        .Append("    \"Alpha.Hello\": { text: \"안녕 {Name}\", translatedFrom: \"Hello {Name}\", "
                "state: \"reviewed\", accepted: \"")
        .Append(TextAcceptanceHash("안녕 {Name}").View())
        .Append("\" },\n");
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    AppendAccepted(alpha, "Alpha.Files", FilesText, "Old\\nnew\\u007f");
    WriteKorean(scratch, "Alpha", alpha.View());
    StringBuilder<1024> calc(TextAllocator());
    AppendAccepted(calc, "Calc.Mark", XliffMarkText, XliffMarkSource);
    calc.Append("    \"Calc.Two\": { text: \"{Count, plural, other {#}} {Nom}\", translatedFrom: "
                "\"{Count, plural, other {#}} {Gender, select, other {x}}\" },\n");
    WriteKorean(scratch, "Calc", calc.View());
}

// element의 첫 자식 글자 값이다(없으면 빈 값).
StringView XliffChildText(const XmlDocument& document, const XmlNode& element) {
    if (element.firstChild == IndexNone) {
        return StringView();
    }

    const XmlNode& child = document.nodes[element.firstChild];
    return child.kind == XmlNodeKind::Text ? document.View(child.value) : StringView();
}

// XLIFF 전체: 파일 머리, 상태 일곱과 trans-unit 차례(원문·`<target state>` 셋·메모·인자 하나·둘·
// 발견 오류·경고·쓰인 자리 최대 5개·이전 원문), maxwidth, 글자 이스케이프(`&`·`<`·`>`·CR — `"`와
// 탭·LF는 그대로). 기록·id는 PO와 같다. Core XML로 되읽으면 같은 값이다.
TEST(TextExport_XliffGolden) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeXliffRepository(scratch, root);
    const String out = RootArgument(scratch, "--out=", "ko.xlf");
    const String po = RootArgument(scratch, "--out=", "ko.po");

    const StringView args[] = {root.View(), "--culture=ko", out.View(), ExportDate,
                               "--format=xliff"};
    CapturedOutput captured;
    CHECK(RunExport(Span<const StringView>(args), captured) == TextExportCommandSuccess);
    const String id = ExportedId(captured);
    const StringView poArgs[] = {root.View(), "--culture=ko", po.View(), ExportDate};
    CapturedOutput poCaptured;
    CHECK(RunExport(Span<const StringView>(poArgs), poCaptured) == TextExportCommandSuccess);
    CHECK(ExportedId(poCaptured).View() == id.View());

    StringBuilder<ExportGoldenBytes> xliff(TextAllocator());
    AppendXliffHeader(xliff, id.View());
    AppendXliffUnit(xliff, "Alpha.Bye", "translated", "Bye", "잘 가", true, 0);
    xliff.Append("        <source>Bye</source>\n"
                 "        <target state=\"translated\">잘 가</target>\n");
    AppendXliffContext(xliff, AlphaFile, 2);
    xliff.Append(XliffUnitEnd);

    AppendXliffUnit(xliff, "Alpha.Files", "stale", FilesSource, FilesText, true, 0);
    xliff.Append("        <source>{Count, plural, one {# file} other {# files}}</source>\n"
                 "        <target state=\"needs-review-translation\">{Count, plural, other "
                 "{파일 #개}}</target>\n"
                 "        <note from=\"rocks-args\">Count: number</note>\n");
    AppendXliffContext(xliff, AlphaFile, 4);
    xliff.Append("        <alt-trans alttranstype=\"previous-version\"><source>Old\nnew\x7f"
                 "</source><target>{Count, plural, other {파일 #개}}</target></alt-trans>\n");
    xliff.Append(XliffUnitEnd);

    AppendXliffUnit(xliff, "Alpha.Hello", "reviewed", "Hello {Name}", "안녕 {Name}", true, 20);
    xliff.Append(
        "        <source>Hello {Name}</source>\n"
        "        <target state=\"final\">안녕 {Name}</target>\n"
        "        <note from=\"developer\">Greets&#13; the player.\n\nShown once.</note>\n");
    AppendXliffContext(xliff, AlphaFile, 1);
    xliff.Append(XliffUnitEnd);

    AppendXliffUnit(xliff, "Alpha.Lines", "new", LinesSource, StringView(), false, 0);
    xliff.Append("        <source>")
        .Append(LinesSource)
        .Append("</source>\n"
                "        <note from=\"rocks-args\">Gender: text</note>\n");
    AppendXliffContext(xliff, AlphaFile, 3);
    xliff.Append(XliffUnitEnd);

    AppendXliffUnit(xliff, "Beta.Bad", "rejected", "Bad", StringView(), false, 0);
    xliff.Append("        <source>Bad</source>\n");
    AppendXliffContext(xliff, BetaFile, 3);
    xliff.Append(XliffUnitEnd);

    AppendXliffUnit(xliff, "Beta.Go", "unaccepted", "Go home", "집에 가", true, 0);
    xliff.Append("        <source>Go home</source>\n"
                 "        <target state=\"needs-review-translation\">집에 가</target>\n");
    AppendXliffContext(xliff, BetaFile, 1);
    xliff.Append(XliffUnitEnd);

    AppendXliffUnit(xliff, "Beta.Stop", "rejected", "Stop", "멈춤 {Nom}", true, 0);
    xliff.Append("        <source>Stop</source>\n"
                 "        <target state=\"needs-review-translation\">멈춤 {Nom}</target>\n"
                 "        <note from=\"rocks-check\">error: text 'Beta.Stop' uses argument 'Nom' "
                 "that the source text does not have</note>\n");
    AppendXliffContext(xliff, BetaFile, 2);
    xliff.Append(XliffUnitEnd);

    AppendXliffUnit(xliff, "Calc.Mark", "translated", XliffMarkSource, XliffMarkText, true, 0);
    xliff.Append("        <source>&lt;b&gt;A &amp; B&lt;/b&gt;</source>\n"
                 "        <target state=\"translated\">&lt;b&gt;가 &amp; 나&lt;/b&gt;</target>\n"
                 "        <note from=\"developer\">x &gt; y</note>\n");
    AppendXliffContext(xliff, CalcFile, 1);
    xliff.Append(XliffUnitEnd);

    AppendXliffUnit(xliff, "Calc.Two", "rejected", TwoSource, XliffTwoText, true, 0);
    xliff.Append("        <source>")
        .Append(TwoSource)
        .Append("</source>\n"
                "        <target state=\"needs-review-translation\">")
        .Append(XliffTwoText)
        .Append("</target>\n"
                "        <note from=\"developer\">Two.</note>\n"
                "        <note from=\"rocks-args\">Count: number\nGender: text</note>\n"
                "        <note from=\"rocks-check\">error: text 'Calc.Two' uses argument 'Nom' "
                "that the source text does not have</note>\n"
                "        <note from=\"rocks-check\">warning: text 'Calc.Two' does not use "
                "argument 'Gender' of the source text</note>\n");
    AppendXliffContext(xliff, CalcFile, 2);
    xliff.Append(XliffUnitEnd);

    AppendXliffUnit(xliff, "Common.Ok", "needs-review", "OK", "확인", true, 0);
    xliff.Append("        <source>OK</source>\n"
                 "        <target state=\"needs-review-translation\">확인</target>\n");
    AppendXliffContext(xliff, "Engine/Source/Runtime/Ui/Private/My Panel/Panel.cpp", 1);
    for (uint32 line = 1; line <= 4; ++line) {
        AppendXliffContext(xliff, UiFile, line);
    }

    xliff.Append(XliffUnitEnd).Append(XliffFooter);
    CHECK(xliff.Status());
    const String written = scratch.Read("ko.xlf");
    ExpectText(written.View(), xliff.View(), captured);

    StringBuilder<256> line(TextAllocator());
    line.Append("text-export ko: 10 texts to ")
        .Append(scratch.View())
        .Append("/ko.xlf (export ")
        .Append(id.View())
        .Append(")\n");
    ExpectText(captured.out.View(), line.View(), captured);

    // Core XML로 되읽는다: 머리 속성, trans-unit 열, CR·이스케이프가 원래 값으로 돌아온다.
    XmlDocument document(TextAllocator());
    XmlError error(TextAllocator());
    auto read = TryParseXml(written.View(), document, error);
    REQUIRE(read);
    REQUIRE(read.Value());
    CHECK(document.IsElement(document.nodes[0], XliffNamespace, "xliff"));
    usize units = 0;
    bool sawHelloNote = false;
    bool sawMark = false;
    for (const XmlNode& node : document.nodes) {
        if (document.IsElement(node, XliffNamespace, "file")) {
            const XmlAttribute* language =
                document.FindAttribute(node, StringView(), "target-language");
            REQUIRE(language != nullptr);
            CHECK(document.View(language->value) == "ko");
            const XmlAttribute* exportId =
                document.FindAttribute(node, "urn:rocks:localization", "export-id");
            REQUIRE(exportId != nullptr);
            CHECK(document.View(exportId->value) == id.View());
        }

        if (!document.IsElement(node, XliffNamespace, "trans-unit")) {
            continue;
        }

        ++units;
        const XmlAttribute* key = document.FindAttribute(node, StringView(), "id");
        REQUIRE(key != nullptr);
        const XmlAttribute* space = document.FindAttribute(node, XmlNamespaceUri, "space");
        REQUIRE(space != nullptr);
        CHECK(document.View(space->value) == "preserve");
        for (usize child = node.firstChild; child != IndexNone;
             child = document.nodes[child].nextSibling) {
            const XmlNode& element = document.nodes[child];
            if (document.View(key->value) == "Alpha.Hello" &&
                document.IsElement(element, XliffNamespace, "note")) {
                CHECK(XliffChildText(document, element) == XliffHelloNote);
                sawHelloNote = true;
            }

            if (document.View(key->value) == "Calc.Mark" &&
                document.IsElement(element, XliffNamespace, "target")) {
                CHECK(XliffChildText(document, element) == XliffMarkText);
                sawMark = true;
            }
        }
    }

    CHECK(units == 10);
    CHECK(sawHelloNote);
    CHECK(sawMark);
}

// --only에 든 항목만 쓰고, 빈 내보내기는 빈 `<body>`다.
TEST(TextExport_XliffOnlyAndEmpty) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeXliffRepository(scratch, root);
    const String out = RootArgument(scratch, "--out=", "ko.xlf");

    const StringView args[] = {root.View(), "--culture=ko",   out.View(),
                               ExportDate,  "--format=xliff", "--only=new"};
    CapturedOutput captured;
    CHECK(RunExport(Span<const StringView>(args), captured) == TextExportCommandSuccess);
    const String id = ExportedId(captured);
    StringBuilder<ExportGoldenBytes> xliff(TextAllocator());
    AppendXliffHeader(xliff, id.View());
    AppendXliffUnit(xliff, "Alpha.Lines", "new", LinesSource, StringView(), false, 0);
    xliff.Append("        <source>")
        .Append(LinesSource)
        .Append("</source>\n"
                "        <note from=\"rocks-args\">Gender: text</note>\n");
    AppendXliffContext(xliff, AlphaFile, 3);
    xliff.Append(XliffUnitEnd).Append(XliffFooter);
    CHECK(xliff.Status());
    ExpectText(scratch.Read("ko.xlf").View(), xliff.View(), captured);

    CommandScratch clean;
    const String cleanRoot = RootArgument(clean);
    MakeCleanRepository(clean);
    Sync(cleanRoot);
    const String cleanOut = RootArgument(clean, "--out=", "ko.xlf");
    const StringView emptyArgs[] = {cleanRoot.View(), "--culture=ko",   cleanOut.View(),
                                    ExportDate,       "--format=xliff", "--only=reviewed"};
    CapturedOutput emptyCaptured;
    CHECK(RunExport(Span<const StringView>(emptyArgs), emptyCaptured) == TextExportCommandSuccess);
    const String emptyId = ExportedId(emptyCaptured);
    StringBuilder<ExportGoldenBytes> empty(TextAllocator());
    AppendXliffHeader(empty, emptyId.View());
    empty.Append(XliffFooter);
    CHECK(empty.Status());
    ExpectText(clean.Read("ko.xlf").View(), empty.View(), emptyCaptured);
    CHECK(emptyCaptured.out.View().StartsWith("text-export ko: 0 texts to ",
                                              StringComparison::CaseSensitive));

    // 지역 태그는 정규화한 태그 그대로 target-language다.
    clean.MakeFolder("Engine/Content/Localization/pt-BR");
    const String regionOut = RootArgument(clean, "--out=", "pt-BR.xlf");
    const StringView regionArgs[] = {cleanRoot.View(), "--culture=pt-br", regionOut.View(),
                                     ExportDate,       "--format=xliff",  "--only=reviewed"};
    CapturedOutput regionCaptured;
    CHECK(RunExport(Span<const StringView>(regionArgs), regionCaptured) ==
          TextExportCommandSuccess);
    CHECK(clean.Read("pt-BR.xlf")
              .View()
              .Contains("source-language=\"en\" target-language=\"pt-BR\" rocks:export-id=\"",
                        StringComparison::CaseSensitive));
}

// XML이 담을 수 없는 글자(이전 원문의 U+0001, 항목 검사가 거부한 번역문의 U+0001)가 든 항목을
// 내보내면 항목마다 오류 줄(키 순)과 종료 1이고 기록도 --out도 쓰지 않는다(있던 --out은 그대로).
// 그 항목을 --only로 빼면 쓴다.
TEST(TextExport_XliffUnholdableWritesNothing) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeExportRepository(scratch, root);
    StringBuilder<1024> beta(TextAllocator());
    beta.Append("    \"Beta.Go\": { text: \"집\\u0001\", translatedFrom: \"\" },\n"
                "    \"Beta.Stop\": { text: \"멈춤 {Nom}\", translatedFrom: \"Stop\" },\n"
                "    \"Beta.Bad\": { text: 5, translatedFrom: \"Bad\" },\n");
    WriteKorean(scratch, "Beta", beta.View());
    constexpr StringView previous = "previous export\n";
    scratch.Write("ko.xlf", previous);
    const String out = RootArgument(scratch, "--out=", "ko.xlf");

    const StringView args[] = {root.View(), "--culture=ko", out.View(), ExportDate,
                               "--format=xliff"};
    CapturedOutput captured;
    CHECK(RunExport(Span<const StringView>(args), captured) == TextExportCommandFailed);
    const StringView files = "text-export: error: text 'Alpha.Files' has a character that XML "
                             "cannot hold; use --format=po\n";
    const StringView go = "text-export: error: text 'Beta.Go' has a character that XML cannot "
                          "hold; use --format=po\n";
    const StringView err = captured.err.View();
    const usize filesAt = err.Find(files, StringComparison::CaseSensitive);
    const usize goAt = err.Find(go, StringComparison::CaseSensitive);
    CHECK(filesAt != StringView::NotFound);
    CHECK(goAt != StringView::NotFound);
    CHECK(filesAt < goAt);
    CHECK(captured.out.View().IsEmpty());
    CHECK(scratch.Read("ko.xlf").View() == previous);
    CHECK(!FolderExists(scratch, "Engine/Content/Localization/ko/Exports"));
    if (filesAt == StringView::NotFound || goAt == StringView::NotFound) {
        Show(captured);
    }

    const StringView kept[] = {root.View(), "--culture=ko",   out.View(),
                               ExportDate,  "--format=xliff", "--only=reviewed"};
    CapturedOutput keptCaptured;
    CHECK(RunExport(Span<const StringView>(kept), keptCaptured) == TextExportCommandSuccess);
    CHECK(scratch.Read("ko.xlf").View().Contains("<trans-unit id=\"Alpha.Hello\"",
                                                 StringComparison::CaseSensitive));
    CHECK(FolderExists(scratch, "Engine/Content/Localization/ko/Exports"));
}

} // namespace text_export_xliff_tests_file
