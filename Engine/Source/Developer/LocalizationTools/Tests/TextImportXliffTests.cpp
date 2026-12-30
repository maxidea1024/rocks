#include "TextImportTestSupport.h"

// text-import XLIFF(Docs/Design/Localization 7.7절 "LZ3j 구현 규칙" — XLIFF 읽기, 10장 "text-import
// XLIFF(LZ3j4c)"): 내보낸 XLIFF 왕복(PO·CSV와 같은 파일), 도구가 바꾼 꼴(접두 바꿈·group 감쌈·mrk
// 분절·속성 순서와 작은따옴표·들여쓰기·대문자 확장자), target state 판정(10 상태·`x-`·없음·모르는
// 값·빈 값·`x-`만·`x-` 뒤 공백), group 머리 메타 요소 넘김, 판정 1·2 문구(id 없음·키 문법·source
// 없음·둘·target 둘·inline 요소), 원문 바뀜 문구와 --trust-unbased, 기준 지문(file의 export id·
// rocks:base·다른 URI의 rocks 접두), 파일 오류(XML 문법 자리·XLIFF 아님·판·file 0·2·원문 언어 없음·
// 빈 값·다름·file 자식·body 0·2·body 안 모르는 요소와 글자·target-language 없음·빈 값·다른 언어·
// id 꼴·겹친 오류의 차례·오류 줄 하나).
using namespace rocks;

namespace text_import_xliff_tests_file {

using namespace rocks::texttooltest;
using namespace rocks::textchecktest;
using namespace rocks::textimporttest;

namespace {

constexpr StringView XliffName = "ko.xlf";

// 내보낸 XLIFF의 Alpha.Hello 원문 줄(번역 없음)과 Common.Ok 번역 줄(확인 요청)이다.
constexpr StringView HelloSource = "<source>Hello {Name}</source>\n";
constexpr StringView OkTarget = "<target state=\"needs-review-translation\">확인</target>";

// 손으로 쓴 파일의 머리(`<xliff>`·`<file>`·`<body>` 세 줄)와 끝이다.
constexpr StringView XliffOpen = "<xliff xmlns=\"urn:oasis:names:tc:xliff:document:1.2\" "
                                 "xmlns:rocks=\"urn:rocks:localization\" version=\"1.2\">\n";
constexpr StringView XliffClose = "</body></file></xliff>\n";

// ko.xlf(또는 name)를 가져온다(--root·파일·--culture=ko, extra가 있으면 그 뒤에).
int32 ImportXliff(const CommandScratch& scratch, const String& root, StringView extra,
                  CapturedOutput& captured, StringView name = XliffName) {
    const String xliff = scratch.Path(name);
    const StringView args[] = {root.View(), xliff.View(), "--culture=ko", extra};
    const usize count = sizeof(args) / sizeof(args[0]);
    return RunImport(Span<const StringView>(args, extra.IsEmpty() ? count - 1 : count), captured);
}

// text에서 needle이 있는 줄 번호(1부터)다.
usize LineOf(StringView text, StringView needle) {
    const usize at = text.Find(needle, StringComparison::CaseSensitive);
    CHECK(at != StringView::NotFound);
    usize line = 1;
    for (usize index = 0; index < at && at != StringView::NotFound; ++index) {
        line += text.Data()[index] == '\n' ? 1 : 0;
    }

    return line;
}

// 손으로 쓴 파일이다: 머리(file 속성 fileAttributes) 세 줄, body 줄들, 끝.
String HandFile(StringView fileAttributes, StringView body) {
    StringBuilder<ImportTextBytes> file(TextAllocator());
    file.Append(XliffOpen)
        .Append("<file original=\"Rocks\" source-language=\"en\"")
        .Append(fileAttributes)
        .Append(">\n<body>\n")
        .Append(body)
        .Append(XliffClose);
    CHECK(file.Status());
    String out(TextAllocator());
    CHECK(out.TryAssign(file.View()));
    return out;
}

} // namespace

// 내보낸 XLIFF를 채워 돌려준다: 미리보기는 판정만, --apply는 PO·CSV 왕복과 같은 파일을 쓴다(state
// 없는 새 번역은 쓰고, 확인 요청 번역을 state translated로 돌려준 것은 확정이고 경고가 없다). 같은
// 파일을 다시 가져오면 모두 같음이다.
TEST(TextImport_XliffRoundTrip) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    (void)ExportKorean(scratch, root, XliffName, ExportXliffFormat);
    ReplaceOnce(scratch, XliffName, HelloSource,
                "<source>Hello {Name}</source>\n        <target>안녕 {Name}</target>\n");
    ReplaceOnce(scratch, XliffName, OkTarget, "<target state=\"translated\">확인</target>");
    const String alphaBefore = scratch.Read(KoreanAlpha);

    CapturedOutput previewed;
    CHECK(ImportXliff(scratch, root, StringView(), previewed) == TextImportCommandSuccess);
    CHECK(previewed.out.View() ==
          "would import Alpha.Hello (Engine/Content/Localization/ko/Alpha.json5)\n"
          "would import Common.Ok (Engine/Content/Localization/ko/Ui.json5)\n"
          "text-import ko: 2 imported, 0 cleared, 1 unchanged, 0 not reviewed, 0 empty, 0 "
          "conflicts, 0 refused (preview; add --apply to write)\n");
    CHECK(previewed.err.View().IsEmpty());
    if (!previewed.err.View().IsEmpty()) {
        Show(previewed);
    }

    CHECK(scratch.Read(KoreanAlpha).View() == alphaBefore.View());

    CapturedOutput applied;
    CHECK(ImportXliff(scratch, root, "--apply", applied) == TextImportCommandSuccess);
    CHECK(applied.err.View().IsEmpty());
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    AppendAccepted(alpha, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    ExpectFile(scratch, KoreanAlpha, SyncedKorean("Alpha", alpha.View()).View());
    StringBuilder<1024> ui(TextAllocator());
    AppendAccepted(ui, "Common.Ok", "확인", "OK");
    ExpectFile(scratch, KoreanUi, SyncedKorean("Ui", ui.View()).View());

    CapturedOutput again;
    CHECK(ImportXliff(scratch, root, "--apply", again) == TextImportCommandSuccess);
    ExpectEnd(again, "text-import ko: 0 imported, 0 cleared, 3 unchanged, 0 not reviewed, 0 empty, "
                     "0 conflicts, 0 refused\n");
}

// 번역 도구가 다시 저장한 꼴: 다른 접두(`x:`·`r:`), group 감쌈(머리의 note·context-group·
// count-group·prop-group은 넘어감), mrk 분절(이어 붙임), 속성 순서와 작은따옴표, 들여쓰기 없음,
// 소문자 encoding, 대문자 확장자. 기준은 file의 export id다.
TEST(TextImport_XliffToolLayouts) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    const String id = ExportKorean(scratch, root, XliffName, ExportXliffFormat);
    StringBuilder<ImportTextBytes> xliff(TextAllocator());
    xliff
        .Append("<?xml version='1.0' encoding='utf-8'?>\n"
                "<x:xliff xmlns:x='urn:oasis:names:tc:xliff:document:1.2' "
                "xmlns:r='urn:rocks:localization' version='1.2'>\n"
                "<x:file target-language='ko' r:export-id='")
        .Append(id.View())
        .Append("' source-language='en' datatype='plaintext' original='Rocks'>\n"
                "<x:header/><x:body><x:group id='g1'><x:note>a group note</x:note>"
                "<x:context-group/><x:count-group name='c'/><x:prop-group/><x:group id='g2'>\n"
                "<x:trans-unit id='Alpha.Hello' approved='yes'><x:source>Hello {Name}</x:source>"
                "<x:target state='translated'><x:mrk mtype='seg' mid='1'>안녕 </x:mrk>"
                "<x:mrk mtype='seg' mid='2'><x:mrk mtype='term'>{Name}</x:mrk></x:mrk></x:target>"
                "<x:note>from a tool</x:note></x:trans-unit>\n"
                "</x:group></x:group>\n"
                "<x:trans-unit id='Common.Ok'><x:target state='signed-off'>확인</x:target>"
                "<x:source>OK</x:source></x:trans-unit>\n"
                "</x:body></x:file></x:xliff>");
    CHECK(xliff.Status());
    scratch.Write("ko.XLIFF", xliff.View());

    CapturedOutput applied;
    CHECK(ImportXliff(scratch, root, "--apply", applied, "ko.XLIFF") == TextImportCommandSuccess);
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
    AppendAccepted(alpha, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    ExpectFile(scratch, KoreanAlpha, SyncedKorean("Alpha", alpha.View()).View());
    StringBuilder<1024> ui(TextAllocator());
    AppendAccepted(ui, "Common.Ok", "확인", "OK");
    ExpectFile(scratch, KoreanUi, SyncedKorean("Ui", ui.View()).View());
}

// target state 판정: 확인 요청 번역을 그대로 돌려줄 때 XLIFF 1.2 상태 가운데 translated·
// signed-off·final은 확정, 나머지 일곱과 `x-` 확장과 state 없음은 검토 안 됨, 모르는 값(대소문자
// 다름)·빈 값·`x-`만·`x-` 뒤 공백은 거부(자리는 `<trans-unit`)다. 검토 안 된 상태면 고친 번역도
// 쓰지 않는다.
TEST(TextImport_XliffTargetState) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    (void)ExportKorean(scratch, root, XliffName, ExportXliffFormat);
    const String exported = scratch.Read(XliffName);
    const usize okLine = LineOf(exported.View(), "<trans-unit id=\"Common.Ok\"");

    constexpr StringView NotReviewedEnd =
        "0 imported, 0 cleared, 1 unchanged, 1 not reviewed, 1 empty, 0 conflicts, 0 refused";
    constexpr StringView ImportedEnd =
        "1 imported, 0 cleared, 1 unchanged, 0 not reviewed, 1 empty, 0 conflicts, 0 refused";
    constexpr StringView RefusedEnd =
        "0 imported, 0 cleared, 1 unchanged, 0 not reviewed, 1 empty, 0 conflicts, 1 refused";

    struct Case {
        StringView target;
        StringView end;
        StringView error;
    };

    const Case cases[] = {
        {OkTarget, NotReviewedEnd, StringView()},
        {"<target>확인</target>", NotReviewedEnd, StringView()},
        {"<target state=\"new\">확인</target>", NotReviewedEnd, StringView()},
        {"<target state=\"needs-translation\">확인</target>", NotReviewedEnd, StringView()},
        {"<target state=\"needs-adaptation\">확인</target>", NotReviewedEnd, StringView()},
        {"<target state=\"needs-l10n\">확인</target>", NotReviewedEnd, StringView()},
        {"<target state=\"needs-review-adaptation\">확인</target>", NotReviewedEnd, StringView()},
        {"<target state=\"needs-review-l10n\">확인</target>", NotReviewedEnd, StringView()},
        {"<target state=\"x-checked\">확인</target>", NotReviewedEnd, StringView()},
        {"<target state=\"needs-review-translation\">승인</target>", NotReviewedEnd, StringView()},
        {"<target state=\"translated\">확인</target>", ImportedEnd, StringView()},
        {"<target state=\"signed-off\">확인</target>", ImportedEnd, StringView()},
        {"<target state=\"final\">확인</target>", ImportedEnd, StringView()},
        {"<target>승인</target>", ImportedEnd, StringView()},
        {"<target state=\"Translated\">확인</target>", RefusedEnd,
         ":7: error: text 'Common.Ok' has the target state 'Translated', which is not an XLIFF "
         "1.2 state\n"},
        {"<target state=\"\">확인</target>", RefusedEnd,
         ":7: error: text 'Common.Ok' has the target state '', which is not an XLIFF 1.2 state\n"},
        {"<target state=\"x-\">확인</target>", RefusedEnd,
         ":7: error: text 'Common.Ok' has the target state 'x-', which is not an XLIFF 1.2 "
         "state\n"},
        {"<target state=\"x-a b\">확인</target>", RefusedEnd,
         ":7: error: text 'Common.Ok' has the target state 'x-a b', which is not an XLIFF 1.2 "
         "state\n"},
    };
    for (const Case& test : cases) {
        scratch.Write(XliffName, exported.View());
        ReplaceOnce(scratch, XliffName, OkTarget, test.target);
        CapturedOutput captured;
        CHECK(ImportXliff(scratch, root, StringView(), captured) ==
              (test.error.IsEmpty() ? TextImportCommandSuccess : TextImportCommandFailed));
        StringBuilder<256> end(TextAllocator());
        end.Append("text-import ko: ")
            .Append(test.end)
            .Append(" (preview; add --apply to write)\n");
        ExpectEnd(captured, end.View());
        if (test.error.IsEmpty()) {
            CHECK(captured.err.View().IsEmpty());
            continue;
        }

        StringBuilder<256> line(TextAllocator());
        line.Append(XliffName).AppendFormat(":{}", okLine).Append(test.error);
        const StringView lines[] = {line.View()};
        ExpectLines(captured.err.View(), Span<const StringView>(lines));
    }
}

// 항목 거부(자리는 `<trans-unit`의 `<`): id 없음, 키 문법 아님, source 없음·둘, target 둘, source·
// target 안의 inline 요소(어느 네임스페이스든), 원문이 내보낸 뒤 바뀜. 판정 2는 원문 찾기 앞이다.
TEST(TextImport_XliffUnitRefusals) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    const String id = ExportKorean(scratch, root, XliffName, ExportXliffFormat);
    StringBuilder<ImportTextBytes> attributes(TextAllocator());
    attributes.Append(" target-language=\"ko\" rocks:export-id=\"").Append(id.View()).Append("\"");
    CHECK(attributes.Status());
    const String file = HandFile(
        attributes.View(),
        "<trans-unit><source>x</source></trans-unit>\n"
        "<trans-unit id=\"bad key\"><source>x</source></trans-unit>\n"
        "<trans-unit id=\"Alpha.None\"><target>x</target></trans-unit>\n"
        "<trans-unit id=\"Alpha.Twice\"><source>x</source><source>y</source></trans-unit>\n"
        "<trans-unit id=\"Alpha.Targets\"><source>x</source><target>a</target><target>b</target>"
        "</trans-unit>\n"
        "  <trans-unit id=\"Alpha.Hello\"><source>Hello {Name}</source><target>안녕 <g id=\"1\">"
        "{Name}</g></target></trans-unit>\n"
        "<trans-unit id=\"Common.Ok\" xmlns:h=\"urn:html\"><source>O<mrk mtype=\"x\"><h:b>K</h:b>"
        "</mrk></source><target>확인</target></trans-unit>\n"
        "<trans-unit id=\"Alpha.Bye\"><source>Bye!</source><target>안녕히</target></trans-unit>\n");
    scratch.Write(XliffName, file.View());

    CapturedOutput captured;
    CHECK(ImportXliff(scratch, root, "--apply", captured) == TextImportCommandFailed);
    const StringView lines[] = {
        "ko.xlf:4:1: error: the trans-unit has no id (text key)\n",
        "ko.xlf:5:1: error: id 'bad key' is not a text key or a text id in the standard form\n",
        "ko.xlf:6:1: error: the trans-unit of text 'Alpha.None' needs one source and at most one "
        "target\n",
        "ko.xlf:7:1: error: the trans-unit of text 'Alpha.Twice' needs one source and at most one "
        "target\n",
        "ko.xlf:8:1: error: the trans-unit of text 'Alpha.Targets' needs one source and at most "
        "one target\n",
        "ko.xlf:9:3: error: text 'Alpha.Hello' has the inline element <g>; Rocks texts are plain "
        "text\n",
        "ko.xlf:10:1: error: text 'Common.Ok' has the inline element <h:b>; Rocks texts are plain "
        "text\n",
        "ko.xlf:11:1: error: text 'Alpha.Bye' has a source that was changed after the export\n",
    };
    ExpectLines(captured.err.View(), Span<const StringView>(lines));
    ExpectEnd(captured, "text-import ko: 0 imported, 0 cleared, 0 unchanged, 0 not reviewed, 0 "
                        "empty, 0 conflicts, 8 refused\n");
}

// 기준 지문: export id를 지운 파일은 rocks:base가 기준이다. 둘 다 없으면(또는 `rocks` 접두가 다른
// URI면) 기준 모름이고, --trust-unbased면 지금 저장소가 기준이다(원문이 다르면 거부).
TEST(TextImport_XliffBase) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    const String id = ExportKorean(scratch, root, XliffName, ExportXliffFormat);
    StringBuilder<128> idAttribute(TextAllocator());
    idAttribute.Append(" rocks:export-id=\"").Append(id.View()).Append("\"");
    CHECK(idAttribute.Status());
    ReplaceOnce(scratch, XliffName, idAttribute.View(), StringView());
    ReplaceOnce(scratch, XliffName, HelloSource,
                "<source>Hello {Name}</source>\n        <target>안녕 {Name}</target>\n");

    CapturedOutput based;
    CHECK(ImportXliff(scratch, root, StringView(), based) == TextImportCommandSuccess);
    CHECK(based.err.View().IsEmpty());
    ExpectEnd(based, "text-import ko: 1 imported, 0 cleared, 1 unchanged, 1 not reviewed, 0 "
                     "empty, 0 conflicts, 0 refused (preview; add --apply to write)\n");

    const String file = HandFile(" target-language=\"ko\"",
                                 "<trans-unit id=\"Alpha.Hello\"><source>Hello {Name}!</source>"
                                 "<target>안녕</target></trans-unit>\n"
                                 "<trans-unit id=\"Alpha.Bye\" rocks:base=\"nope\"><source>Bye"
                                 "</source><target>안녕히</target></trans-unit>\n");
    scratch.Write(XliffName, file.View());
    CapturedOutput unbased;
    CHECK(ImportXliff(scratch, root, StringView(), unbased) == TextImportCommandFailed);
    const StringView refused[] = {
        "ko.xlf:4:1: error: text 'Alpha.Hello' has no base",
        "ko.xlf:5:1: error: text 'Alpha.Bye' has no base",
    };
    ExpectLines(unbased.err.View(), Span<const StringView>(refused));
    ExpectEnd(unbased, "text-import ko: 0 imported, 0 cleared, 0 unchanged, 0 not reviewed, 0 "
                       "empty, 0 conflicts, 2 refused (preview; add --apply to write)\n");

    // `rocks` 접두를 다른 URI에 묶으면 export-id는 Rocks 속성이 아니다(접두가 아니라 URI로 찾는다).
    StringBuilder<ImportTextBytes> otherUri(TextAllocator());
    otherUri.Append(" target-language=\"ko\" xmlns:rocks=\"urn:other\"").Append(idAttribute.View());
    CHECK(otherUri.Status());
    const String other = HandFile(otherUri.View(), "<trans-unit id=\"Alpha.Hello\"><source>Hello "
                                                   "{Name}</source><target>안녕</target>"
                                                   "</trans-unit>\n");
    scratch.Write(XliffName, other.View());
    CapturedOutput otherCaptured;
    CHECK(ImportXliff(scratch, root, StringView(), otherCaptured) == TextImportCommandFailed);
    const StringView otherLines[] = {"ko.xlf:4:1: error: text 'Alpha.Hello' has no base"};
    ExpectLines(otherCaptured.err.View(), Span<const StringView>(otherLines));

    scratch.Write(XliffName, file.View());
    CapturedOutput trusted;
    CHECK(ImportXliff(scratch, root, "--trust-unbased", trusted) == TextImportCommandFailed);
    const StringView lines[] = {
        "ko.xlf:4:1: error: text 'Alpha.Hello' has a source that is not the current source text\n",
    };
    ExpectLines(trusted.err.View(), Span<const StringView>(lines));
    ExpectEnd(trusted, "text-import ko: 1 imported, 0 cleared, 0 unchanged, 0 not reviewed, 0 "
                       "empty, 0 conflicts, 1 refused (preview; add --apply to write)\n");
}

// 파일 오류: 오류 줄 하나만 내고 아무것도 쓰지 않고 종료 1이다.
TEST(TextImport_XliffFileErrors) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeImportRepository(scratch, root);
    const String alphaBefore = scratch.Read(KoreanAlpha);
    const String language = HandFile(" target-language=\"ja\"", StringView());
    const String noLanguage = HandFile(StringView(), StringView());
    const String badId = HandFile(" target-language=\"ko\" rocks:export-id=\"nope\"", StringView());
    const String bin = HandFile(" target-language=\"ko\"", "  <bin-unit id=\"b\"/>\n");
    const String text = HandFile(" target-language=\"ko\"", "x\n");
    const String note = HandFile(" target-language=\"ko\"", "<group/><note>n</note>\n");
    const String emptyLanguage = HandFile(" target-language=\"\"", StringView());
    // 오류가 겹치면 앞 차례가 나온다: 본문 구조가 target-language보다, 언어가 id 꼴보다 먼저다.
    const String binNoLanguage = HandFile(StringView(), "  <bin-unit id=\"b\"/>\n");
    const String languageBadId =
        HandFile(" target-language=\"ja\" rocks:export-id=\"nope\"", StringView());
    StringBuilder<ImportTextBytes> fileText(TextAllocator());
    fileText.Append(XliffOpen).Append(
        "<file source-language=\"en\" target-language=\"ko\">x<body/></file></xliff>");
    CHECK(fileText.Status());
    StringBuilder<ImportTextBytes> outsideUnit(TextAllocator());
    outsideUnit.Append(XliffOpen).Append(
        "<file source-language=\"en\" target-language=\"ko\">\n"
        "<trans-unit id=\"Alpha.Hello\"><source>Hello {Name}</source></trans-unit><body/><body/>"
        "</file></xliff>");
    CHECK(outsideUnit.Status());

    struct Case {
        StringView file;
        StringView error;
    };

    const Case cases[] = {
        {"<xliff version=\"1.2\">\n  <file>\n", "ko.xlf:2:3: error: the element <file> is not "
                                                "closed\n"},
        {"<?xml version=\"1.0\"?><!DOCTYPE xliff><xliff/>",
         "ko.xlf:1:22: error: a DOCTYPE is not supported\n"},
        {"<xliff version=\"1.2\"/>", "ko.xlf: error: the file is not XLIFF 1.2\n"},
        {"<xliff xmlns=\"urn:oasis:names:tc:xliff:document:1.2\" version=\"2.0\"/>",
         "ko.xlf: error: the file is not XLIFF 1.2\n"},
        {"<xliff xmlns=\"urn:oasis:names:tc:xliff:document:1.2\" version=\"1.2\"/>",
         "ko.xlf: error: the file has 0 file elements; Rocks exports one\n"},
        {"<xliff xmlns=\"urn:oasis:names:tc:xliff:document:1.2\" version=\"1.2\"><file "
         "source-language=\"en\"><body/></file><file source-language=\"en\"><body/></file>"
         "</xliff>",
         "ko.xlf: error: the file has 2 file elements; Rocks exports one\n"},
        {"<xliff xmlns=\"urn:oasis:names:tc:xliff:document:1.2\" version=\"1.2\"><file "
         "source-language=\"fr\" target-language=\"ko\"><body/></file></xliff>",
         "ko.xlf: error: the source language is 'fr', not en\n"},
        {"<xliff xmlns=\"urn:oasis:names:tc:xliff:document:1.2\" version=\"1.2\"><file "
         "target-language=\"ko\"><body/></file></xliff>",
         "ko.xlf: error: the file element has no source-language\n"},
        {"<xliff xmlns=\"urn:oasis:names:tc:xliff:document:1.2\" version=\"1.2\"><file "
         "source-language=\"\" target-language=\"ko\"><body/></file></xliff>",
         "ko.xlf: error: the file element has no source-language\n"},
        {"<xliff xmlns=\"urn:oasis:names:tc:xliff:document:1.2\" version=\"1.2\"><file "
         "source-language=\"fr\" target-language=\"ko\"><header/></file></xliff>",
         "ko.xlf: error: the source language is 'fr', not en\n"},
        {"<xliff xmlns=\"urn:oasis:names:tc:xliff:document:1.2\" version=\"1.2\"><file "
         "source-language=\"en\" target-language=\"ko\"><header/></file></xliff>",
         "ko.xlf: error: the file element needs one body\n"},
        {"<xliff xmlns=\"urn:oasis:names:tc:xliff:document:1.2\" version=\"1.2\"><file "
         "source-language=\"en\" target-language=\"ko\"><body/><body/></file></xliff>",
         "ko.xlf: error: the file element needs one body\n"},
        {fileText.View(), "ko.xlf:2:49: error: the file element has text outside its body\n"},
        {outsideUnit.View(),
         "ko.xlf:3:1: error: the file element has an unexpected <trans-unit> element\n"},
        {bin.View(), "ko.xlf:4:3: error: <body> has an unexpected <bin-unit> element\n"},
        {binNoLanguage.View(), "ko.xlf:4:3: error: <body> has an unexpected <bin-unit> element\n"},
        {text.View(), "ko.xlf:3:7: error: <body> has text outside trans-unit elements\n"},
        {note.View(), "ko.xlf:4:9: error: <body> has an unexpected <note> element\n"},
        {noLanguage.View(), "ko.xlf: error: the file element has no target-language\n"},
        {emptyLanguage.View(), "ko.xlf: error: the file element has no target-language\n"},
        {language.View(), "ko.xlf: error: the file is for the language 'ja', not ko\n"},
        {languageBadId.View(), "ko.xlf: error: the file is for the language 'ja', not ko\n"},
        {badId.View(),
         "ko.xlf: error: the export id attribute has 'nope', which is not an export id\n"},
    };
    for (const Case& test : cases) {
        scratch.Write(XliffName, test.file);
        CapturedOutput captured;
        CHECK(ImportXliff(scratch, root, "--apply", captured) == TextImportCommandFailed);
        CHECK(captured.err.View() == test.error);
        if (captured.err.View() != test.error) {
            Show(captured);
        }

        CHECK(captured.out.View().IsEmpty());
        CHECK(scratch.Read(KoreanAlpha).View() == alphaBefore.View());
    }
}

} // namespace text_import_xliff_tests_file
