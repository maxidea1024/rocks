#include "TextExportTestSupport.h"
#include "TextImportTestSupport.h"
#include "TextMetadataTestSupport.h"

// 도구의 메타데이터 내보내기·가져오기(Docs/Design/Localization 7.7절 "LZ5a2c2 구현 규칙", 10.3절
// "도구의 메타데이터 내보내기·가져오기(LZ5a2c2)"): text-export의 차례(코드 문구 다음 모듈·키 순)·
// 문맥(PO `#.`·CSV `note`·XLIFF `<note from="developer">`)·CSV `area`·기록·`--scope`, text-import의
// 메타데이터 키(PO·CSV·XLIFF 왕복, 글자 그대로 검사, 새 Meta 파일·폴더, 키 거부, 범위별 거부 파일).
using namespace rocks;

namespace text_metadata_exchange_tests_file {

using namespace rocks::texttooltest;
using namespace rocks::textchecktest;
using namespace rocks::textexporttest;
using namespace rocks::textimporttest;
using namespace rocks::textmetadatatest;

namespace {

// Zoom 모듈(문맥이 빈 원문 하나, ko 항목 없음)이다. 키는 Animation의 LoopKey보다 앞서지만 모듈
// 이름이 뒤라 마지막에 나온다.
constexpr StringView ZoomKey = "05000000-0000-4000-8000-000000000001";
constexpr StringView ExchangeKoreanZoom = "Engine/Content/Localization/ko/Meta/Zoom.json5";
constexpr StringView ExchangePoName = "ko.po";
// Pan 모듈(새 Meta 파일 시험)이다.
constexpr StringView ExchangePanKey = "06000000-0000-4000-8000-000000000001";
constexpr StringView ExchangeKoreanPan = "Engine/Content/Localization/ko/Meta/Pan.json5";

// 원문 바뀜이 없는 수동 PO 머리다(--trust-unbased로 가져온다).
constexpr StringView ExchangePoHeader = "msgid \"\"\nmsgstr \"\"\n\"Language: ko\\n\"\n\n";

// Help 항목의 whitespace 경고(검사용 읽기의 발견)다.
constexpr StringView ExchangeHelpWarning =
    "text '10000000-0000-4000-8000-000000000002' has 0 leading and 1 trailing whitespace "
    "characters, but the source text has 0 and 0";

// 메타데이터 저장소에 Zoom 모듈 원문을 더한다.
void AddZoomModule(const CommandScratch& scratch) {
    StringBuilder<256> zoom(TextAllocator());
    AppendMetaSource(zoom, ZoomKey, "Zoom", "");
    WriteMetaFile(scratch, MetaSourceFolder, "en", "Zoom", zoom.View());
}

// PO 항목 하나다(빈 note면 메모 줄이 없다, previous가 비지 않으면 `#|` 줄).
void AppendExchangeUnit(StringBuilderBase& out, StringView key, StringView note, StringView state,
                        StringView finding, StringView source, StringView text, bool hasText,
                        bool fuzzy, StringView previous) {
    out.Append("\n");
    if (!note.IsEmpty()) {
        out.Append("#. ").Append(note).Append("\n");
    }

    out.Append("#. rocks-state: ").Append(state).Append("\n");
    if (!finding.IsEmpty()) {
        out.Append("#. ").Append(finding).Append("\n");
    }

    AppendBase(out, source, text, hasText);
    if (fuzzy) {
        out.Append("#, fuzzy\n");
    }

    if (!previous.IsEmpty()) {
        out.Append("#| msgid \"").Append(previous).Append("\"\n");
    }

    out.Append("msgctxt \"")
        .Append(key)
        .Append("\"\nmsgid \"")
        .Append(source)
        .Append("\"\nmsgstr \"")
        .Append(text)
        .Append("\"\n");
}

// 메타데이터 기록 항목(Animation, Lighting, Zoom 차례)이다.
String MetadataRecordTexts() {
    StringBuilder<ExportGoldenBytes> texts(TextAllocator());
    AppendRecordText(texts, LoopKey, "Loop", "반복", true, false);
    AppendRecordText(texts, LightKey, "Light brightness", "빛 밝기", true, false);
    AppendRecordText(texts, HelpKey, HelpSource, HelpText, true, false);
    AppendRecordText(texts, RadiusKey, "Radius", StringView(), false, false);
    AppendRecordText(texts, SpeedKey, "Speed", "속도", true, false);
    AppendRecordText(texts, IntensityKey, "Intensity", "세기", true, false);
    AppendRecordText(texts, ZoomKey, "Zoom", StringView(), false, true);
    CHECK(texts.Status());
    String out(TextAllocator());
    CHECK(out.TryAssign(texts.View()));
    return out;
}

// scope 인자(빈 값이면 없음 — 마지막 인자를 뺀다)로 format 내보내고 출력을 captured에 둔다.
int32 ExportMetadata(const CommandScratch& scratch, const String& root, StringView name,
                     StringView format, StringView scope, CapturedOutput& captured) {
    const String out = RootArgument(scratch, "--out=", name);
    const StringView args[] = {root.View(), "--culture=ko", out.View(), ExportDate, format, scope};
    const usize count = sizeof(args) / sizeof(args[0]) - (scope.IsEmpty() ? 1 : 0);
    return RunExport(Span<const StringView>(args, count), captured);
}

// 텍스트에서 first가 second보다 앞에 있는지 본다.
void ExpectBefore(StringView text, StringView first, StringView second) {
    const usize firstAt = text.Find(first, StringComparison::CaseSensitive);
    const usize secondAt = text.Find(second, StringComparison::CaseSensitive);
    CHECK(firstAt != StringView::NotFound);
    CHECK(secondAt != StringView::NotFound);
    CHECK(firstAt < secondAt);
}

// msgid 줄 다음의 빈 msgstr을 채운다.
void FillPo(const CommandScratch& scratch, StringView source, StringView text) {
    StringBuilder<256> from(TextAllocator());
    from.Append("msgid \"").Append(source).Append("\"\nmsgstr \"\"");
    StringBuilder<256> to(TextAllocator());
    to.Append("msgid \"").Append(source).Append("\"\nmsgstr \"").Append(text).Append("\"");
    CHECK(from.Status());
    CHECK(to.Status());
    ReplaceOnce(scratch, ExchangePoName, from.View(), to.View());
}

// `<동사> <키> (<언어 파일>)` 줄이다.
String ImportedLine(StringView verb, StringView key, StringView file) {
    StringBuilder<256> line(TextAllocator());
    line.Append(verb).Append(" ").Append(key).Append(" (").Append(file).Append(")\n");
    CHECK(line.Status());
    String out(TextAllocator());
    CHECK(out.TryAssign(line.View()));
    return out;
}

// 통째로 거부된 언어 파일 때문에 새로 쓰지 않는 항목의 오류 줄이다(line은 msgctxt 줄).
String RejectedFileLine(uint32 line, StringView key) {
    StringBuilder<256> out(TextAllocator());
    out.AppendFormat(":{}:1: error: text '", line)
        .Append(key)
        .Append("' has no ko entry, but a ko translation file is rejected and may have it; fix it "
                "with text-check first\n");
    CHECK(out.Status());
    String value(TextAllocator());
    CHECK(value.TryAssign(out.View()));
    return value;
}

} // namespace

// PO: --scope=metadata는 메타데이터만 모듈 순(Animation, Lighting, Zoom — Zoom 키가 가장 앞서도
// 마지막)으로 낸다. 메모 자리는 문맥이고(빈 문맥은 줄이 없다) 쓰인 자리·인자·한도 줄은 없다.
// 상태·발견·보조 지문·fuzzy·이전 원문은 코드 문구와 같다. 기록은 같은 차례다.
TEST(TextMetaExchange_ExportPoOrderAndContext) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeMetaRepository(scratch, root);
    AddZoomModule(scratch);
    CapturedOutput captured;
    CHECK(ExportMetadata(scratch, root, ExchangePoName, ExportPoFormat, "--scope=metadata",
                         captured) == TextExportCommandSuccess);
    const String texts = MetadataRecordTexts();
    const String id = RecordId(texts.View());
    CHECK(ExportedId(captured).View() == id.View());
    CHECK(captured.out.View().Contains("text-export ko: 7 texts to ",
                                       StringComparison::CaseSensitive));

    StringBuilder<ExportGoldenBytes> golden(TextAllocator());
    golden
        .Append("msgid \"\"\nmsgstr \"\"\n\"Project-Id-Version: Rocks\\n\"\n\"Language: ko\\n\"\n"
                "\"MIME-Version: 1.0\\n\"\n\"Content-Type: text/plain; charset=UTF-8\\n\"\n"
                "\"Content-Transfer-Encoding: 8bit\\n\"\n\"X-Generator: Rocks text-export\\n\"\n"
                "\"X-Rocks-Export-Id: ")
        .Append(id.View())
        .Append("\\n\"\n");
    AppendExchangeUnit(golden, LoopKey, "AnimationClip.loop.DisplayName", "translated",
                       StringView(), "Loop", "반복", true, false, StringView());
    AppendExchangeUnit(golden, LightKey, "Light.intensity.DisplayName", "needs-review",
                       StringView(), "Light brightness", "빛 밝기", true, true, StringView());
    StringBuilder<256> warning(TextAllocator());
    warning.Append("warning: ").Append(ExchangeHelpWarning);
    CHECK(warning.Status());
    AppendExchangeUnit(golden, HelpKey, "Light.intensity.Help", "translated", warning.View(),
                       HelpSource, HelpText, true, false, StringView());
    AppendExchangeUnit(golden, RadiusKey, "Light.radius.DisplayName", "new", StringView(), "Radius",
                       StringView(), false, false, StringView());
    AppendExchangeUnit(golden, SpeedKey, "Light.speed.DisplayName", "unaccepted", StringView(),
                       "Speed", "속도", true, true, StringView());
    AppendExchangeUnit(golden, IntensityKey, "Light.power.DisplayName", "stale", StringView(),
                       "Intensity", "세기", true, true, "Old intensity");
    AppendExchangeUnit(golden, ZoomKey, StringView(), "new", StringView(), "Zoom", StringView(),
                       false, false, StringView());
    CHECK(golden.Status());
    const String po = scratch.Read(ExchangePoName);
    ExpectText(po.View(), golden.View(), captured);

    StringBuilder<ExportGoldenBytes> record(TextAllocator());
    AppendRecord(record, id.View(), texts.View());
    CHECK(record.Status());
    const String recorded = scratch.Read(RecordPath(id.View()).View());
    ExpectText(recorded.View(), record.View(), captured);

    // 범위가 없으면 코드 문구(키 순) 다음 메타데이터다(키 byte 순이면 숫자로 시작하는 TextId가
    // 앞선다). 내보낸 수는 합이다.
    CapturedOutput all;
    CHECK(ExportMetadata(scratch, root, "all.po", ExportPoFormat, StringView(), all) ==
          TextExportCommandSuccess);
    CHECK(all.out.View().Contains("text-export ko: 10 texts to ", StringComparison::CaseSensitive));
    const String allPo = scratch.Read("all.po");
    ExpectBefore(allPo.View(), "msgctxt \"Alpha.Bye\"", "msgctxt \"Alpha.Hello\"");
    ExpectBefore(allPo.View(), "msgctxt \"Common.Ok\"", LoopKey);
    ExpectBefore(allPo.View(), IntensityKey, ZoomKey);
    const String allRecord = scratch.Read(RecordPath(ExportedId(all).View()).View());
    ExpectBefore(allRecord.View(), "\"Common.Ok\"", LoopKey);

    // --scope=code는 메타데이터를 파일·기록 모두에서 뺀다.
    CapturedOutput code;
    CHECK(ExportMetadata(scratch, root, "code.po", ExportPoFormat, "--scope=code", code) ==
          TextExportCommandSuccess);
    CHECK(code.out.View().Contains("text-export ko: 3 texts to ", StringComparison::CaseSensitive));
    const String codePo = scratch.Read("code.po");
    CHECK(codePo.View().Contains("msgctxt \"Common.Ok\"", StringComparison::CaseSensitive));
    CHECK(!codePo.View().Contains(LoopKey, StringComparison::CaseSensitive));
    CHECK(!codePo.View().Contains("Light.", StringComparison::CaseSensitive));
    const String codeRecord = scratch.Read(RecordPath(ExportedId(code).View()).View());
    CHECK(codeRecord.View().Contains("\"Alpha.Bye\"", StringComparison::CaseSensitive));
    CHECK(!codeRecord.View().Contains(ZoomKey, StringComparison::CaseSensitive));

    // --scope=metadata는 코드 문구를 뺀다(위 golden에 코드 문구가 없다).
    CHECK(!po.View().Contains("Alpha.", StringComparison::CaseSensitive));
    CHECK(!recorded.View().Contains("Common.Ok", StringComparison::CaseSensitive));
}

// CSV: area는 `Meta.<모듈>`, note는 문맥(발견 줄은 그 뒤 LF, 빈 문맥은 빈 칸), args·maxChars·
// used는 빈 칸, 차례는 모듈 순. XLIFF: 문맥은 `<note from="developer">`(빈 문맥은 note 없음)이고
// `<context-group>`이 없다.
TEST(TextMetaExchange_ExportCsvAndXliff) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeMetaRepository(scratch, root);
    AddZoomModule(scratch);
    CapturedOutput csvCaptured;
    CHECK(ExportMetadata(scratch, root, "ko.csv", ExportCsvFormat, "--scope=metadata",
                         csvCaptured) == TextExportCommandSuccess);
    const String csv = scratch.Read("ko.csv");

    StringBuilder<512> loop(TextAllocator());
    loop.Append("\r\n")
        .Append(LoopKey)
        .Append(",Meta.Animation,Loop,반복,translated,AnimationClip.loop.DisplayName,,,,,")
        .Append(Revision("Loop").View())
        .Append(" ")
        .Append(TextAcceptanceHash("반복").View())
        .Append("\r\n");
    StringBuilder<512> help(TextAllocator());
    help.Append("\r\n")
        .Append(HelpKey)
        .Append(",Meta.Lighting,Uses {Count} or none,\"개수 또는 없음 \",translated,"
                "\"Light.intensity.Help\nwarning: ")
        .Append(ExchangeHelpWarning)
        .Append("\",,,,,");
    StringBuilder<512> intensity(TextAllocator());
    intensity.Append("\r\n")
        .Append(IntensityKey)
        .Append(",Meta.Lighting,Intensity,세기,stale,Light.power.DisplayName,,,,Old intensity,")
        .Append(Revision("Intensity").View())
        .Append(" ")
        .Append(TextAcceptanceHash("세기").View())
        .Append("\r\n");
    StringBuilder<512> zoomRow(TextAllocator());
    zoomRow.Append("\r\n")
        .Append(ZoomKey)
        .Append(",Meta.Zoom,Zoom,,new,,,,,,")
        .Append(Revision("Zoom").View())
        .Append(" -\r\n");
    CHECK(loop.Status());
    CHECK(help.Status());
    CHECK(intensity.Status());
    CHECK(zoomRow.Status());
    const StringView rows[] = {loop.View(), help.View(), intensity.View(), zoomRow.View()};
    ExpectLines(csv.View(), Span<const StringView>(rows));
    // Zoom 키가 가장 앞서지만 모듈 순이라 마지막이다.
    ExpectBefore(csv.View(), IntensityKey, ZoomKey);

    CapturedOutput xliffCaptured;
    CHECK(ExportMetadata(scratch, root, "ko.xlf", ExportXliffFormat, "--scope=metadata",
                         xliffCaptured) == TextExportCommandSuccess);
    const String xliff = scratch.Read("ko.xlf");
    StringBuilder<1024> unit(TextAllocator());
    unit.Append("      <trans-unit id=\"")
        .Append(LoopKey)
        .Append("\" resname=\"")
        .Append(LoopKey)
        .Append("\" xml:space=\"preserve\" rocks:state=\"translated\" rocks:base=\"")
        .Append(Revision("Loop").View())
        .Append(" ")
        .Append(TextAcceptanceHash("반복").View())
        .Append("\">\n"
                "        <source>Loop</source>\n"
                "        <target state=\"translated\">반복</target>\n"
                "        <note from=\"developer\">AnimationClip.loop.DisplayName</note>\n"
                "      </trans-unit>\n");
    StringBuilder<512> stale(TextAllocator());
    stale.Append("        <note from=\"developer\">Light.power.DisplayName</note>\n"
                 "        <alt-trans alttranstype=\"previous-version\"><source>Old intensity"
                 "</source><target>세기</target></alt-trans>\n");
    StringBuilder<512> zoomUnit(TextAllocator());
    zoomUnit.Append("\" rocks:state=\"new\" rocks:base=\"")
        .Append(Revision("Zoom").View())
        .Append(" -\">\n"
                "        <source>Zoom</source>\n"
                "      </trans-unit>\n");
    CHECK(unit.Status());
    CHECK(stale.Status());
    CHECK(zoomUnit.Status());
    const StringView units[] = {unit.View(), stale.View(), zoomUnit.View()};
    ExpectLines(xliff.View(), Span<const StringView>(units));
    CHECK(!xliff.View().Contains("context-group", StringComparison::CaseSensitive));
    CHECK(!xliff.View().Contains("rocks-args", StringComparison::CaseSensitive));
}

// PO 왕복: 메타데이터 번역을 Meta 언어 파일에 쓴다. 번역문의 `{Count}`는 글자 그대로라 발견이
// 아니고, 리치 텍스트 태그를 더한 번역은 거부한다. 쓴 항목은 text-check에서 확정·current다.
TEST(TextMetaExchange_ImportPoRoundTrip) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeMetaRepository(scratch, root);
    (void)ExportKorean(scratch, root, ExchangePoName, ExportPoFormat);
    FillPo(scratch, "Radius", "반지름 {Count}");
    ReplaceOnce(scratch, ExchangePoName, "msgstr \"반복\"", "msgstr \"<b>반복</>\"");
    const String animation = scratch.Read(MetaKoreanAnimation);

    const String po = scratch.Path(ExchangePoName);
    const StringView args[] = {root.View(), po.View(), "--culture=ko", "--apply"};
    CapturedOutput captured;
    CHECK(RunImport(Span<const StringView>(args), captured) == TextImportCommandFailed);
    const String radius = ImportedLine("imported", RadiusKey, MetaKoreanLighting);
    CHECK(captured.out.View().Contains(radius.View(), StringComparison::CaseSensitive));
    StringBuilder<128> loopError(TextAllocator());
    loopError.Append(": error: text '")
        .Append(LoopKey)
        .Append("' has rich text tag <b> that the source text does not have\n");
    CHECK(loopError.Status());
    const StringView errors[] = {loopError.View()};
    ExpectLines(captured.err.View(), Span<const StringView>(errors));
    CHECK(!captured.err.View().Contains("argument", StringComparison::CaseSensitive));
    ExpectEnd(captured, "text-import ko: 1 imported, 0 cleared, 4 unchanged, 3 not reviewed, 0 "
                        "empty, 0 conflicts, 1 refused\n");

    const String lighting = scratch.Read(MetaKoreanLighting);
    StringBuilder<128> hash(TextAllocator());
    hash.Append("\"accepted\": \"")
        .Append(TextAcceptanceHash("반지름 {Count}").View())
        .Append("\"");
    CHECK(hash.Status());
    CHECK(lighting.View().Contains(hash.View(), StringComparison::CaseSensitive));
    CHECK(
        lighting.View().Contains("\"text\": \"반지름 {Count}\"", StringComparison::CaseSensitive));
    // 거부한 Loop의 파일은 다시 쓰지 않는다.
    CHECK(scratch.Read(MetaKoreanAnimation).View() == animation.View());

    const StringView checkArgs[] = {root.View()};
    CapturedOutput check;
    CHECK(RunCheck(Span<const StringView>(checkArgs), check) == TextCheckCommandSuccess);
    CHECK(check.out.View().Contains("text-check ko Meta: 6 texts, current 4, stale 1, new 0, "
                                    "unaccepted 1, rejected 0, waived 0\n",
                                    StringComparison::CaseSensitive));
}

// 언어 항목이 없는 메타데이터 번역은 `<언어>/Meta/<모듈>.json5`에 새로 쓴다. Meta 폴더가 없으면
// --apply만 만들고(미리보기는 만들지 않는다), 있으면 그 안에 새 모듈 파일만 만든다.
TEST(TextMetaExchange_ImportCreatesMetaFile) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    AddZoomModule(scratch);
    CHECK(!FolderExists(scratch, MetaKoreanFolder));
    (void)ExportKorean(scratch, root, ExchangePoName, ExportPoFormat);
    FillPo(scratch, "Zoom", "확대");

    const String po = scratch.Path(ExchangePoName);
    const StringView previewArgs[] = {root.View(), po.View(), "--culture=ko"};
    CapturedOutput preview;
    CHECK(RunImport(Span<const StringView>(previewArgs), preview) == TextImportCommandSuccess);
    const String would = ImportedLine("would import", ZoomKey, ExchangeKoreanZoom);
    CHECK(preview.out.View().Contains(would.View(), StringComparison::CaseSensitive));
    CHECK(!FolderExists(scratch, MetaKoreanFolder));

    const StringView args[] = {root.View(), po.View(), "--culture=ko", "--apply"};
    CapturedOutput captured;
    CHECK(RunImport(Span<const StringView>(args), captured) == TextImportCommandSuccess);
    const String imported = ImportedLine("imported", ZoomKey, ExchangeKoreanZoom);
    CHECK(captured.out.View().Contains(imported.View(), StringComparison::CaseSensitive));
    const String zoom = scratch.Read(ExchangeKoreanZoom);
    const StringView parts[] = {"\"culture\": \"ko\"", "\"domain\": \"Zoom\"", "\"text\": \"확대\"",
                                "\"translatedFrom\": \"Zoom\"", "\"state\": \"translated\""};
    ExpectLines(zoom.View(), Span<const StringView>(parts));

    // Meta 폴더가 이미 있으면 새 모듈 파일만 만든다(Zoom은 같음).
    StringBuilder<256> pan(TextAllocator());
    AppendMetaSource(pan, ExchangePanKey, "Pan", "Camera.pan.DisplayName");
    WriteMetaFile(scratch, MetaSourceFolder, "en", "Pan", pan.View());
    (void)ExportKorean(scratch, root, ExchangePoName, ExportPoFormat);
    FillPo(scratch, "Pan", "이동");
    CapturedOutput second;
    CHECK(RunImport(Span<const StringView>(args), second) == TextImportCommandSuccess);
    const String panLine = ImportedLine("imported", ExchangePanKey, ExchangeKoreanPan);
    CHECK(second.out.View().Contains(panLine.View(), StringComparison::CaseSensitive));
    CHECK(scratch.Read(ExchangeKoreanPan)
              .View()
              .Contains("\"text\": \"이동\"", StringComparison::CaseSensitive));
    CHECK(scratch.Read(ExchangeKoreanZoom).View() == zoom.View());

    const StringView checkArgs[] = {root.View()};
    CapturedOutput check;
    CHECK(RunCheck(Span<const StringView>(checkArgs), check) == TextCheckCommandSuccess);
    CHECK(check.out.View().Contains("text-check ko Meta: 2 texts, current 2, stale 0, new 0, "
                                    "unaccepted 0, rejected 0, waived 0\n",
                                    StringComparison::CaseSensitive));
}

// 메타데이터 원문의 루트에 언어 폴더가 없으면 그 항목을 거부하고 언어 폴더를 만들지 않는다.
TEST(TextMetaExchange_ImportMetaNeedsCultureFolder) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    scratch.Write("Engine/Plugins/Tools/Zed/Zed.rocksplugin", PluginDescriptorText);
    scratch.Write("Engine/Plugins/Tools/Zed/Source/ZedMod/ZedMod.Build.cs", "// rules\n");
    scratch.Write("Engine/Plugins/Tools/Zed/Source/ZedMod/Zed.cpp",
                  "auto z = Loc(\"Zed.Name\", \"Zed\");\n");
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<256> pan(TextAllocator());
    AppendMetaSource(pan, ExchangePanKey, "Pan", "Camera.pan.DisplayName");
    WriteMetaFile(scratch, "Engine/Plugins/Tools/Zed/Content/Localization/en/Meta", "en", "Pan",
                  pan.View());
    (void)ExportKorean(scratch, root, ExchangePoName, ExportPoFormat);
    FillPo(scratch, "Pan", "이동");

    const String po = scratch.Path(ExchangePoName);
    const StringView args[] = {root.View(), po.View(), "--culture=ko", "--apply"};
    CapturedOutput captured;
    CHECK(RunImport(Span<const StringView>(args), captured) == TextImportCommandFailed);
    StringBuilder<256> refused(TextAllocator());
    refused.Append(": error: text '")
        .Append(ExchangePanKey)
        .Append("' has no ko entry and Engine/Plugins/Tools/Zed/Content/Localization has no ko "
                "folder\n");
    CHECK(refused.Status());
    const StringView lines[] = {refused.View()};
    ExpectLines(captured.err.View(), Span<const StringView>(lines));
    CHECK(!FolderExists(scratch, "Engine/Plugins/Tools/Zed/Content/Localization/ko"));
}

// CSV·XLIFF 왕복도 메타데이터 항목을 Meta 언어 파일에 쓴다(CSV area 칸은 읽지 않는다). 대문자
// TextId 키는 형식별 메시지로 거부한다.
TEST(TextMetaExchange_ImportCsvAndXliff) {
    struct Case {
        StringView name;
        StringView format;
        StringView from;
        StringView to;
        // 거부할 키의 항목이다(badFrom이 비면 파일 끝에 badTo를 붙인다).
        StringView badFrom;
        StringView badTo;
        StringView badMessage;
    };

    const Case cases[] = {
        {"ko.csv", ExportCsvFormat, ",Meta.Lighting,Radius,,new,",
         ",Changed.Area,Radius,반지름,new,", StringView(),
         "10000000-0000-4000-8000-00000000000A,,x,a\r\n",
         ": error: key '10000000-0000-4000-8000-00000000000A' is not a text key or a text id in "
         "the standard form\n"},
        {"ko.xlf", ExportXliffFormat, "<source>Radius</source>\n",
         "<source>Radius</source>\n        <target state=\"translated\">반지름</target>\n",
         "    </body>\n",
         "      <trans-unit id=\"10000000-0000-4000-8000-00000000000A\"><source>x</source>"
         "<target>a</target></trans-unit>\n    </body>\n",
         ": error: id '10000000-0000-4000-8000-00000000000A' is not a text key or a text id in "
         "the standard form\n"},
    };
    for (const Case& test : cases) {
        CommandScratch scratch;
        const String root = RootArgument(scratch);
        MakeMetaRepository(scratch, root);
        (void)ExportKorean(scratch, root, test.name, test.format);
        ReplaceOnce(scratch, test.name, test.from, test.to);
        if (test.badFrom.IsEmpty()) {
            AppendLine(scratch, test.name, test.badTo);
        } else {
            ReplaceOnce(scratch, test.name, test.badFrom, test.badTo);
        }

        const String file = scratch.Path(test.name);
        const StringView args[] = {root.View(), file.View(), "--culture=ko", "--apply"};
        CapturedOutput captured;
        CHECK(RunImport(Span<const StringView>(args), captured) == TextImportCommandFailed);
        const String radius = ImportedLine("imported", RadiusKey, MetaKoreanLighting);
        const bool imported =
            captured.out.View().Contains(radius.View(), StringComparison::CaseSensitive);
        CHECK(imported);
        if (!imported) {
            Show(captured);
        }

        const StringView lines[] = {test.badMessage};
        ExpectLines(captured.err.View(), Span<const StringView>(lines));
        CHECK(scratch.Read(MetaKoreanLighting)
                  .View()
                  .Contains("\"text\": \"반지름\"", StringComparison::CaseSensitive));
    }
}

// 키가 코드 문구 키도 메타데이터 키도 아니면(대문자·중괄호 TextId) 거부한다. 통째로 거부된 언어
// 파일은 범위별이다: `ko/Meta` 파일이 거부되면 항목 없는 메타데이터 키(Radius·Zoom)만, `ko` 파일이
// 거부되면 항목 없는 코드 문구 키(Alpha.Bye·Common.Ok)만 거부하고 다른 범위의 새 항목은 쓴다.
TEST(TextMetaExchange_ImportKeyAndRejectedScope) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeMetaRepository(scratch, root);
    AddZoomModule(scratch);
    WriteKorean(scratch, "Ui", "");
    StringBuilder<ImportTextBytes> file(TextAllocator());
    file.Append(ExchangePoHeader)
        .Append("msgctxt \"10000000-0000-4000-8000-00000000000A\"\nmsgid \"x\"\nmsgstr \"a\"\n\n")
        .Append("msgctxt \"{10000000-0000-4000-8000-000000000003}\"\nmsgid \"Radius\"\nmsgstr "
                "\"a\"\n\n")
        .Append("msgctxt \"")
        .Append(RadiusKey)
        .Append("\"\nmsgid \"Radius\"\nmsgstr \"반지름\"\n\n")
        .Append("msgctxt \"Common.Ok\"\nmsgid \"OK\"\nmsgstr \"좋아\"\n\n")
        .Append("msgctxt \"")
        .Append(ZoomKey)
        .Append("\"\nmsgid \"Zoom\"\nmsgstr \"확대\"\n\n")
        .Append("msgctxt \"Alpha.Bye\"\nmsgid \"Bye\"\nmsgstr \"안녕히\"\n");
    CHECK(file.Status());
    scratch.Write(ExchangePoName, file.View());
    const String po = scratch.Path(ExchangePoName);
    const StringView args[] = {root.View(), po.View(), "--culture=ko", "--trust-unbased"};

    const StringView keyLines[] = {
        ":5:1: error: msgctxt '10000000-0000-4000-8000-00000000000A' is not a text key or a text "
        "id in the standard form\n",
        ":9:1: error: msgctxt '{10000000-0000-4000-8000-000000000003}' is not a text key or a text "
        "id in the standard form\n",
    };
    const StringView end = "text-import ko: 2 imported, 0 cleared, 0 unchanged, 0 not reviewed, 0 "
                           "empty, 0 conflicts, 4 refused (preview; add --apply to write)\n";

    // ko/Meta/Lighting이 거부되면 항목 없는 메타데이터 키(Radius·Zoom)만 거부한다.
    const String lighting = scratch.Read(MetaKoreanLighting);
    scratch.Write(MetaKoreanLighting, "{ broken");
    CapturedOutput meta;
    CHECK(RunImport(Span<const StringView>(args), meta) == TextImportCommandFailed);
    ExpectLines(meta.err.View(), Span<const StringView>(keyLines));
    const String radiusRefused = RejectedFileLine(13, RadiusKey);
    const String zoomRefused = RejectedFileLine(21, ZoomKey);
    const StringView metaLines[] = {radiusRefused.View(), zoomRefused.View()};
    ExpectLines(meta.err.View(), Span<const StringView>(metaLines));
    const StringView metaOut[] = {
        "would import Alpha.Bye (Engine/Content/Localization/ko/Alpha.json5)\n",
        "would import Common.Ok (Engine/Content/Localization/ko/Ui.json5)\n",
    };
    ExpectLines(meta.out.View(), Span<const StringView>(metaOut));
    ExpectEnd(meta, end);

    // 반대: ko/Alpha가 거부되면 항목 없는 코드 문구 키(Common.Ok·Alpha.Bye)만 거부한다.
    scratch.Write(MetaKoreanLighting, lighting.View());
    scratch.Write(KoreanAlpha, "{ broken");
    CapturedOutput code;
    CHECK(RunImport(Span<const StringView>(args), code) == TextImportCommandFailed);
    ExpectLines(code.err.View(), Span<const StringView>(keyLines));
    const String okRefused = RejectedFileLine(17, "Common.Ok");
    const String byeRefused = RejectedFileLine(25, "Alpha.Bye");
    const StringView codeLines[] = {okRefused.View(), byeRefused.View()};
    ExpectLines(code.err.View(), Span<const StringView>(codeLines));
    const String radius = ImportedLine("would import", RadiusKey, MetaKoreanLighting);
    const String zoom = ImportedLine("would import", ZoomKey, ExchangeKoreanZoom);
    const StringView codeOut[] = {radius.View(), zoom.View()};
    ExpectLines(code.out.View(), Span<const StringView>(codeOut));
    ExpectEnd(code, end);
}

} // namespace text_metadata_exchange_tests_file
