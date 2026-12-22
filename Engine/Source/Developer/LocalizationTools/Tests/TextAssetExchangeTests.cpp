#include "TextAssetTestSupport.h"
#include "TextExportTestSupport.h"
#include "TextImportTestSupport.h"

// 도구의 에셋 문구 내보내기·가져오기(Docs/Design/Localization 7.7절 "LZ5c3b2 구현 규칙", 10.3절
// "에셋 문구 도구(LZ5c3b2)"): text-export의 차례(코드 → 메타데이터 → 에셋, 에셋은 폴더·키 순)·
// 메모(`asset:`·`field:` 두 줄 — PO `#.`·CSV `note`·XLIFF `<note from="developer">`)·CSV `area`·
// 기록·`--scope=assets`, text-import의 에셋 키(PO·CSV·XLIFF 왕복, 서식 검사, 새 Assets 파일·폴더,
// 범위별 거부 파일).
using namespace rocks;

namespace text_asset_exchange_tests_file {

using namespace rocks::texttooltest;
using namespace rocks::textchecktest;
using namespace rocks::textexporttest;
using namespace rocks::textimporttest;
using namespace rocks::textmetadatatest;
using namespace rocks::textassettest;

namespace {

constexpr StringView AssetPoName = "ko.po";
constexpr StringView ScoreKey = "20000000-0000-4000-8000-00000000000a";
constexpr StringView HudAsset = "/Game/UI/Hud 0a000000-0000-0000-0000-000000000003";
constexpr StringView AssetKoreanHud = "Engine/Content/Localization/ko/Assets/Hud.json5";
// 에셋 키보다 뒤인 메타데이터 키다(범위 순 시험).
constexpr StringView AssetZoomMetaKey = "30000000-0000-4000-8000-000000000001";
// 메모 이스케이프·args 시험의 Shop 폴더(UI보다 byte 순 앞) 원문이다.
constexpr StringView ShopKey = "20000000-0000-4000-8000-00000000000b";
constexpr StringView ShopAsset = "/Game/UI/Shop 0a000000-0000-0000-0000-000000000004";
constexpr StringView ShopField = "Tags[\"a,b\"] <x&y>";

// 원문 바뀜이 없는 수동 PO 머리다(--trust-unbased로 가져온다).
constexpr StringView AssetPoHeader = "msgid \"\"\nmsgstr \"\"\n\"Language: ko\\n\"\n\n";

// Hint 항목의 whitespace 경고(검사용 읽기의 발견)다.
constexpr StringView AssetHintWarning =
    "text '20000000-0000-4000-8000-000000000002' has 0 leading and 1 trailing whitespace "
    "characters, but the source text has 0 and 0";

// PO 항목 하나다(에셋 메모 두 줄, 발견이 비지 않으면 그 줄, previous가 비지 않으면 `#|` 줄).
void AppendAssetUnit(StringBuilderBase& out, StringView key, StringView asset, StringView field,
                     StringView state, StringView finding, StringView source, StringView text,
                     bool hasText, bool fuzzy, StringView previous) {
    out.Append("\n#. asset: ")
        .Append(asset)
        .Append("\n#. field: ")
        .Append(field)
        .Append("\n#. rocks-state: ")
        .Append(state)
        .Append("\n");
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

// 에셋 기록 항목(UI 폴더 키 순, 그다음 _Root)이다.
String AssetRecordTexts() {
    StringBuilder<ExportGoldenBytes> texts(TextAllocator());
    AppendRecordText(texts, MenuKey, "Main menu", "주 메뉴", true, false);
    AppendRecordText(texts, HintKey, HintSource, HintText, true, false);
    AppendRecordText(texts, QuitKey, "Quit", StringView(), false, false);
    AppendRecordText(texts, OptionsKey, "Options", "설정", true, false);
    AppendRecordText(texts, PlayKey, "Play", "시작", true, false);
    AppendRecordText(texts, ReviewKey, "Review", "검토", true, false);
    AppendRecordText(texts, HeroKey, "Hero", "영웅", true, true);
    CHECK(texts.Status());
    String out(TextAllocator());
    CHECK(out.TryAssign(texts.View()));
    return out;
}

// scope 인자(빈 값이면 없음 — 마지막 인자를 뺀다)로 format 내보내고 출력을 captured에 둔다.
int32 ExportAssets(const CommandScratch& scratch, const String& root, StringView name,
                   StringView format, StringView scope, CapturedOutput& captured) {
    const String out = RootArgument(scratch, "--out=", name);
    const StringView args[] = {root.View(), "--culture=ko", out.View(), ExportDate, format, scope};
    const usize count = sizeof(args) / sizeof(args[0]) - (scope.IsEmpty() ? 1 : 0);
    return RunExport(Span<const StringView>(args, count), captured);
}

// 텍스트에서 first가 second보다 앞에 있는지 본다.
void ExpectAssetBefore(StringView text, StringView first, StringView second) {
    const usize firstAt = text.Find(first, StringComparison::CaseSensitive);
    const usize secondAt = text.Find(second, StringComparison::CaseSensitive);
    CHECK(firstAt != StringView::NotFound);
    CHECK(secondAt != StringView::NotFound);
    CHECK(firstAt < secondAt);
}

// msgid 줄 다음의 빈 msgstr을 채운다.
void FillAssetPo(const CommandScratch& scratch, StringView source, StringView text) {
    StringBuilder<256> from(TextAllocator());
    from.Append("msgid \"").Append(source).Append("\"\nmsgstr \"\"");
    StringBuilder<256> to(TextAllocator());
    to.Append("msgid \"").Append(source).Append("\"\nmsgstr \"").Append(text).Append("\"");
    CHECK(from.Status());
    CHECK(to.Status());
    ReplaceOnce(scratch, AssetPoName, from.View(), to.View());
}

// `<동사> <키> (<언어 파일>)` 줄이다.
String AssetImportedLine(StringView verb, StringView key, StringView file) {
    StringBuilder<256> line(TextAllocator());
    line.Append(verb).Append(" ").Append(key).Append(" (").Append(file).Append(")\n");
    CHECK(line.Status());
    String out(TextAllocator());
    CHECK(out.TryAssign(line.View()));
    return out;
}

// 통째로 거부된 언어 파일 때문에 새로 쓰지 않는 항목의 오류 줄이다(line은 msgctxt 줄).
String AssetRejectedFileLine(uint32 line, StringView key) {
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

// text-check의 Assets 개수 줄이 expected인지 본다.
void ExpectAssetCheckLine(const String& root, StringView expected) {
    const StringView checkArgs[] = {root.View()};
    CapturedOutput check;
    CHECK(RunCheck(Span<const StringView>(checkArgs), check) == TextCheckCommandSuccess);
    const bool found = check.out.View().Contains(expected, StringComparison::CaseSensitive);
    CHECK(found);
    if (!found) {
        Show(check);
    }
}

} // namespace

// PO: --scope=assets는 에셋만 폴더 순(UI 다음 _Root — byte 순)·폴더 안 키 순으로 낸다. 메모 자리는
// `asset:`·`field:` 두 줄이고 쓰인 자리·한도 줄은 없다. 상태·발견·보조 지문·fuzzy·이전 원문은 코드
// 문구와 같다. 기록은 같은 차례다. 범위가 없으면 코드 문구 다음 에셋이고, --scope=code는 에셋을
// 뺀다.
TEST(TextAssetExchange_ExportPoOrderAndNote) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeAssetRepository(scratch, root);
    CapturedOutput captured;
    CHECK(ExportAssets(scratch, root, AssetPoName, ExportPoFormat, "--scope=assets", captured) ==
          TextExportCommandSuccess);
    const String texts = AssetRecordTexts();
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
    AppendAssetUnit(golden, MenuKey, MenuAsset, "Title", "translated", StringView(), "Main menu",
                    "주 메뉴", true, false, StringView());
    StringBuilder<256> warning(TextAllocator());
    warning.Append("warning: ").Append(AssetHintWarning);
    CHECK(warning.Status());
    AppendAssetUnit(golden, HintKey, MenuAsset, "Hint", "translated", warning.View(), HintSource,
                    HintText, true, false, StringView());
    AppendAssetUnit(golden, QuitKey, MenuAsset, "Buttons[2].Label", "new", StringView(), "Quit",
                    StringView(), false, false, StringView());
    AppendAssetUnit(golden, OptionsKey, MenuAsset, "Buttons[1].Label", "unaccepted", StringView(),
                    "Options", "설정", true, true, StringView());
    AppendAssetUnit(golden, PlayKey, MenuAsset, "Buttons[0].Label", "stale", StringView(), "Play",
                    "시작", true, true, "Start");
    AppendAssetUnit(golden, ReviewKey, MenuAsset, "Footer", "needs-review", StringView(), "Review",
                    "검토", true, true, StringView());
    AppendAssetUnit(golden, HeroKey, HeroAsset, "DisplayName", "translated", StringView(), "Hero",
                    "영웅", true, false, StringView());
    CHECK(golden.Status());
    const String po = scratch.Read(AssetPoName);
    ExpectText(po.View(), golden.View(), captured);

    StringBuilder<ExportGoldenBytes> record(TextAllocator());
    AppendRecord(record, id.View(), texts.View());
    CHECK(record.Status());
    const String recorded = scratch.Read(RecordPath(id.View()).View());
    ExpectText(recorded.View(), record.View(), captured);

    // 범위가 없으면 코드 문구(키 순) → 메타데이터 → 에셋이다(메타데이터 키가 에셋 키보다 뒤라도
    // 범위 순). 내보낸 수는 합이다.
    StringBuilder<256> zoom(TextAllocator());
    AppendMetaSource(zoom, AssetZoomMetaKey, "Zoom", "Camera.zoom.DisplayName");
    WriteMetaFile(scratch, MetaSourceFolder, "en", "Zoom", zoom.View());
    CapturedOutput all;
    CHECK(ExportAssets(scratch, root, "all.po", ExportPoFormat, StringView(), all) ==
          TextExportCommandSuccess);
    CHECK(all.out.View().Contains("text-export ko: 11 texts to ", StringComparison::CaseSensitive));
    const String allPo = scratch.Read("all.po");
    ExpectAssetBefore(allPo.View(), "msgctxt \"Common.Ok\"", AssetZoomMetaKey);
    ExpectAssetBefore(allPo.View(), AssetZoomMetaKey, HeroKey);
    ExpectAssetBefore(allPo.View(), ReviewKey, HeroKey);
    const String allRecord = scratch.Read(RecordPath(ExportedId(all).View()).View());
    ExpectAssetBefore(allRecord.View(), "\"Common.Ok\"", AssetZoomMetaKey);
    ExpectAssetBefore(allRecord.View(), AssetZoomMetaKey, HeroKey);

    // --scope=code는 에셋·메타데이터를 파일·기록 모두에서 빼고, --scope=metadata는 메타데이터만
    // 낸다.
    CapturedOutput code;
    CHECK(ExportAssets(scratch, root, "code.po", ExportPoFormat, "--scope=code", code) ==
          TextExportCommandSuccess);
    CHECK(code.out.View().Contains("text-export ko: 3 texts to ", StringComparison::CaseSensitive));
    const String codePo = scratch.Read("code.po");
    CHECK(!codePo.View().Contains(MenuKey, StringComparison::CaseSensitive));
    CHECK(!codePo.View().Contains("#. asset: ", StringComparison::CaseSensitive));
    CHECK(!codePo.View().Contains(AssetZoomMetaKey, StringComparison::CaseSensitive));
    const String codeRecord = scratch.Read(RecordPath(ExportedId(code).View()).View());
    CHECK(!codeRecord.View().Contains(HeroKey, StringComparison::CaseSensitive));

    CapturedOutput metadata;
    CHECK(ExportAssets(scratch, root, "meta.po", ExportPoFormat, "--scope=metadata", metadata) ==
          TextExportCommandSuccess);
    CHECK(metadata.out.View().Contains("text-export ko: 1 texts to ",
                                       StringComparison::CaseSensitive));
    CHECK(!scratch.Read("meta.po").View().Contains(MenuKey, StringComparison::CaseSensitive));

    // --scope=assets는 코드 문구를 뺀다(위 golden에 코드 문구가 없다).
    CHECK(!recorded.View().Contains("Common.Ok", StringComparison::CaseSensitive));
}

// CSV: area는 `Assets.<폴더>`, note는 `asset:`·`field:` 두 줄(LF — 발견 줄은 그 뒤 LF), maxChars·
// used는 빈 칸. XLIFF: 두 줄은 `<note from="developer">` 하나에 LF로 들고 `<context-group>`이 없다.
TEST(TextAssetExchange_ExportCsvAndXliff) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeAssetRepository(scratch, root);
    CapturedOutput csvCaptured;
    CHECK(ExportAssets(scratch, root, "ko.csv", ExportCsvFormat, "--scope=assets", csvCaptured) ==
          TextExportCommandSuccess);
    const String csv = scratch.Read("ko.csv");

    StringBuilder<512> menu(TextAllocator());
    menu.Append("\r\n")
        .Append(MenuKey)
        .Append(",Assets.UI,Main menu,주 메뉴,translated,\"asset: ")
        .Append(MenuAsset)
        .Append("\nfield: Title\",,,,,")
        .Append(Revision("Main menu").View())
        .Append(" ")
        .Append(TextAcceptanceHash("주 메뉴").View())
        .Append("\r\n");
    StringBuilder<512> hint(TextAllocator());
    hint.Append("\r\n")
        .Append(HintKey)
        .Append(",Assets.UI,Main help,\"주 도움말 \",translated,\"asset: ")
        .Append(MenuAsset)
        .Append("\nfield: Hint\nwarning: ")
        .Append(AssetHintWarning)
        .Append("\",,,,,");
    StringBuilder<512> play(TextAllocator());
    play.Append("\r\n")
        .Append(PlayKey)
        .Append(",Assets.UI,Play,시작,stale,\"asset: ")
        .Append(MenuAsset)
        .Append("\nfield: Buttons[0].Label\",,,,Start,");
    StringBuilder<512> hero(TextAllocator());
    hero.Append("\r\n")
        .Append(HeroKey)
        .Append(",Assets._Root,Hero,영웅,translated,\"asset: ")
        .Append(HeroAsset)
        .Append("\nfield: DisplayName\",,,,,")
        .Append(Revision("Hero").View())
        .Append(" ")
        .Append(TextAcceptanceHash("영웅").View())
        .Append("\r\n");
    CHECK(menu.Status());
    CHECK(hint.Status());
    CHECK(play.Status());
    CHECK(hero.Status());
    const StringView rows[] = {menu.View(), hint.View(), play.View(), hero.View()};
    ExpectLines(csv.View(), Span<const StringView>(rows));
    ExpectAssetBefore(csv.View(), ReviewKey, HeroKey);

    CapturedOutput xliffCaptured;
    CHECK(ExportAssets(scratch, root, "ko.xlf", ExportXliffFormat, "--scope=assets",
                       xliffCaptured) == TextExportCommandSuccess);
    const String xliff = scratch.Read("ko.xlf");
    StringBuilder<1024> unit(TextAllocator());
    unit.Append("      <trans-unit id=\"")
        .Append(MenuKey)
        .Append("\" resname=\"")
        .Append(MenuKey)
        .Append("\" xml:space=\"preserve\" rocks:state=\"translated\" rocks:base=\"")
        .Append(Revision("Main menu").View())
        .Append(" ")
        .Append(TextAcceptanceHash("주 메뉴").View())
        .Append("\">\n"
                "        <source>Main menu</source>\n"
                "        <target state=\"translated\">주 메뉴</target>\n"
                "        <note from=\"developer\">asset: ")
        .Append(MenuAsset)
        .Append("\nfield: Title</note>\n"
                "      </trans-unit>\n");
    StringBuilder<512> quit(TextAllocator());
    quit.Append("\" rocks:state=\"new\" rocks:base=\"")
        .Append(Revision("Quit").View())
        .Append(" -\">\n"
                "        <source>Quit</source>\n"
                "        <note from=\"developer\">asset: ")
        .Append(MenuAsset)
        .Append("\nfield: Buttons[2].Label</note>\n"
                "      </trans-unit>\n");
    CHECK(unit.Status());
    CHECK(quit.Status());
    const StringView units[] = {unit.View(), quit.View()};
    ExpectLines(xliff.View(), Span<const StringView>(units));
    CHECK(!xliff.View().Contains("context-group", StringComparison::CaseSensitive));
}

// asset·field 값은 형식마다 이스케이프한다(PO `#.` 메모는 따옴표를 그대로, CSV는 따옴표를 겹치고
// 칸을 따옴표로 싸고, XLIFF는 `<`·`&`·`>`를 엔티티로). args가 있는 에셋 원문은 두 메모 줄 다음에
// 코드 문구와 같은 args 줄(PO `#. arg`, CSV `args`, XLIFF `rocks-args` 메모)이 온다. 폴더 순이라
// Shop(키가 가장 뒤)이 UI보다 앞이다.
TEST(TextAssetExchange_ExportEscapesAndArgs) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeAssetRepository(scratch, root);
    StringBuilder<512> shop(TextAllocator());
    shop.Append("    \"")
        .Append(ShopKey)
        .Append("\": { source: \"{Count} coins\", args: { Count: \"number\" }, asset: \"")
        .Append(ShopAsset)
        .Append("\", field: \"Tags[\\\"a,b\\\"] <x&y>\" },\n");
    CHECK(shop.Status());
    WriteMetaFile(scratch, AssetSourceFolder, "en", "Shop", shop.View());

    CapturedOutput poCaptured;
    CHECK(ExportAssets(scratch, root, AssetPoName, ExportPoFormat, "--scope=assets", poCaptured) ==
          TextExportCommandSuccess);
    const String po = scratch.Read(AssetPoName);
    StringBuilder<1024> unit(TextAllocator());
    unit.Append("\n#. asset: ")
        .Append(ShopAsset)
        .Append("\n#. field: ")
        .Append(ShopField)
        .Append("\n#. arg Count: number\n#. rocks-state: new\n");
    AppendBase(unit, "{Count} coins", StringView(), false);
    unit.Append("msgctxt \"").Append(ShopKey).Append("\"\nmsgid \"{Count} coins\"\nmsgstr \"\"\n");
    CHECK(unit.Status());
    const StringView poUnits[] = {unit.View()};
    ExpectLines(po.View(), Span<const StringView>(poUnits));
    ExpectAssetBefore(po.View(), ShopKey, MenuKey);

    CapturedOutput csvCaptured;
    CHECK(ExportAssets(scratch, root, "ko.csv", ExportCsvFormat, "--scope=assets", csvCaptured) ==
          TextExportCommandSuccess);
    const String csv = scratch.Read("ko.csv");
    StringBuilder<1024> row(TextAllocator());
    row.Append("\r\n")
        .Append(ShopKey)
        .Append(",Assets.Shop,{Count} coins,,new,\"asset: ")
        .Append(ShopAsset)
        .Append("\nfield: Tags[\"\"a,b\"\"] <x&y>\",Count: number,,,,")
        .Append(Revision("{Count} coins").View())
        .Append(" -\r\n");
    CHECK(row.Status());
    const StringView rows[] = {row.View()};
    ExpectLines(csv.View(), Span<const StringView>(rows));

    CapturedOutput xliffCaptured;
    CHECK(ExportAssets(scratch, root, "ko.xlf", ExportXliffFormat, "--scope=assets",
                       xliffCaptured) == TextExportCommandSuccess);
    const String xliff = scratch.Read("ko.xlf");
    StringBuilder<1024> notes(TextAllocator());
    notes
        .Append("        <source>{Count} coins</source>\n"
                "        <note from=\"developer\">asset: ")
        .Append(ShopAsset)
        .Append("\nfield: Tags[\"a,b\"] &lt;x&amp;y&gt;</note>\n"
                "        <note from=\"rocks-args\">Count: number</note>\n");
    CHECK(notes.Status());
    const StringView units[] = {notes.View()};
    ExpectLines(xliff.View(), Span<const StringView>(units));
}

// PO 왕복: 에셋 번역을 Assets 언어 파일에 쓴다. 에셋 번역은 서식이라 원문에 없는 인자를 쓴 번역은
// 거부한다(메타데이터와 다르다). 쓴 항목은 text-check에서 확정·current다.
TEST(TextAssetExchange_ImportPoRoundTrip) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeAssetRepository(scratch, root);
    (void)ExportKorean(scratch, root, AssetPoName, ExportPoFormat);
    FillAssetPo(scratch, "Quit", "나가기");
    ReplaceOnce(scratch, AssetPoName, "msgstr \"주 메뉴\"", "msgstr \"주 메뉴 {Count}\"");

    const String po = scratch.Path(AssetPoName);
    const StringView args[] = {root.View(), po.View(), "--culture=ko", "--apply"};
    CapturedOutput captured;
    CHECK(RunImport(Span<const StringView>(args), captured) == TextImportCommandFailed);
    const String quit = AssetImportedLine("imported", QuitKey, AssetKoreanUi);
    CHECK(captured.out.View().Contains(quit.View(), StringComparison::CaseSensitive));
    StringBuilder<128> menuError(TextAllocator());
    menuError.Append(": error: text '")
        .Append(MenuKey)
        .Append("' uses argument 'Count' that the source text does not have\n");
    CHECK(menuError.Status());
    const StringView errors[] = {menuError.View()};
    ExpectLines(captured.err.View(), Span<const StringView>(errors));
    ExpectEnd(captured, "text-import ko: 1 imported, 0 cleared, 5 unchanged, 3 not reviewed, 0 "
                        "empty, 0 conflicts, 1 refused\n");

    const String ui = scratch.Read(AssetKoreanUi);
    StringBuilder<128> hash(TextAllocator());
    hash.Append("\"accepted\": \"").Append(TextAcceptanceHash("나가기").View()).Append("\"");
    CHECK(hash.Status());
    CHECK(ui.View().Contains(hash.View(), StringComparison::CaseSensitive));
    CHECK(ui.View().Contains("\"text\": \"나가기\"", StringComparison::CaseSensitive));
    // 거부한 Menu 번역은 그대로다.
    CHECK(ui.View().Contains("\"text\": \"주 메뉴\"", StringComparison::CaseSensitive));
    CHECK(!ui.View().Contains("{Count}", StringComparison::CaseSensitive));

    ExpectAssetCheckLine(root, "text-check ko Assets: 7 texts, current 5, stale 1, new 0, "
                               "unaccepted 1, rejected 0, waived 0\n");
}

// 언어 항목이 없는 에셋 번역은 `<언어>/Assets/<폴더>.json5`에 새로 쓴다(`_Root` 포함). Assets
// 폴더가 없으면 --apply만 만든다(미리보기는 만들지 않는다).
TEST(TextAssetExchange_ImportCreatesAssetsFile) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<256> hud(TextAllocator());
    AppendAssetSource(hud, ScoreKey, "Score", HudAsset, "ScoreLabel");
    WriteMetaFile(scratch, AssetSourceFolder, "en", "Hud", hud.View());
    StringBuilder<256> rootSource(TextAllocator());
    AppendAssetSource(rootSource, HeroKey, "Hero", HeroAsset, "DisplayName");
    WriteMetaFile(scratch, AssetSourceFolder, "en", "_Root", rootSource.View());
    CHECK(!FolderExists(scratch, AssetKoreanFolder));
    (void)ExportKorean(scratch, root, AssetPoName, ExportPoFormat);
    FillAssetPo(scratch, "Score", "점수");
    FillAssetPo(scratch, "Hero", "영웅");

    const String po = scratch.Path(AssetPoName);
    const StringView previewArgs[] = {root.View(), po.View(), "--culture=ko"};
    CapturedOutput preview;
    CHECK(RunImport(Span<const StringView>(previewArgs), preview) == TextImportCommandSuccess);
    const String wouldScore = AssetImportedLine("would import", ScoreKey, AssetKoreanHud);
    const String wouldHero = AssetImportedLine("would import", HeroKey, AssetKoreanRoot);
    const StringView wouldLines[] = {wouldScore.View(), wouldHero.View()};
    ExpectLines(preview.out.View(), Span<const StringView>(wouldLines));
    CHECK(!FolderExists(scratch, AssetKoreanFolder));

    const StringView args[] = {root.View(), po.View(), "--culture=ko", "--apply"};
    CapturedOutput captured;
    CHECK(RunImport(Span<const StringView>(args), captured) == TextImportCommandSuccess);
    const String score = AssetImportedLine("imported", ScoreKey, AssetKoreanHud);
    const String hero = AssetImportedLine("imported", HeroKey, AssetKoreanRoot);
    const StringView importedLines[] = {score.View(), hero.View()};
    ExpectLines(captured.out.View(), Span<const StringView>(importedLines));
    const String hudFile = scratch.Read(AssetKoreanHud);
    const StringView hudParts[] = {"\"culture\": \"ko\"", "\"domain\": \"Hud\"",
                                   "\"text\": \"점수\"", "\"translatedFrom\": \"Score\"",
                                   "\"state\": \"translated\""};
    ExpectLines(hudFile.View(), Span<const StringView>(hudParts));
    CHECK(scratch.Read(AssetKoreanRoot)
              .View()
              .Contains("\"text\": \"영웅\"", StringComparison::CaseSensitive));

    ExpectAssetCheckLine(root, "text-check ko Assets: 2 texts, current 2, stale 0, new 0, "
                               "unaccepted 0, rejected 0, waived 0\n");

    // Assets 폴더가 이미 있으면 새 폴더 파일만 만든다(Hud·_Root는 같음).
    StringBuilder<256> shop(TextAllocator());
    AppendAssetSource(shop, ShopKey, "Coins", ShopAsset, "CoinLabel");
    WriteMetaFile(scratch, AssetSourceFolder, "en", "Shop", shop.View());
    (void)ExportKorean(scratch, root, AssetPoName, ExportPoFormat);
    FillAssetPo(scratch, "Coins", "동전");
    CapturedOutput second;
    CHECK(RunImport(Span<const StringView>(args), second) == TextImportCommandSuccess);
    const String shopLine =
        AssetImportedLine("imported", ShopKey, "Engine/Content/Localization/ko/Assets/Shop.json5");
    const StringView shopLines[] = {shopLine.View()};
    ExpectLines(second.out.View(), Span<const StringView>(shopLines));
    CHECK(scratch.Read(AssetKoreanHud).View() == hudFile.View());
}

// 에셋 원문의 루트에 언어 폴더가 없으면 그 항목을 거부하고 언어 폴더를 만들지 않는다.
TEST(TextAssetExchange_ImportAssetsNeedCultureFolder) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    scratch.Write("Engine/Plugins/Tools/Zed/Zed.rocksplugin", PluginDescriptorText);
    scratch.Write("Engine/Plugins/Tools/Zed/Source/ZedMod/ZedMod.Build.cs", "// rules\n");
    scratch.Write("Engine/Plugins/Tools/Zed/Source/ZedMod/Zed.cpp",
                  "auto z = Loc(\"Zed.Name\", \"Zed\");\n");
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<256> hud(TextAllocator());
    AppendAssetSource(hud, ScoreKey, "Score", HudAsset, "ScoreLabel");
    WriteMetaFile(scratch, "Engine/Plugins/Tools/Zed/Content/Localization/en/Assets", "en", "Hud",
                  hud.View());
    (void)ExportKorean(scratch, root, AssetPoName, ExportPoFormat);
    FillAssetPo(scratch, "Score", "점수");

    const String po = scratch.Path(AssetPoName);
    const StringView args[] = {root.View(), po.View(), "--culture=ko", "--apply"};
    CapturedOutput captured;
    CHECK(RunImport(Span<const StringView>(args), captured) == TextImportCommandFailed);
    StringBuilder<256> refused(TextAllocator());
    refused.Append(": error: text '")
        .Append(ScoreKey)
        .Append("' has no ko entry and Engine/Plugins/Tools/Zed/Content/Localization has no ko "
                "folder\n");
    CHECK(refused.Status());
    const StringView lines[] = {refused.View()};
    ExpectLines(captured.err.View(), Span<const StringView>(lines));
    CHECK(!FolderExists(scratch, "Engine/Plugins/Tools/Zed/Content/Localization/ko"));
}

// CSV·XLIFF 왕복도 에셋 항목을 Assets 언어 파일에 쓴다(CSV area 칸은 읽지 않는다).
TEST(TextAssetExchange_ImportCsvAndXliff) {
    struct Case {
        StringView name;
        StringView format;
        StringView from;
        StringView to;
    };

    const Case cases[] = {
        {"ko.csv", ExportCsvFormat, ",Assets.UI,Quit,,new,", ",Changed.Area,Quit,나가기,new,"},
        {"ko.xlf", ExportXliffFormat, "<source>Quit</source>\n",
         "<source>Quit</source>\n        <target state=\"translated\">나가기</target>\n"},
    };
    for (const Case& test : cases) {
        CommandScratch scratch;
        const String root = RootArgument(scratch);
        MakeAssetRepository(scratch, root);
        (void)ExportKorean(scratch, root, test.name, test.format);
        ReplaceOnce(scratch, test.name, test.from, test.to);

        const String file = scratch.Path(test.name);
        const StringView args[] = {root.View(), file.View(), "--culture=ko", "--apply"};
        CapturedOutput captured;
        CHECK(RunImport(Span<const StringView>(args), captured) == TextImportCommandSuccess);
        const String quit = AssetImportedLine("imported", QuitKey, AssetKoreanUi);
        const bool imported =
            captured.out.View().Contains(quit.View(), StringComparison::CaseSensitive);
        CHECK(imported);
        if (!imported) {
            Show(captured);
        }

        CHECK(scratch.Read(AssetKoreanUi)
                  .View()
                  .Contains("\"text\": \"나가기\"", StringComparison::CaseSensitive));
    }
}

// 통째로 거부된 언어 파일은 범위별이다: `ko/Assets` 파일이 거부되면 항목 없는 에셋 키(Quit)만,
// `ko` 파일이 거부되면 항목 없는 코드 문구 키(Common.Ok)만 거부하고, `ko/Meta` 파일의 거부는 둘 다
// 막지 않는다.
TEST(TextAssetExchange_ImportRejectedScope) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeAssetRepository(scratch, root);
    WriteKorean(scratch, "Ui", "");
    StringBuilder<ImportTextBytes> file(TextAllocator());
    file.Append(AssetPoHeader)
        .Append("msgctxt \"")
        .Append(QuitKey)
        .Append("\"\nmsgid \"Quit\"\nmsgstr \"나가기\"\n\n")
        .Append("msgctxt \"Common.Ok\"\nmsgid \"OK\"\nmsgstr \"좋아\"\n");
    CHECK(file.Status());
    scratch.Write(AssetPoName, file.View());
    const String po = scratch.Path(AssetPoName);
    const StringView args[] = {root.View(), po.View(), "--culture=ko", "--trust-unbased"};
    const String wouldQuit = AssetImportedLine("would import", QuitKey, AssetKoreanUi);
    const StringView wouldOk = "would import Common.Ok (Engine/Content/Localization/ko/Ui.json5)\n";
    const StringView oneRefused = "text-import ko: 1 imported, 0 cleared, 0 unchanged, 0 not "
                                  "reviewed, 0 empty, 0 conflicts, 1 refused (preview; add "
                                  "--apply to write)\n";

    // ko/Assets/UI가 거부되면 항목 없는 에셋 키(Quit)만 거부한다.
    const String ui = scratch.Read(AssetKoreanUi);
    scratch.Write(AssetKoreanUi, "{ broken");
    CapturedOutput assets;
    CHECK(RunImport(Span<const StringView>(args), assets) == TextImportCommandFailed);
    const String quitRefused = AssetRejectedFileLine(5, QuitKey);
    const StringView assetsErr[] = {quitRefused.View()};
    ExpectLines(assets.err.View(), Span<const StringView>(assetsErr));
    const StringView assetsOut[] = {wouldOk};
    ExpectLines(assets.out.View(), Span<const StringView>(assetsOut));
    ExpectEnd(assets, oneRefused);

    // 반대: ko/Alpha가 거부되면 항목 없는 코드 문구 키(Common.Ok)만 거부한다.
    scratch.Write(AssetKoreanUi, ui.View());
    const String alpha = scratch.Read(KoreanAlpha);
    scratch.Write(KoreanAlpha, "{ broken");
    CapturedOutput code;
    CHECK(RunImport(Span<const StringView>(args), code) == TextImportCommandFailed);
    const String okRefused = AssetRejectedFileLine(9, "Common.Ok");
    const StringView codeErr[] = {okRefused.View()};
    ExpectLines(code.err.View(), Span<const StringView>(codeErr));
    const StringView codeOut[] = {wouldQuit.View()};
    ExpectLines(code.out.View(), Span<const StringView>(codeOut));
    ExpectEnd(code, oneRefused);

    // ko/Meta 파일의 거부는 코드 문구·에셋 키를 막지 않는다.
    scratch.Write(KoreanAlpha, alpha.View());
    scratch.Write("Engine/Content/Localization/ko/Meta/Broken.json5", "{ broken");
    CapturedOutput meta;
    (void)RunImport(Span<const StringView>(args), meta);
    const StringView metaOut[] = {wouldQuit.View(), wouldOk};
    ExpectLines(meta.out.View(), Span<const StringView>(metaOut));
    ExpectEnd(meta, "text-import ko: 2 imported, 0 cleared, 0 unchanged, 0 not reviewed, 0 "
                    "empty, 0 conflicts, 0 refused (preview; add --apply to write)\n");
}

} // namespace text_asset_exchange_tests_file
