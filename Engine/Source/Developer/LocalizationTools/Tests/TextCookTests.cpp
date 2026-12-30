#include "TextCheckTestSupport.h"

#include <Localization/CatalogBinary.h>
#include <Localization/CodeTextId.h>
#include <Localization/CodeTextRegistry.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <LocalizationTools/TextCook.h>
#include <LocalizationTools/TextCookCommandlet.h>
#include <TextCatalog/CatalogFiles.h>
#include <TextCatalog/TextService.h>

// 쿠킹(Docs/Design/Localization 7.6절 "LZ5b2a 구현 규칙", 10.3절 "쿠킹(LZ5b2a)"): 읽기 범위(Meta
// 빼기·domain 고르기·낡은 번역 빼기), CookTextCatalogs(원문·언어 catalog, 결정성, 지난 파일 지우기,
// 오류면 쓰지 않음, 인자 오류), text-cook 명령.
using namespace rocks;

namespace text_cook_tests_file {

using namespace rocks::texttooltest;
using namespace rocks::textchecktest;

namespace {

// 시험 저장소의 Localization 폴더와 쿠킹 출력 폴더(저장소 기준)다.
constexpr StringView CookLocalization = "Engine/Content/Localization";
constexpr StringView CookOutput = "Cooked/Localization";

// 쿠킹한 파일을 통째 읽는 상한이다(시험 파일은 작다).
constexpr uint64 CookReadMaxBytes = 1u << 20;

// 시험이 등록부를 채우면 끝에 비운다(다른 시험이 빈 등록부를 본다).
struct CookRegistryScope {
    ~CookRegistryScope() noexcept {
        ClearCodeTextRegistry();
    }
};

// Alpha(Hello·Bye)·Ui(Common.Ok) 저장소를 text-sync로 맞추고 ko 번역을 쓴다: Hello는 확정·지금
// 원문, Bye는 확정했지만 낡음(Old bye에서 번역), Common.Ok는 확정 전(Warning 뒤 뺀다).
void MakeCookRepository(const CommandScratch& scratch, const String& root) {
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Old bye");
    WriteKorean(scratch, "Alpha", alpha.View());
    WriteKorean(scratch, "Ui", "    \"Common.Ok\": { text: \"확인\", translatedFrom: \"OK\" },\n");
}

// 엔진 언어 파일 하나를 쓴다(culture 폴더, domain 파일).
void WriteCultureFile(const CommandScratch& scratch, StringView culture, StringView domain,
                      StringView entries) {
    StringBuilder<256> path(TextAllocator());
    path.Append(CookLocalization)
        .Append("/")
        .Append(culture)
        .Append("/")
        .Append(domain)
        .Append(".json5");
    StringBuilder<1024> file(TextAllocator());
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

// 코드 문구(key, source)를 문맥으로 풀어 보이는 문자열이다.
String CookShown(const TextContextSnapshot& context, StringView key, StringView source) {
    auto text = Text::Localized(CodeKeyTextId(key), CodeTextSourceRevision(source), source);
    if (!text) {
        platform::Fatal("The test text could not be created");
    }

    auto shown = ResolveText(text.Value(), context);
    if (!shown) {
        platform::Fatal("The test text could not be resolved");
    }

    return Move(shown.Value().value);
}

// 진단 중 무게가 severity이고 메시지가 prefix로 시작하는 것의 수다.
usize CookDiagnosticsStartingWith(const TextCookResult& result, TextCatalogSeverity severity,
                                  StringView prefix) noexcept {
    usize count = 0;
    for (const TextCatalogDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.severity == severity &&
            diagnostic.message.View().StartsWith(prefix, StringComparison::CaseSensitive)) {
            ++count;
        }
    }

    return count;
}

// 쿠킹 입력(저장소의 엔진 Localization 폴더 하나)이다.
struct CookInput {
    explicit CookInput(const CommandScratch& scratch) noexcept
        : localization(scratch.Path(CookLocalization)), output(scratch.Path(CookOutput)) {
        roots[0] = localization.View();
        auto ko = CultureTag::Parse("ko");
        if (!ko) {
            platform::Fatal("The test culture could not be parsed");
        }

        cultures[0] = Move(ko.Value());
        desc.roots = Span<const StringView>(roots);
        desc.cultures = Span<const CultureTag>(cultures);
        desc.outputFolder = output.View();
    }

    String localization;
    String output;
    StringView roots[1];
    CultureTag cultures[1];
    TextCookDesc desc;
};

// 쿠킹 출력 폴더의 파일 byte다(없으면 빈 배열).
Array<uint8> CookedFile(const CommandScratch& scratch, StringView name) {
    StringBuilder<256> relative(TextAllocator());
    relative.Append(CookOutput).Append("/").Append(name);
    Array<uint8> bytes(TextAllocator());
    bool existed = false;
    CHECK(ReadWholeFile(platform::PhysicalFileSystem(), scratch.Path(relative.View()).View(),
                        CookReadMaxBytes, bytes, existed));
    return bytes;
}

bool SameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 쿠킹한 catalog의 항목 수다(읽을 수 없으면 Fatal 대신 CHECK 실패 뒤 0).
usize CookedEntries(const Array<uint8>& bytes) {
    auto read = CatalogSnapshot::FromBinary(bytes.View(), 1);
    CHECK(read);
    return read ? read.Value().EntryCount() : 0;
}

// text-cook을 부르고 종료 코드를 돌려준다.
int32 RunCook(Span<const StringView> args, CapturedOutput& captured) {
    CommandletOutput output{&CapturedOutput::Write, &captured};
    auto ran = RunTextCookCommand(nullptr, args, output);
    CHECK(ran);
    return ran ? ran.Value() : -1;
}

} // namespace

// 원문·언어 catalog를 쓰고, 쿠킹 방식 TextService가 그 폴더를 읽는다. 낡은 번역·확정 전 항목은
// 없고, 두 번 쿠킹하면 같은 byte다.
TEST(TextCook_WritesCatalogsTheServiceReads) {
    CookRegistryScope registry;
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCookRepository(scratch, root);
    CookInput input(scratch);
    TextCookResult result;
    REQUIRE(CookTextCatalogs(input.desc, result));
    CHECK(result.errorCount == 0);
    REQUIRE(result.diagnostics.Size() == 1);
    CHECK(result.diagnostics[0].severity == TextCatalogSeverity::Warning);
    REQUIRE(result.written.Size() == 2);
    CHECK(result.written[0].View().EndsWith("/en.textcat", StringComparison::CaseSensitive));
    CHECK(result.written[1].View().EndsWith("/ko.textcat", StringComparison::CaseSensitive));
    CHECK(result.removed.IsEmpty());

    // ko에는 지금 원문의 확정 번역(Hello)만 있다.
    const Array<uint8> korean = CookedFile(scratch, "ko.textcat");
    CHECK(CookedEntries(korean) == 1);

    // 원문 catalog는 코드 문구 셋의 키 표다.
    const Array<uint8> source = CookedFile(scratch, "en.textcat");
    CHECK(CookedEntries(source) == 3);
    REQUIRE(SetCodeTextRegistryFromCatalog(source.View(), "en"));
    CHECK(CodeTextRegistrySize() == 3);

    TextServiceDesc serviceDesc;
    serviceDesc.cookedFolder = input.output.View();
    auto service = TextService::Create(serviceDesc);
    REQUIRE(service);
    REQUIRE(service.Value()->SetCulture("ko"));
    CHECK(service.Value()->Acquire().Chain().Size() == 1);

    // 같은 입력은 같은 byte다.
    TextCookResult again;
    REQUIRE(CookTextCatalogs(input.desc, again));
    CHECK(SameBytes(CookedFile(scratch, "ko.textcat"), korean));
    CHECK(SameBytes(CookedFile(scratch, "en.textcat"), source));
}

// fr·fr-CA를 쿠킹하면 쿠킹 방식 TextService의 fr-CA 사슬이 fr-CA → fr이고, fr-CA에 없는 문구는
// fr 번역을, 둘 다 없는 문구는 원문을 보인다.
TEST(TextCook_ChainShowsCookedTranslations) {
    CookRegistryScope registry;
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCookRepository(scratch, root);
    StringBuilder<1024> french(TextAllocator());
    AppendAccepted(french, "Alpha.Bye", "Au revoir", "Bye");
    WriteCultureFile(scratch, "fr", "Alpha", french.View());
    StringBuilder<1024> frenchUi(TextAllocator());
    AppendAccepted(frenchUi, "Common.Ok", "Bien", "OK");
    WriteCultureFile(scratch, "fr", "Ui", frenchUi.View());
    StringBuilder<1024> canadian(TextAllocator());
    AppendAccepted(canadian, "Common.Ok", "Correct", "OK");
    WriteCultureFile(scratch, "fr-CA", "Ui", canadian.View());

    CookInput input(scratch);
    auto fr = CultureTag::Parse("fr");
    auto frCa = CultureTag::Parse("fr-CA");
    REQUIRE(fr && frCa);
    const CultureTag cultures[] = {Move(frCa.Value()), Move(fr.Value())};
    input.desc.cultures = Span<const CultureTag>(cultures);
    TextCookResult result;
    REQUIRE(CookTextCatalogs(input.desc, result));
    CHECK(result.errorCount == 0);
    REQUIRE(result.written.Size() == 3);
    CHECK(result.written[1].View().EndsWith("/fr.textcat", StringComparison::CaseSensitive));
    CHECK(result.written[2].View().EndsWith("/fr-CA.textcat", StringComparison::CaseSensitive));
    CHECK(CookedEntries(CookedFile(scratch, "fr.textcat")) == 2);
    CHECK(CookedEntries(CookedFile(scratch, "fr-CA.textcat")) == 1);
    REQUIRE(SetCodeTextRegistryFromCatalog(CookedFile(scratch, "en.textcat").View(), "en"));

    TextServiceDesc serviceDesc;
    serviceDesc.cookedFolder = input.output.View();
    auto service = TextService::Create(serviceDesc);
    REQUIRE(service);
    REQUIRE(service.Value()->SetCulture("fr-CA"));
    const TextContextSnapshot context = service.Value()->Acquire();
    CHECK(context.Chain().Size() == 2);
    CHECK(CookShown(context, "Common.Ok", "OK").View() == "Correct");
    CHECK(CookShown(context, "Alpha.Bye", "Bye").View() == "Au revoir");
    CHECK(CookShown(context, "Missing.Key", "Missing").View() == "Missing");
}

// 지난 쿠킹의 다른 `.textcat`은 지우고, 다른 확장자·하위 폴더는 그대로다. 번역 없는 언어도 빈
// catalog를 쓴다. 출력 폴더가 구분자로 끝나도 같은 경로를 만든다.
TEST(TextCook_RemovesStaleCatalogs) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCookRepository(scratch, root);
    scratch.Write("Cooked/Localization/de.textcat", "old");
    scratch.Write("Cooked/Localization/notes.txt", "keep");
    scratch.Write("Cooked/Localization/Sub/x.textcat", "keep");
    CookInput input(scratch);
    auto fr = CultureTag::Parse("fr");
    REQUIRE(fr);
    const CultureTag cultures[] = {Move(fr.Value()), input.cultures[0]};
    input.desc.cultures = Span<const CultureTag>(cultures);
    String separated(TextAllocator());
    REQUIRE(separated.TryAssign(input.output.View()));
    REQUIRE(separated.TryAppend("/"));
    input.desc.outputFolder = separated.View();
    TextCookResult result;
    REQUIRE(CookTextCatalogs(input.desc, result));
    CHECK(result.errorCount == 0);
    // 언어는 태그 byte 순으로 쓴다(입력 순서와 상관없이).
    REQUIRE(result.written.Size() == 3);
    CHECK(result.written[1].View().EndsWith("/fr.textcat", StringComparison::CaseSensitive));
    CHECK(result.written[2].View().EndsWith("/ko.textcat", StringComparison::CaseSensitive));
    CHECK(!result.written[2].View().Contains("//", StringComparison::CaseSensitive));
    REQUIRE(result.removed.Size() == 1);
    CHECK(result.removed[0].View().EndsWith("/de.textcat", StringComparison::CaseSensitive));
    CHECK(!result.removed[0].View().Contains("//", StringComparison::CaseSensitive));
    CHECK(CookedEntries(CookedFile(scratch, "fr.textcat")) == 0);
    CHECK(scratch.Read("Cooked/Localization/de.textcat").View() == "<missing>");
    CHECK(scratch.Read("Cooked/Localization/notes.txt").View() == "keep");
    CHECK(scratch.Read("Cooked/Localization/Sub/x.textcat").View() == "keep");
}

// 오류 진단이 하나라도 있으면 아무 파일도 바꾸지 않는다(이전 파일 그대로). 항목 검사 오류(원문에
// 없는 인자)와 원문에 없는 키 오류를 따로 본다.
TEST(TextCook_ErrorsWriteNothing) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCookRepository(scratch, root);
    CookInput input(scratch);
    TextCookResult first;
    REQUIRE(CookTextCatalogs(input.desc, first));
    REQUIRE(first.errorCount == 0);
    const Array<uint8> before = CookedFile(scratch, "ko.textcat");
    scratch.Write("Cooked/Localization/de.textcat", "old");

    StringBuilder<1024> checked(TextAllocator());
    AppendAccepted(checked, "Alpha.Hello", "안녕 {Nom}", "Hello {Name}");
    WriteKorean(scratch, "Alpha", checked.View());
    TextCookResult itemError;
    REQUIRE(CookTextCatalogs(input.desc, itemError));
    CHECK(itemError.errorCount == 1);
    CHECK(CookDiagnosticsStartingWith(itemError, TextCatalogSeverity::Error,
                                      "text 'Alpha.Hello' uses argument 'Nom'") == 1);
    CHECK(itemError.written.IsEmpty());
    CHECK(itemError.removed.IsEmpty());
    CHECK(SameBytes(CookedFile(scratch, "ko.textcat"), before));
    CHECK(scratch.Read("Cooked/Localization/de.textcat").View() == "old");

    StringBuilder<1024> unknown(TextAllocator());
    AppendAccepted(unknown, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    AppendAccepted(unknown, "Gone.Key", "사라짐", "Gone");
    WriteKorean(scratch, "Alpha", unknown.View());
    TextCookResult keyError;
    REQUIRE(CookTextCatalogs(input.desc, keyError));
    CHECK(keyError.errorCount == 1);
    CHECK(CookDiagnosticsStartingWith(keyError, TextCatalogSeverity::Error,
                                      "text 'Gone.Key' is not in the source language files") == 1);
    CHECK(keyError.written.IsEmpty());
    CHECK(keyError.removed.IsEmpty());
    CHECK(SameBytes(CookedFile(scratch, "ko.textcat"), before));
    CHECK(scratch.Read("Cooked/Localization/de.textcat").View() == "old");
}

// domains로 고른 파일만 넣고, 인자 오류는 InvalidArgument다.
TEST(TextCook_DomainsAndArguments) {
    CookRegistryScope registry;
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCookRepository(scratch, root);
    CookInput input(scratch);
    const StringView alphaOnly[] = {"Alpha"};
    input.desc.domains = Span<const StringView>(alphaOnly);
    TextCookResult result;
    REQUIRE(CookTextCatalogs(input.desc, result));
    CHECK(result.errorCount == 0);
    // Ui의 확정 전 Warning도 범위 밖이다.
    CHECK(result.diagnostics.IsEmpty());
    REQUIRE(SetCodeTextRegistryFromCatalog(CookedFile(scratch, "en.textcat").View(), "en"));
    CHECK(CodeTextRegistrySize() == 2);

    const StringView unsorted[] = {"Ui", "Alpha"};
    input.desc.domains = Span<const StringView>(unsorted);
    CHECK(CookTextCatalogs(input.desc, result).Error() == ErrorCode::InvalidArgument);
    const StringView hidden[] = {".Alpha"};
    input.desc.domains = Span<const StringView>(hidden);
    CHECK(CookTextCatalogs(input.desc, result).Error() == ErrorCode::InvalidArgument);
    input.desc.domains = {};

    auto en = CultureTag::Parse("en");
    auto pseudo = CultureTag::Parse("en-XA");
    REQUIRE(en && pseudo);
    const CultureTag source[] = {en.Value()};
    input.desc.cultures = Span<const CultureTag>(source);
    CHECK(CookTextCatalogs(input.desc, result).Error() == ErrorCode::InvalidArgument);
    const CultureTag pseudoOnly[] = {pseudo.Value()};
    input.desc.cultures = Span<const CultureTag>(pseudoOnly);
    CHECK(CookTextCatalogs(input.desc, result).Error() == ErrorCode::InvalidArgument);
    const CultureTag twice[] = {input.cultures[0], input.cultures[0]};
    input.desc.cultures = Span<const CultureTag>(twice);
    CHECK(CookTextCatalogs(input.desc, result).Error() == ErrorCode::InvalidArgument);
    input.desc.cultures = Span<const CultureTag>(input.cultures);
    input.desc.outputFolder = StringView();
    CHECK(CookTextCatalogs(input.desc, result).Error() == ErrorCode::InvalidArgument);
    input.desc.outputFolder = input.output.View();
    input.desc.roots = {};
    CHECK(CookTextCatalogs(input.desc, result).Error() == ErrorCode::InvalidArgument);
    const StringView emptyRoot[] = {""};
    input.desc.roots = Span<const StringView>(emptyRoot);
    CHECK(CookTextCatalogs(input.desc, result).Error() == ErrorCode::InvalidArgument);
}

// 도구 모듈의 문구는 기본 쿠킹에 없고(en·ko 모두, 번역이 게임 domain 파일에 있어도 — 항목 검사
// 오류·확정 전 Warning도 없음) --tool-texts면 있다. 원문에 없는 키는 여전히 오류다.
TEST(TextCook_LeavesOutToolTexts) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    scratch.Write("Engine/Source/Editor/Panel/Panel.Build.cs", "// rules\n");
    scratch.Write("Engine/Source/Editor/Panel/Panel.cpp",
                  "auto a = Loc(\"Panel.Title\", \"Panel {Name}\");\n"
                  "auto b = Loc(\"Panel.Open\", \"Open\");\n"
                  "auto c = Loc(\"Common.Ok\", \"OK\");\n");
    MakeCookRepository(scratch, root);
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    AppendAccepted(alpha, "Panel.Open", "열기", "Open");
    alpha.Append("    \"Panel.Title\": { text: \"패널\", translatedFrom: \"Panel {Name}\" },\n");
    CHECK(alpha.Status());
    WriteKorean(scratch, "Alpha", alpha.View());
    scratch.Write("Engine/Content/Localization/ko/Panel.json5",
                  "{format: 1, culture: 'ko', domain: 'Panel', texts: {}}");
    StringBuilder<1024> ui(TextAllocator());
    AppendAccepted(ui, "Common.Ok", "확인", "OK");
    WriteKorean(scratch, "Ui", ui.View());

    CookInput input(scratch);
    TextCookResult game;
    REQUIRE(CookTextCatalogs(input.desc, game));
    CHECK(game.errorCount == 0);
    CHECK(game.diagnostics.IsEmpty());
    CHECK(CookedEntries(CookedFile(scratch, "en.textcat")) == 3);
    CHECK(CookedEntries(CookedFile(scratch, "ko.textcat")) == 2);

    // Panel.Title은 확정 전이라 Warning 뒤 빠진다.
    input.desc.toolTexts = true;
    TextCookResult tools;
    REQUIRE(CookTextCatalogs(input.desc, tools));
    CHECK(tools.errorCount == 0);
    CHECK(tools.diagnostics.Size() == 1);
    CHECK(CookedEntries(CookedFile(scratch, "en.textcat")) == 5);
    CHECK(CookedEntries(CookedFile(scratch, "ko.textcat")) == 3);

    const String out = RootArgument(scratch, "--out=", CookOutput);
    const StringView gameArgs[] = {root.View(), out.View()};
    CapturedOutput gameCook;
    CHECK(RunCook(Span<const StringView>(gameArgs), gameCook) == TextCookCommandSuccess);
    CHECK(CookedEntries(CookedFile(scratch, "ko.textcat")) == 2);
    const StringView toolArgs[] = {root.View(), out.View(), "--tool-texts"};
    CapturedOutput toolCook;
    CHECK(RunCook(Span<const StringView>(toolArgs), toolCook) == TextCookCommandSuccess);
    CHECK(CookedEntries(CookedFile(scratch, "ko.textcat")) == 3);
    const StringView twice[] = {root.View(), out.View(), "--tool-texts", "--tool-texts"};
    CapturedOutput usage;
    CHECK(RunCook(Span<const StringView>(twice), usage) == TextCookCommandUsage);

    AppendAccepted(ui, "Gone.Key", "사라짐", "Gone");
    WriteKorean(scratch, "Ui", ui.View());
    input.desc.toolTexts = false;
    TextCookResult unknown;
    REQUIRE(CookTextCatalogs(input.desc, unknown));
    CHECK(unknown.errorCount == 1);

    // 도구 문구의 확정 번역에 항목 검사 오류(원문에 없는 인자)가 있어도 게임 쿠킹은 보지 않는다.
    ui.Clear();
    AppendAccepted(ui, "Common.Ok", "확인", "OK");
    WriteKorean(scratch, "Ui", ui.View());
    alpha.Clear();
    AppendAccepted(alpha, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    AppendAccepted(alpha, "Panel.Title", "패널 {Nom}", "Panel {Name}");
    WriteKorean(scratch, "Alpha", alpha.View());
    TextCookResult skipped;
    REQUIRE(CookTextCatalogs(input.desc, skipped));
    CHECK(skipped.errorCount == 0);
    CHECK(skipped.diagnostics.IsEmpty());
    input.desc.toolTexts = true;
    TextCookResult checked;
    REQUIRE(CookTextCatalogs(input.desc, checked));
    CHECK(checked.errorCount == 1);
}

// 파일 머리 use: 틀린 값과 언어 파일의 use는 파일 거부다. 두 원문 파일이 같은 키를 다른 쓰임으로
// 가지면 게임 문구다(읽는 순서와 상관없이).
TEST(TextCook_ToolUseHeader) {
    CommandScratch scratch;
    scratch.Write("One/en/Edit.json5",
                  "{format: 1, culture: 'en', domain: 'Edit', use: 'tools', texts: {"
                  "'Common.Ok': {source: 'OK'}, 'Edit.X': {source: 'X'}}}");
    scratch.Write("Two/en/Play.json5", "{format: 1, culture: 'en', domain: 'Play', texts: {"
                                       "'Common.Ok': {source: 'OK'}}}");
    const String one = scratch.Path("One");
    const String two = scratch.Path("Two");
    TextCatalogReadScope scope;
    scope.toolTexts = false;
    const StringView toolFirst[] = {one.View(), two.View()};
    const StringView gameFirst[] = {two.View(), one.View()};
    const Span<const StringView> orders[] = {Span<const StringView>(toolFirst),
                                             Span<const StringView>(gameFirst)};
    for (const Span<const StringView> roots : orders) {
        auto read = ReadSourceTexts(platform::PhysicalFileSystem(), roots, nullptr, scope);
        REQUIRE(read);
        CHECK(read.Value().errorCount == 0);
        REQUIRE(read.Value().texts.Size() == 1);
        CHECK(read.Value().texts[0].key == StringView("Common.Ok"));
        auto all = ReadSourceTexts(platform::PhysicalFileSystem(), roots);
        REQUIRE(all);
        CHECK(all.Value().texts.Size() == 2);
    }

    scratch.Write("One/en/Edit.json5",
                  "{format: 1, culture: 'en', domain: 'Edit', use: 'game', texts: {}}");
    const StringView onlyOne[] = {one.View()};
    auto badValue =
        ReadSourceTexts(platform::PhysicalFileSystem(), Span<const StringView>(onlyOne));
    REQUIRE(badValue);
    REQUIRE(badValue.Value().errorCount == 1);
    CHECK(badValue.Value().diagnostics[0].fileRejected);
    CHECK(badValue.Value().diagnostics[0].message.View() == "'use' must be 'tools'");

    scratch.Write("Two/ko/Play.json5",
                  "{format: 1, culture: 'ko', domain: 'Play', use: 'tools', texts: {}}");
    auto ko = CultureTag::Parse("ko");
    REQUIRE(ko);
    const StringView onlyTwo[] = {two.View()};
    auto language =
        ReadCultureCatalog(platform::PhysicalFileSystem(), Span<const StringView>(onlyTwo),
                           ko.Value(), TextCatalogReadMode::Accepted);
    REQUIRE(language);
    REQUIRE(language.Value().errorCount == 1);
    CHECK(language.Value().diagnostics[0].fileRejected);
    CHECK(language.Value().diagnostics[0].message.View() == "unknown file field 'use'");
}

// 읽기 범위: Meta 빼기, 범위 밖 깨진 파일은 진단 없음, 낡은 번역 빼기(Preview는 그대로).
TEST(TextCook_ReadScope) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCookRepository(scratch, root);
    scratch.Write("Engine/Content/Localization/en/Meta/Broken.json5", "{ broken");
    scratch.Write("Engine/Content/Localization/ko/Broken.json5", "{ broken");
    const String localization = scratch.Path(CookLocalization);
    const StringView roots[] = {localization.View()};
    auto ko = CultureTag::Parse("ko");
    REQUIRE(ko);

    auto everything =
        ReadCultureCatalog(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                           ko.Value(), TextCatalogReadMode::Accepted);
    REQUIRE(everything);
    CHECK(everything.Value().errorCount == 2);
    // 기본 범위는 낡은 확정 번역(Bye)도 넣는다(Hello·Bye).
    CHECK(everything.Value().catalog.EntryCount() == 2);

    TextCatalogReadScope scope;
    scope.metadata = false;
    auto noMeta = ReadCultureCatalog(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                                     ko.Value(), TextCatalogReadMode::Accepted, nullptr, scope);
    REQUIRE(noMeta);
    CHECK(noMeta.Value().errorCount == 1);

    const StringView domains[] = {"Alpha", "Ui"};
    scope.domains = Span<const StringView>(domains);
    scope.currentOnly = true;
    auto scoped = ReadCultureCatalog(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                                     ko.Value(), TextCatalogReadMode::Accepted, nullptr, scope);
    REQUIRE(scoped);
    CHECK(scoped.Value().errorCount == 0);
    CHECK(scoped.Value().catalog.EntryCount() == 1);

    // Preview는 확정 전 항목(Common.Ok)을 지금 원문으로 넣는다(낡은 확정 번역 Bye는 currentOnly로
    // 빠진다).
    auto preview = ReadCultureCatalog(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                                      ko.Value(), TextCatalogReadMode::Preview, nullptr, scope);
    REQUIRE(preview);
    CHECK(preview.Value().catalog.EntryCount() == 2);

    auto sources = ReadSourceTexts(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                                   nullptr, scope);
    REQUIRE(sources);
    CHECK(sources.Value().texts.Size() == 3);
    const StringView unsorted[] = {"Ui", "Alpha"};
    scope.domains = Span<const StringView>(unsorted);
    CHECK(ReadSourceTexts(platform::PhysicalFileSystem(), Span<const StringView>(roots), nullptr,
                          scope)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(ReadCultureCatalog(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                             ko.Value(), TextCatalogReadMode::Accepted, nullptr, scope)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(IsValidTextCatalogDomain("Ui-Core.v2"));
    CHECK(!IsValidTextCatalogDomain("Ui Core"));
    CHECK(!IsValidTextCatalogDomain(""));
}

// text-cook: 사용법 오류 2, 성공 0과 끝줄, 오류 있음 1.
TEST(TextCook_Command) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCookRepository(scratch, root);
    const String out = RootArgument(scratch, "--out=", CookOutput);
    {
        const StringView args[] = {root.View()};
        CapturedOutput captured;
        CHECK(RunCook(Span<const StringView>(args), captured) == TextCookCommandUsage);
    }

    {
        const StringView args[] = {root.View(), out.View(), "--domains=Alpha,Alpha"};
        CapturedOutput captured;
        CHECK(RunCook(Span<const StringView>(args), captured) == TextCookCommandUsage);
    }

    {
        const StringView args[] = {root.View(), out.View(), "--cultures=en"};
        CapturedOutput captured;
        CHECK(RunCook(Span<const StringView>(args), captured) == TextCookCommandUsage);
    }

    {
        const StringView args[] = {root.View(), out.View(), "--domains=Ui,Alpha"};
        CapturedOutput captured;
        CHECK(RunCook(Span<const StringView>(args), captured) == TextCookCommandSuccess);
        CHECK(captured.err.View().EndsWith("text-cook: 0 errors, 1 warnings, 2 files written\n",
                                           StringComparison::CaseSensitive));
        CHECK(captured.out.View().Contains("wrote ", StringComparison::CaseSensitive));
    }

    AppendLine(scratch, "Engine/Content/Localization/ko/Alpha.json5", "broken");
    {
        const StringView args[] = {root.View(), out.View()};
        CapturedOutput captured;
        CHECK(RunCook(Span<const StringView>(args), captured) == TextCookCommandFailed);
        CHECK(captured.err.View().Contains("0 files written", StringComparison::CaseSensitive));
    }
}

} // namespace text_cook_tests_file
