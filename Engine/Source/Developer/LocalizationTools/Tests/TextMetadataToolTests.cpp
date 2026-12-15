#include "TextExportTestSupport.h"

#include <LocalizationTools/TextAcceptCommandlet.h>
#include <LocalizationTools/TextStatusCommandlet.h>

// 도구의 메타데이터 검사·현황(Docs/Design/Localization 7.7절 "LZ5a2c1 구현 규칙", 10.3절 "도구의
// 메타데이터 검사·현황(LZ5a2c1)"): text-check의 Meta 발견·개수 줄·`Meta/Waivers.json5`·Waivers 키
// 규칙·`--strict` 범위, text-status의 영역 `Meta.<모듈>`과 글자 그대로 단어 수, text-accept의
// 메타데이터 키·`--all-unaccepted`·사용법 오류, text-export가 Meta를 내보내지 않음.
using namespace rocks;

namespace text_metadata_tool_tests_file {

using namespace rocks::texttooltest;
using namespace rocks::textchecktest;
using namespace rocks::textexporttest;

namespace {

constexpr StringView MetaSourceFolder = "Engine/Content/Localization/en/Meta";
constexpr StringView MetaKoreanFolder = "Engine/Content/Localization/ko/Meta";
constexpr StringView MetaKoreanLighting = "Engine/Content/Localization/ko/Meta/Lighting.json5";
constexpr StringView KoreanFolder = "Engine/Content/Localization/ko";

// Meta 키(TextId 표준형)다. LoopKey는 Animation, 나머지는 Lighting 파일이다.
constexpr StringView LoopKey = "0a000000-0000-4000-8000-000000000001";
constexpr StringView LightKey = "10000000-0000-4000-8000-000000000001";
constexpr StringView HelpKey = "10000000-0000-4000-8000-000000000002";
constexpr StringView RadiusKey = "10000000-0000-4000-8000-000000000003";
constexpr StringView SpeedKey = "10000000-0000-4000-8000-000000000004";
constexpr StringView IntensityKey = "10000000-0000-4000-8000-000000000005";
// Tags 파일(오류 발견 시험)의 키다.
constexpr StringView TagKey = "30000000-0000-4000-8000-000000000001";
constexpr StringView OldKey = "30000000-0000-4000-8000-000000000002";
constexpr StringView MetaKoreanTags = "Engine/Content/Localization/ko/Meta/Tags.json5";

// 서식이 아닌 도움말 원문이다(`{Count}`도 글자 — 단어 넷).
constexpr StringView HelpSource = "Uses {Count} or none";
// 뒤에 공백이 하나 더 있는 번역문이다(whitespace 경고 — `{Count}`가 없어도 발견이 아니다).
constexpr StringView HelpText = "개수 또는 없음 ";

// 사용법 시험 한 번의 인자 수 상한이다(--root와 둘).
constexpr usize MetaUsageArgsCapacity = 3;

// Meta 파일 하나를 쓴다(folder 아래 <domain>.json5).
void WriteMetaFile(const CommandScratch& scratch, StringView folder, StringView culture,
                   StringView domain, StringView entries) {
    StringBuilder<256> path(TextAllocator());
    path.Append(folder).Append("/").Append(domain).Append(".json5");
    StringBuilder<2048> file(TextAllocator());
    file.Append("{\n  format: 1,\n  culture: \"")
        .Append(culture)
        .Append("\",\n  domain: \"")
        .Append(domain)
        .Append("\",\n  texts: {\n")
        .Append(entries)
        .Append("  },\n}\n");
    CHECK(path.Status());
    CHECK(file.Status());
    scratch.Write(path.View(), file.View());
}

// 메타데이터 원문 항목 한 줄이다(text-sync가 리플렉션에서 쓰는 모양 — source·context).
void AppendMetaSource(StringBuilderBase& out, StringView key, StringView source,
                      StringView context) {
    out.Append("    \"")
        .Append(key)
        .Append("\": { source: \"")
        .Append(source)
        .Append("\", context: \"")
        .Append(context)
        .Append("\" },\n");
}

// 코드 문구는 모두 확정했다(codeUnaccepted면 Alpha.Bye만 확정 전). Meta는 원문 여섯과 ko 항목:
//   LoopKey "Loop" — 확정(Animation 파일)
//   LightKey "Light brightness" — 확정했지만 needs-review
//   HelpKey "Uses {Count} or none" — 확정, whitespace 경고
//   RadiusKey "Radius" — 번역 없음(new)
//   SpeedKey "Speed" — 확정 전
//   IntensityKey "Intensity" — 낡은 원문 위의 확정(stale)
void MakeMetaRepository(const CommandScratch& scratch, const String& root,
                        bool codeUnaccepted = false) {
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    if (codeUnaccepted) {
        alpha.Append("    \"Alpha.Bye\": { text: \"잘 가\", translatedFrom: \"Bye\" },\n");
    } else {
        AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    }

    WriteKorean(scratch, "Alpha", alpha.View());
    StringBuilder<512> ui(TextAllocator());
    AppendAccepted(ui, "Common.Ok", "확인", "OK");
    WriteKorean(scratch, "Ui", ui.View());
    Sync(root);

    StringBuilder<512> animationSource(TextAllocator());
    AppendMetaSource(animationSource, LoopKey, "Loop", "AnimationClip.loop.DisplayName");
    WriteMetaFile(scratch, MetaSourceFolder, "en", "Animation", animationSource.View());
    StringBuilder<512> animation(TextAllocator());
    AppendAccepted(animation, LoopKey, "반복", "Loop");
    WriteMetaFile(scratch, MetaKoreanFolder, "ko", "Animation", animation.View());

    StringBuilder<2048> lightingSource(TextAllocator());
    AppendMetaSource(lightingSource, LightKey, "Light brightness", "Light.intensity.DisplayName");
    AppendMetaSource(lightingSource, HelpKey, HelpSource, "Light.intensity.Help");
    AppendMetaSource(lightingSource, RadiusKey, "Radius", "Light.radius.DisplayName");
    AppendMetaSource(lightingSource, SpeedKey, "Speed", "Light.speed.DisplayName");
    AppendMetaSource(lightingSource, IntensityKey, "Intensity", "Light.power.DisplayName");
    WriteMetaFile(scratch, MetaSourceFolder, "en", "Lighting", lightingSource.View());

    StringBuilder<2048> lighting(TextAllocator());
    lighting.Append("    \"")
        .Append(LightKey)
        .Append("\": { text: \"빛 밝기\", translatedFrom: \"Light brightness\", state: "
                "\"needs-review\", accepted: \"")
        .Append(TextAcceptanceHash("빛 밝기").View())
        .Append("\" },\n");
    AppendAccepted(lighting, HelpKey, HelpText, HelpSource);
    lighting.Append("    \"").Append(RadiusKey).Append("\": { state: \"new\" },\n");
    lighting.Append("    \"").Append(SpeedKey).Append(
        "\": { text: \"속도\", translatedFrom: \"Speed\" },\n");
    AppendAccepted(lighting, IntensityKey, "세기", "Old intensity");
    WriteMetaFile(scratch, MetaKoreanFolder, "ko", "Lighting", lighting.View());
}

// 승인 하나의 JSON5 조각이다(`"<키>": { "<종류>": { … } }`).
void AppendMetaWaiver(StringBuilderBase& out, StringView key, StringView kind, StringView source,
                      StringView translation) {
    out.Append("    \"")
        .Append(key)
        .Append("\": { \"")
        .Append(kind)
        .Append("\": { sourceRevision: \"")
        .Append(Revision(source).View())
        .Append("\", translation: \"")
        .Append(TextAcceptanceHash(translation).View())
        .Append("\", reason: \"the help text ends with a space\" } },\n");
}

// folder(언어 폴더나 그 Meta)에 Waivers.json5를 쓴다.
void WriteMetaWaivers(const CommandScratch& scratch, StringView folder, StringView entries) {
    StringBuilder<256> path(TextAllocator());
    path.Append(folder).Append("/Waivers.json5");
    StringBuilder<2048> file(TextAllocator());
    file.Append("{\n  format: 1,\n  culture: \"ko\",\n  waivers: {\n")
        .Append(entries)
        .Append("  },\n}\n");
    CHECK(path.Status());
    CHECK(file.Status());
    scratch.Write(path.View(), file.View());
}

int32 RunMetaAccept(Span<const StringView> args, CapturedOutput& captured) {
    CommandletOutput output{&CapturedOutput::Write, &captured};
    auto ran = RunTextAcceptCommand(nullptr, args, output);
    CHECK(ran);
    return ran ? ran.Value() : -1;
}

int32 RunMetaStatus(Span<const StringView> args, CapturedOutput& captured) {
    CommandletOutput output{&CapturedOutput::Write, &captured};
    auto ran = RunTextStatusCommand(nullptr, args, output);
    CHECK(ran);
    return ran ? ran.Value() : -1;
}

// 줄마다 text에 있는지 본다(없는 줄은 보여 준다).
void ExpectMetaLines(StringView text, Span<const StringView> lines) {
    for (const StringView line : lines) {
        CHECK(text.Contains(line, StringComparison::CaseSensitive));
        if (!text.Contains(line, StringComparison::CaseSensitive)) {
            printf("missing: %.*s\n", static_cast<int>(line.ByteCount()), line.Data());
        }
    }
}

// 표준 출력이 golden과 같은지 본다(다르면 출력 전체를 보여 준다).
void ExpectMetaOut(const CapturedOutput& captured, StringView golden) {
    CHECK(captured.out.View() == golden);
    if (captured.out.View() != golden) {
        Show(captured);
    }
}

// 진단 끝줄을 본다(다르면 출력 전체를 보여 준다).
void ExpectMetaEnd(const CapturedOutput& captured, StringView end) {
    CHECK(captured.err.View().EndsWith(end, StringComparison::CaseSensitive));
    if (!captured.err.View().EndsWith(end, StringComparison::CaseSensitive)) {
        Show(captured);
    }
}

// `<file>:…: <severity>: <message>` 진단에서 file·severity·message가 맞는 줄이 있는지 본다.
void ExpectDiagnostic(const CapturedOutput& captured, StringView file, StringView severity,
                      StringView message) {
    StringBuilder<512> tail(TextAllocator());
    tail.Append(": ").Append(severity).Append(": ").Append(message).Append("\n");
    CHECK(tail.Status());
    const StringView err = captured.err.View();
    const usize at = err.Find(tail.View(), StringComparison::CaseSensitive);
    const bool found = at != StringView::NotFound;
    CHECK(found);
    if (!found) {
        Show(captured);
        return;
    }

    usize lineStart = at;
    while (lineStart > 0 && err.Data()[lineStart - 1] != '\n') {
        --lineStart;
    }

    CHECK(
        err.SliceBytes(lineStart, at - lineStart).Contains(file, StringComparison::CaseSensitive));
}

constexpr StringView CodeCountLine =
    "text-check ko: 3 texts, current 3, stale 0, new 0, unaccepted 0, rejected 0, waived 0\n";

} // namespace

// Meta가 없으면 Meta 개수 줄이 없다. 있으면 코드 문구 줄 뒤에 메타데이터만 센 줄이 붙고, Meta
// 항목의 발견은 Meta 파일 자리에 나온다(`{Count}`가 빠진 번역은 발견이 아니다 — 글자 그대로).
TEST(TextMetaTools_CheckCountsAndFindings) {
    CommandScratch plain;
    const String plainRoot = RootArgument(plain);
    MakeCleanRepository(plain);
    Sync(plainRoot);
    const StringView plainArgs[] = {plainRoot.View()};
    CapturedOutput withoutMeta;
    CHECK(RunCheck(Span<const StringView>(plainArgs), withoutMeta) == TextCheckCommandSuccess);
    CHECK(!withoutMeta.out.View().Contains(" Meta:", StringComparison::CaseSensitive));

    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeMetaRepository(scratch, root);
    const StringView args[] = {root.View()};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandSuccess);
    StringBuilder<512> counts(TextAllocator());
    counts.Append(CodeCountLine)
        .Append("text-check ko Meta: 6 texts, current 3, stale 1, new 1, unaccepted 1, rejected "
                "0, waived 0\n");
    CHECK(counts.Status());
    ExpectMetaOut(captured, counts.View());

    StringBuilder<256> whitespace(TextAllocator());
    whitespace.Append("text '").Append(HelpKey).Append(
        "' has 0 leading and 1 trailing whitespace characters, but the source text has 0 "
        "and 0");
    CHECK(whitespace.Status());
    ExpectDiagnostic(captured, MetaKoreanLighting, "warning", whitespace.View());
    CHECK(!captured.err.View().Contains("argument", StringComparison::CaseSensitive));
    ExpectMetaEnd(captured, "text-check: 0 errors, 1 warnings\n");
}

// --strict의 출시 문은 코드 문구에만 든다: Meta의 needs-review·확정 전·new·stale·승인하지 않은
// 경고는 오류가 아니다(경고는 경고로 남는다). 같은 실행에서 코드 문구의 확정 전 항목은 오류다.
TEST(TextMetaTools_StrictGatesCodeTextsOnly) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeMetaRepository(scratch, root);
    const StringView strictArgs[] = {root.View(), "--strict"};
    CapturedOutput strict;
    CHECK(RunCheck(Span<const StringView>(strictArgs), strict) == TextCheckCommandSuccess);
    const StringView err = strict.err.View();
    CHECK(!err.Contains("needs review", StringComparison::CaseSensitive));
    CHECK(!err.Contains("is not accepted", StringComparison::CaseSensitive));
    CHECK(!err.Contains("have no ko translation", StringComparison::CaseSensitive));
    CHECK(!err.Contains("are stale", StringComparison::CaseSensitive));
    CHECK(!err.Contains("waive it in", StringComparison::CaseSensitive));
    ExpectMetaEnd(strict, "text-check: 0 errors, 1 warnings\n");

    CommandScratch mixed;
    const String mixedRoot = RootArgument(mixed);
    MakeMetaRepository(mixed, mixedRoot, true);
    const StringView mixedArgs[] = {mixedRoot.View(), "--strict"};
    CapturedOutput gated;
    CHECK(RunCheck(Span<const StringView>(mixedArgs), gated) == TextCheckCommandFailed);
    const StringView lines[] = {
        ": error: text 'Alpha.Bye' is not accepted; check it and run text-accept\n",
    };
    ExpectMetaLines(gated.err.View(), Span<const StringView>(lines));
    ExpectMetaEnd(gated, "text-check: 1 errors, 1 warnings\n");
}

// `ko/Meta/Waivers.json5`의 승인은 Meta 경고를 끄고 Meta 줄의 waived로 센다. 안 쓰인 Meta 승인은
// 까닭과 함께 경고한다.
TEST(TextMetaTools_MetaWaivers) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeMetaRepository(scratch, root);
    StringBuilder<1024> waivers(TextAllocator());
    AppendMetaWaiver(waivers, HelpKey, "whitespace", HelpSource, HelpText);
    AppendMetaWaiver(waivers, RadiusKey, "whitespace", "Radius", "반지름");
    CHECK(waivers.Status());
    WriteMetaWaivers(scratch, MetaKoreanFolder, waivers.View());

    const StringView args[] = {root.View(), "--strict"};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandSuccess);
    StringBuilder<512> counts(TextAllocator());
    counts.Append(CodeCountLine)
        .Append("text-check ko Meta: 6 texts, current 3, stale 1, new 1, unaccepted 1, rejected "
                "0, waived 1\n");
    CHECK(counts.Status());
    ExpectMetaOut(captured, counts.View());
    CHECK(!captured.err.View().Contains("trailing whitespace", StringComparison::CaseSensitive));

    StringBuilder<256> unused(TextAllocator());
    unused.Append("the waiver for '")
        .Append(RadiusKey)
        .Append("' whitespace no longer applies (the translation was not checked (no "
                "translation))");
    CHECK(unused.Status());
    ExpectDiagnostic(captured, "Engine/Content/Localization/ko/Meta/Waivers.json5", "warning",
                     unused.View());
    ExpectMetaEnd(captured, "text-check: 0 errors, 1 warnings\n");
}

// Waivers 키 규칙은 폴더를 따른다: 언어 폴더에 메타데이터 키, Meta에 코드 문구 키는 오류다.
TEST(TextMetaTools_WaiverKeySpaces) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeMetaRepository(scratch, root);
    StringBuilder<1024> metaInCode(TextAllocator());
    AppendMetaWaiver(metaInCode, HelpKey, "whitespace", HelpSource, HelpText);
    CHECK(metaInCode.Status());
    WriteMetaWaivers(scratch, KoreanFolder, metaInCode.View());
    StringBuilder<1024> codeInMeta(TextAllocator());
    AppendMetaWaiver(codeInMeta, "Alpha.Hello", "missing-argument", "Hello {Name}", "안녕 {Name}");
    CHECK(codeInMeta.Status());
    WriteMetaWaivers(scratch, MetaKoreanFolder, codeInMeta.View());

    const StringView args[] = {root.View()};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandFailed);
    StringBuilder<256> notCode(TextAllocator());
    notCode.Append("the waiver key '").Append(HelpKey).Append("' is not a text key");
    CHECK(notCode.Status());
    ExpectDiagnostic(captured, "Engine/Content/Localization/ko/Waivers.json5", "error",
                     notCode.View());
    ExpectDiagnostic(captured, "Engine/Content/Localization/ko/Meta/Waivers.json5", "error",
                     "the waiver key 'Alpha.Hello' is not a metadata text id in the standard "
                     "form");

    // 자리가 틀린 승인은 쓰이지 않는다(Meta 경고가 남고 waived는 0).
    StringBuilder<512> counts(TextAllocator());
    counts.Append(CodeCountLine)
        .Append("text-check ko Meta: 6 texts, current 3, stale 1, new 1, unaccepted 1, rejected "
                "0, waived 0\n");
    CHECK(counts.Status());
    ExpectMetaOut(captured, counts.View());
    CHECK(captured.err.View().Contains("trailing whitespace", StringComparison::CaseSensitive));
}

// Meta의 오류 발견(리치 텍스트 태그)은 범위와 상관없이 오류이고 rejected로 센다. 낡은 원문 위에서
// 고친 Meta 확정 전 항목은 --strict여도 경고다.
TEST(TextMetaTools_MetaErrorsStayErrors) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeMetaRepository(scratch, root);
    StringBuilder<512> tagsSource(TextAllocator());
    AppendMetaSource(tagsSource, TagKey, "Use <b>bold</>", "Light.bold.Help");
    AppendMetaSource(tagsSource, OldKey, "Old", "Light.old.DisplayName");
    WriteMetaFile(scratch, MetaSourceFolder, "en", "Tags", tagsSource.View());
    StringBuilder<512> tags(TextAllocator());
    AppendAccepted(tags, TagKey, "굵게 쓰기", "Use <b>bold</>");
    tags.Append("    \"").Append(OldKey).Append(
        "\": { text: \"옛\", translatedFrom: \"Older\" },\n");
    WriteMetaFile(scratch, MetaKoreanFolder, "ko", "Tags", tags.View());

    const StringView args[] = {root.View(), "--strict"};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandFailed);
    StringBuilder<512> counts(TextAllocator());
    counts.Append(CodeCountLine)
        .Append("text-check ko Meta: 8 texts, current 3, stale 1, new 1, unaccepted 2, rejected "
                "1, waived 0\n");
    CHECK(counts.Status());
    ExpectMetaOut(captured, counts.View());

    StringBuilder<256> tag(TextAllocator());
    tag.Append("text '").Append(TagKey).Append(
        "' is missing or changes rich text tag <b> of the source text");
    StringBuilder<256> old(TextAllocator());
    old.Append("text '").Append(OldKey).Append(
        "' was edited on an old source and is not accepted; check it against the new "
        "source and run text-accept");
    CHECK(tag.Status());
    CHECK(old.Status());
    ExpectDiagnostic(captured, MetaKoreanTags, "error", tag.View());
    ExpectDiagnostic(captured, MetaKoreanTags, "warning", old.View());
    ExpectMetaEnd(captured, "text-check: 1 errors, 2 warnings\n");
}

// text-status: Meta 원문의 영역은 `Meta.<모듈>`(Meta 파일 이름)이고 단어 수는 글자 그대로다
// (`{Count}`도 한 단어). needs-review는 translated, 합계는 모든 영역을 더한다.
TEST(TextMetaTools_StatusAreasAndLiteralWords) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeMetaRepository(scratch, root);
    const StringView args[] = {root.View(), "--format=csv", "--culture=ko"};
    CapturedOutput captured;
    CHECK(RunMetaStatus(Span<const StringView>(args), captured) == TextStatusCommandSuccess);
    ExpectMetaOut(
        captured,
        "culture,area,total,translated,reviewed,stale,unaccepted,new,rejected,words,todo\n"
        "ko,Alpha,2,2,0,0,0,0,0,2,0\n"
        "ko,Common,1,1,0,0,0,0,0,1,0\n"
        "ko,Meta.Animation,1,1,0,0,0,0,0,1,0\n"
        "ko,Meta.Lighting,5,2,0,1,1,1,0,9,3\n"
        "ko,(total),9,6,0,1,1,1,0,13,3\n");
    CHECK(captured.err.View().IsEmpty());
}

// text-accept --key=<메타데이터 키>는 Meta 언어 파일의 항목을 확정한다. 다음 text-check에서 Meta
// 확정 전이 없다.
TEST(TextMetaTools_AcceptMetadataKey) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeMetaRepository(scratch, root);
    StringBuilder<64> key(TextAllocator());
    key.Append("--key=").Append(SpeedKey);
    CHECK(key.Status());
    const StringView args[] = {root.View(), "--culture=ko", key.View()};
    CapturedOutput captured;
    CHECK(RunMetaAccept(Span<const StringView>(args), captured) == TextAcceptCommandSuccess);
    StringBuilder<256> accepted(TextAllocator());
    accepted.Append("accepted ")
        .Append(SpeedKey)
        .Append(" (")
        .Append(MetaKoreanLighting)
        .Append(")\n");
    CHECK(accepted.Status());
    ExpectMetaOut(captured, accepted.View());
    ExpectMetaEnd(captured, "text-accept: 1 accepted, 0 refused\n");

    const String after = scratch.Read(MetaKoreanLighting);
    StringBuilder<128> hash(TextAllocator());
    hash.Append("\"accepted\": \"").Append(TextAcceptanceHash("속도").View()).Append("\"");
    CHECK(hash.Status());
    CHECK(after.View().Contains(hash.View(), StringComparison::CaseSensitive));
    CHECK(after.View().Contains("\"translatedFrom\": \"Speed\"", StringComparison::CaseSensitive));

    const StringView checkArgs[] = {root.View()};
    CapturedOutput check;
    CHECK(RunCheck(Span<const StringView>(checkArgs), check) == TextCheckCommandSuccess);
    StringBuilder<512> counts(TextAllocator());
    counts.Append(CodeCountLine)
        .Append("text-check ko Meta: 6 texts, current 4, stale 1, new 1, unaccepted 0, rejected "
                "0, waived 0\n");
    CHECK(counts.Status());
    ExpectMetaOut(check, counts.View());
}

// --all-unaccepted는 코드 문구와 메타데이터 대상(확정 전, needs-review)을 함께 확정한다.
TEST(TextMetaTools_AcceptAllIncludesMetadata) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeMetaRepository(scratch, root, true);
    const StringView args[] = {root.View(), "--culture=ko", "--all-unaccepted"};
    CapturedOutput captured;
    CHECK(RunMetaAccept(Span<const StringView>(args), captured) == TextAcceptCommandSuccess);
    StringBuilder<256> light(TextAllocator());
    light.Append("accepted ")
        .Append(LightKey)
        .Append(" (")
        .Append(MetaKoreanLighting)
        .Append(")\n");
    StringBuilder<256> speed(TextAllocator());
    speed.Append("accepted ")
        .Append(SpeedKey)
        .Append(" (")
        .Append(MetaKoreanLighting)
        .Append(")\n");
    CHECK(light.Status());
    CHECK(speed.Status());
    const StringView lines[] = {
        "accepted Alpha.Bye (Engine/Content/Localization/ko/Alpha.json5)\n",
        light.View(),
        speed.View(),
    };
    ExpectMetaLines(captured.out.View(), Span<const StringView>(lines));
    ExpectMetaEnd(captured, "text-accept: 3 accepted, 0 refused\n");

    CapturedOutput again;
    CHECK(RunMetaAccept(Span<const StringView>(args), again) == TextAcceptCommandSuccess);
    ExpectMetaOut(again, "text-accept ko: nothing to accept\n");
}

// --key가 코드 문구 키도 메타데이터 키(소문자 표준형, 0 아님)도 아니면 사용법 오류다(대문자, 0,
// 중괄호 형식).
TEST(TextMetaTools_AcceptKeyUsage) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    const StringView keys[] = {
        "--key=10000000-0000-4000-8000-00000000000A",
        "--key=00000000-0000-0000-0000-000000000000",
        "--key={10000000-0000-4000-8000-000000000001}",
    };
    for (const StringView key : keys) {
        const StringView args[MetaUsageArgsCapacity] = {root.View(), "--culture=ko", key};
        CapturedOutput captured;
        CHECK(RunMetaAccept(Span<const StringView>(args), captured) == TextAcceptCommandUsage);
        CHECK(captured.err.View().Contains("--key is not a text key or a metadata text id",
                                           StringComparison::CaseSensitive));
    }
}

// text-export는 Meta 원문을 내보내지 않는다(LZ5a2c2까지).
TEST(TextMetaTools_ExportSkipsMetadata) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeMetaRepository(scratch, root);
    const String out = RootArgument(scratch, "--out=", "ko.po");
    const StringView args[] = {root.View(), "--culture=ko", out.View(), ExportDate};
    CapturedOutput captured;
    CHECK(RunExport(Span<const StringView>(args), captured) == TextExportCommandSuccess);
    CHECK(captured.out.View().Contains("text-export ko: 3 texts to ",
                                       StringComparison::CaseSensitive));
    const String po = scratch.Read("ko.po");
    CHECK(po.View().Contains("Hello {Name}", StringComparison::CaseSensitive));
    CHECK(!po.View().Contains(LightKey, StringComparison::CaseSensitive));
    CHECK(!po.View().Contains("Light brightness", StringComparison::CaseSensitive));
    CHECK(!po.View().Contains("Radius", StringComparison::CaseSensitive));

    // 내보내기 기록에도 Meta 키가 없다.
    const String id = ExportedId(captured);
    const String record = scratch.Read(RecordPath(id.View()).View());
    CHECK(record.View().Contains("Alpha.Hello", StringComparison::CaseSensitive));
    CHECK(!record.View().Contains(LightKey, StringComparison::CaseSensitive));
    CHECK(!record.View().Contains(RadiusKey, StringComparison::CaseSensitive));
}

} // namespace text_metadata_tool_tests_file
