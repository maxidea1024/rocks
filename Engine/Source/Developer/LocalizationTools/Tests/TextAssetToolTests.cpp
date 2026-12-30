#include "TextAssetTestSupport.h"
#include "TextExportTestSupport.h"

#include <LocalizationTools/TextAcceptCommandlet.h>
#include <LocalizationTools/TextStatusCommandlet.h>

// 도구의 에셋 문구 검사·현황·확정(Docs/Design/Localization 7.7절 "LZ5c3b2 구현 규칙", 10.3절 "에셋
// 문구 도구(LZ5c3b2)"): text-check의 Assets 발견·개수 줄·`Assets/Waivers.json5`·키
// 규칙·`--strict`가 에셋에 듦, text-status의 영역 `Assets.<폴더>`, text-accept의 에셋
// id(내보내기·가져오기는 TextAssetExchangeTests.cpp).
using namespace rocks;

namespace text_asset_tool_tests_file {

using namespace rocks::texttooltest;
using namespace rocks::textchecktest;
using namespace rocks::textexporttest;
using namespace rocks::textmetadatatest;
using namespace rocks::textassettest;

namespace {

constexpr StringView BrokenKey = "20000000-0000-4000-8000-000000000008";
constexpr StringView AngerKey = "20000000-0000-4000-8000-000000000009";
constexpr StringView CountKey = "20000000-0000-4000-8000-00000000000c";
constexpr StringView ZoomMetaKey = "30000000-0000-4000-8000-000000000001";

constexpr StringView AssetCodeCountLine =
    "text-check ko: 3 texts, current 3, stale 0, new 0, unaccepted 0, rejected 0, waived 0\n";

int32 RunAssetAccept(Span<const StringView> args, CapturedOutput& captured) {
    CommandletOutput output{&CapturedOutput::Write, &captured};
    auto ran = RunTextAcceptCommand(nullptr, args, output);
    CHECK(ran);
    return ran ? ran.Value() : -1;
}

int32 RunAssetStatus(Span<const StringView> args, CapturedOutput& captured) {
    CommandletOutput output{&CapturedOutput::Write, &captured};
    auto ran = RunTextStatusCommand(nullptr, args, output);
    CHECK(ran);
    return ran ? ran.Value() : -1;
}

// 줄마다 text에 있는지 본다(없는 줄은 보여 준다).
void ExpectAssetLines(StringView text, Span<const StringView> lines) {
    for (const StringView line : lines) {
        const bool found = text.Contains(line, StringComparison::CaseSensitive);
        CHECK(found);
        if (!found) {
            printf("missing: %.*s\n", static_cast<int>(line.ByteCount()), line.Data());
        }
    }
}

// 표준 출력이 golden과 같은지 본다(다르면 출력 전체를 보여 준다).
void ExpectAssetOut(const CapturedOutput& captured, StringView golden) {
    CHECK(captured.out.View() == golden);
    if (captured.out.View() != golden) {
        Show(captured);
    }
}

// 진단 끝줄을 본다(다르면 출력 전체를 보여 준다).
void ExpectAssetEnd(const CapturedOutput& captured, StringView end) {
    const bool ends = captured.err.View().EndsWith(end, StringComparison::CaseSensitive);
    CHECK(ends);
    if (!ends) {
        Show(captured);
    }
}

// `<prefix><key><suffix>` 글자다.
String KeyLine(StringView prefix, StringView key, StringView suffix) {
    StringBuilder<512> line(TextAllocator());
    line.Append(prefix).Append(key).Append(suffix);
    CHECK(line.Status());
    String out(TextAllocator());
    CHECK(out.TryAssign(line.View()));
    return out;
}

// relative(승인 파일 경로)에 승인 entries를 쓴다.
void WriteWaiversAt(const CommandScratch& scratch, StringView relative, StringView entries) {
    StringBuilder<2048> file(TextAllocator());
    file.Append("{\n  format: 1,\n  culture: \"ko\",\n  waivers: {\n")
        .Append(entries)
        .Append("  },\n}\n");
    CHECK(file.Status());
    scratch.Write(relative, file.View());
}

// ko/Assets/Waivers.json5에 승인 entries를 쓴다.
void WriteAssetWaivers(const CommandScratch& scratch, StringView entries) {
    WriteWaiversAt(scratch, "Engine/Content/Localization/ko/Assets/Waivers.json5", entries);
}

// 줄마다(첫 줄 `text-status <언어>` 뒤) code point 수가 같은지 본다(표 칸이 맞는지).
void ExpectAlignedTable(StringView table) {
    usize width = 0;
    usize lines = 0;
    usize start = 0;
    while (start < table.ByteCount()) {
        const usize end = table.Find("\n", StringComparison::CaseSensitive,
                                     StringSearchDirection::FromStart, start);
        REQUIRE(end != StringView::NotFound);
        auto counted = table.SliceBytes(start, end - start).TryCountCodePoints();
        REQUIRE(counted);
        if (lines == 1) {
            width = counted.Value();
        } else if (lines > 1) {
            CHECK(counted.Value() == width);
        }

        ++lines;
        start = end + 1;
    }

    CHECK(lines > 2);
}

// 승인 하나의 JSON5 조각이다.
void AppendAssetWaiver(StringBuilderBase& out, StringView key, StringView source,
                       StringView translation) {
    out.Append("    \"")
        .Append(key)
        .Append("\": { \"whitespace\": { sourceRevision: \"")
        .Append(Revision(source).View())
        .Append("\", translation: \"")
        .Append(TextAcceptanceHash(translation).View())
        .Append("\", reason: \"the hint ends with a space\" } },\n");
}

constexpr StringView AssetCountLine = "text-check ko Assets: 7 texts, current 4, stale 1, new 1, "
                                      "unaccepted 1, rejected 0, waived 0\n";

} // namespace

// Assets가 있으면 코드 문구 줄 뒤에 에셋만 센 줄이 붙고(needs-review는 current), 에셋 항목의 발견은
// Assets 파일 자리에 나온다. Assets가 없으면 줄이 없다.
TEST(TextAssetTools_CheckCountsAndFindings) {
    CommandScratch plain;
    const String plainRoot = RootArgument(plain);
    MakeCleanRepository(plain);
    Sync(plainRoot);
    const StringView plainArgs[] = {plainRoot.View()};
    CapturedOutput withoutAssets;
    CHECK(RunCheck(Span<const StringView>(plainArgs), withoutAssets) == TextCheckCommandSuccess);
    CHECK(!withoutAssets.out.View().Contains(" Assets:", StringComparison::CaseSensitive));

    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeAssetRepository(scratch, root);
    const StringView args[] = {root.View()};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandSuccess);
    StringBuilder<512> counts(TextAllocator());
    counts.Append(AssetCodeCountLine).Append(AssetCountLine);
    CHECK(counts.Status());
    ExpectAssetOut(captured, counts.View());
    const String whitespace =
        KeyLine(": warning: text '", HintKey,
                "' has 0 leading and 1 trailing whitespace characters, but the source text has 0 "
                "and 0\n");
    const StringView lines[] = {whitespace.View()};
    ExpectAssetLines(captured.err.View(), Span<const StringView>(lines));
    CHECK(captured.err.View().Contains(AssetKoreanUi, StringComparison::CaseSensitive));
    ExpectAssetEnd(captured, "text-check: 0 errors, 1 warnings\n");
}

// --strict의 출시 문은 에셋 문구에도 든다(게임에 쿠킹된다): needs-review·확정 전·승인하지 않은
// 경고는 오류이고(안내 경로는 ko/Assets/Waivers.json5), new·stale은 Assets 오류 줄이다.
TEST(TextAssetTools_StrictGatesAssetTexts) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeAssetRepository(scratch, root);
    const StringView args[] = {root.View(), "--strict"};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandFailed);
    const String review = KeyLine(": error: text '", ReviewKey,
                                  "' needs review (state: needs-review); check it and run "
                                  "text-accept\n");
    const String options =
        KeyLine(": error: text '", OptionsKey, "' is not accepted; check it and run text-accept\n");
    const String waive = KeyLine("; waive it in ko/Assets/Waivers.json5: \"", HintKey,
                                 "\": { \"whitespace\": { sourceRevision: \"");
    const StringView lines[] = {
        review.View(),
        options.View(),
        waive.View(),
        "text-check ko Assets: error: 1 texts have no ko translation\n",
        "text-check ko Assets: error: 1 ko translations are stale\n",
    };
    ExpectAssetLines(captured.err.View(), Span<const StringView>(lines));
    // 코드 문구는 모두 확정이라 코드 문구 범위의 오류 줄은 없다.
    CHECK(!captured.err.View().Contains("text-check ko: error", StringComparison::CaseSensitive));
    ExpectAssetEnd(captured, "text-check: 5 errors, 0 warnings\n");
}

// `ko/Assets/Waivers.json5`의 승인은 에셋 경고를 끄고 Assets 줄의 waived로 센다. 코드 문구 키는
// Assets Waivers에서 오류다(그 항목만 쓰지 않는다).
TEST(TextAssetTools_AssetWaivers) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeAssetRepository(scratch, root);
    StringBuilder<1024> waivers(TextAllocator());
    AppendAssetWaiver(waivers, HintKey, HintSource, HintText);
    AppendAssetWaiver(waivers, "Alpha.Hello", "Hello {Name}", "안녕 {Name}");
    CHECK(waivers.Status());
    WriteAssetWaivers(scratch, waivers.View());

    const StringView args[] = {root.View()};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandFailed);
    StringBuilder<512> counts(TextAllocator());
    counts.Append(AssetCodeCountLine)
        .Append("text-check ko Assets: 7 texts, current 4, stale 1, new 1, unaccepted 1, rejected "
                "0, waived 1\n");
    CHECK(counts.Status());
    ExpectAssetOut(captured, counts.View());
    CHECK(!captured.err.View().Contains("trailing whitespace", StringComparison::CaseSensitive));
    const StringView lines[] = {
        "ko/Assets/Waivers.json5",
        ": error: the waiver key 'Alpha.Hello' is not an asset text id in the standard form\n",
    };
    ExpectAssetLines(captured.err.View(), Span<const StringView>(lines));
}

// 승인은 그 파일 폴더의 범위 항목만 끈다: `ko/Meta/Waivers.json5`의 에셋 id 승인은 쓰이지 않고 그
// 이유로 경고한다(경고는 그대로 나온다).
TEST(TextAssetTools_WaiverInOtherFolder) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeAssetRepository(scratch, root);
    StringBuilder<1024> waivers(TextAllocator());
    AppendAssetWaiver(waivers, HintKey, HintSource, HintText);
    CHECK(waivers.Status());
    WriteWaiversAt(scratch, "Engine/Content/Localization/ko/Meta/Waivers.json5", waivers.View());

    const StringView args[] = {root.View()};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandSuccess);
    StringBuilder<512> counts(TextAllocator());
    counts.Append(AssetCodeCountLine).Append(AssetCountLine);
    CHECK(counts.Status());
    ExpectAssetOut(captured, counts.View());
    const String unused =
        KeyLine(": warning: the waiver for '", HintKey,
                "' whitespace no longer applies (the text belongs in the Assets folder, so its "
                "waiver belongs there too)\n");
    const StringView lines[] = {"ko/Meta/Waivers.json5", unused.View(), "trailing whitespace"};
    ExpectAssetLines(captured.err.View(), Span<const StringView>(lines));
    ExpectAssetEnd(captured, "text-check: 0 errors, 2 warnings\n");
}

// 에셋 번역은 서식으로 검사한다: 문법이 깨진 번역은 오류이고 rejected로 센다(메타데이터와 다르다).
TEST(TextAssetTools_AssetTranslationsArePatterns) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeAssetRepository(scratch, root);
    StringBuilder<512> hudSource(TextAllocator());
    AppendAssetSource(hudSource, BrokenKey, "{Count} files", MenuAsset, "Counter");
    WriteMetaFile(scratch, AssetSourceFolder, "en", "Hud", hudSource.View());
    StringBuilder<512> hud(TextAllocator());
    AppendAccepted(hud, BrokenKey, "{Count 파일", "{Count} files");
    WriteMetaFile(scratch, AssetKoreanFolder, "ko", "Hud", hud.View());

    const StringView args[] = {root.View()};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandFailed);
    StringBuilder<512> counts(TextAllocator());
    counts.Append(AssetCodeCountLine)
        .Append("text-check ko Assets: 8 texts, current 4, stale 1, new 1, unaccepted 1, rejected "
                "1, waived 0\n");
    CHECK(counts.Status());
    ExpectAssetOut(captured, counts.View());
    const String broken = KeyLine(": error: text '", BrokenKey, "' has a text pattern error");
    const StringView lines[] = {broken.View(), "ko/Assets/Hud.json5"};
    ExpectAssetLines(captured.err.View(), Span<const StringView>(lines));
}

// text-status: 에셋 원문의 영역은 `Assets.<폴더>`(`_Root`·비ASCII 폴더 포함, byte 순)이고 단어 수는
// 서식으로 센다(`{Count} files`는 에셋이면 1단어, 메타데이터면 글자 그대로 2단어). needs-review는
// translated, 합계는 모든 영역을 더한다. 표의 영역 칸 폭은 code point 수다.
TEST(TextAssetTools_StatusAreas) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeAssetRepository(scratch, root);
    StringBuilder<512> angerSource(TextAllocator());
    AppendAssetSource(angerSource, AngerKey, "Anger",
                      "/Game/Ärger/Face 0a000000-0000-0000-0000-"
                      "000000000003",
                      "Label");
    AppendAssetSource(angerSource, CountKey, "{Count} files",
                      "/Game/Ärger/Face 0a000000-0000-0000-0000-"
                      "000000000003",
                      "Counter");
    WriteMetaFile(scratch, AssetSourceFolder, "en", "Ärger", angerSource.View());
    StringBuilder<512> anger(TextAllocator());
    AppendAccepted(anger, AngerKey, "분노", "Anger");
    WriteMetaFile(scratch, AssetKoreanFolder, "ko", "Ärger", anger.View());
    StringBuilder<256> zoom(TextAllocator());
    AppendMetaSource(zoom, ZoomMetaKey, "{Count} files", "Camera.zoom.DisplayName");
    WriteMetaFile(scratch, MetaSourceFolder, "en", "Zoom", zoom.View());

    const StringView args[] = {root.View(), "--format=csv", "--culture=ko"};
    CapturedOutput captured;
    CHECK(RunAssetStatus(Span<const StringView>(args), captured) == TextStatusCommandSuccess);
    ExpectAssetOut(
        captured,
        "culture,area,total,translated,reviewed,stale,unaccepted,new,rejected,words,todo\n"
        "ko,Alpha,2,2,0,0,0,0,0,2,0\n"
        "ko,Assets.UI,6,3,0,1,1,1,0,8,3\n"
        "ko,Assets._Root,1,1,0,0,0,0,0,1,0\n"
        "ko,Assets.Ärger,2,1,0,0,0,1,0,2,1\n"
        "ko,Common,1,1,0,0,0,0,0,1,0\n"
        "ko,Meta.Zoom,1,0,0,0,0,1,0,2,2\n"
        "ko,(total),13,8,0,1,1,3,0,16,6\n");
    CHECK(captured.err.View().IsEmpty());

    const StringView tableArgs[] = {root.View(), "--culture=ko"};
    CapturedOutput table;
    CHECK(RunAssetStatus(Span<const StringView>(tableArgs), table) == TextStatusCommandSuccess);
    CHECK(table.out.View().Contains("\nAssets.Ärger ", StringComparison::CaseSensitive));
    ExpectAlignedTable(table.out.View());
}

// text-accept --key=<에셋 id>는 Assets 언어 파일의 항목을 확정한다. 다음 text-check에서 에셋 확정
// 전이 없다.
TEST(TextAssetTools_AcceptAssetKey) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeAssetRepository(scratch, root);
    const String key = KeyLine("--key=", OptionsKey, StringView());
    const StringView args[] = {root.View(), "--culture=ko", key.View()};
    CapturedOutput captured;
    CHECK(RunAssetAccept(Span<const StringView>(args), captured) == TextAcceptCommandSuccess);
    StringBuilder<256> accepted(TextAllocator());
    accepted.Append("accepted ")
        .Append(OptionsKey)
        .Append(" (")
        .Append(AssetKoreanUi)
        .Append(")\n");
    CHECK(accepted.Status());
    ExpectAssetOut(captured, accepted.View());

    const String after = scratch.Read(AssetKoreanUi);
    StringBuilder<128> hash(TextAllocator());
    hash.Append("\"accepted\": \"").Append(TextAcceptanceHash("설정").View()).Append("\"");
    CHECK(hash.Status());
    CHECK(after.View().Contains(hash.View(), StringComparison::CaseSensitive));

    const StringView checkArgs[] = {root.View()};
    CapturedOutput check;
    CHECK(RunCheck(Span<const StringView>(checkArgs), check) == TextCheckCommandSuccess);
    StringBuilder<512> counts(TextAllocator());
    counts.Append(AssetCodeCountLine)
        .Append("text-check ko Assets: 7 texts, current 5, stale 1, new 1, unaccepted 0, rejected "
                "0, waived 0\n");
    CHECK(counts.Status());
    ExpectAssetOut(check, counts.View());

    // --all-unaccepted는 에셋 대상(확정 전 Options, needs-review Review)도 확정한다.
    CommandScratch all;
    const String allRoot = RootArgument(all);
    MakeAssetRepository(all, allRoot);
    const StringView allArgs[] = {allRoot.View(), "--culture=ko", "--all-unaccepted"};
    CapturedOutput allCaptured;
    CHECK(RunAssetAccept(Span<const StringView>(allArgs), allCaptured) == TextAcceptCommandSuccess);
    const String optionsLine = KeyLine("accepted ", OptionsKey, " (");
    const String reviewLine = KeyLine("accepted ", ReviewKey, " (");
    const StringView acceptedLines[] = {optionsLine.View(), reviewLine.View()};
    ExpectAssetLines(allCaptured.out.View(), Span<const StringView>(acceptedLines));
    CHECK(all.Read(AssetKoreanUi).View().Contains(hash.View(), StringComparison::CaseSensitive));
}

} // namespace text_asset_tool_tests_file
