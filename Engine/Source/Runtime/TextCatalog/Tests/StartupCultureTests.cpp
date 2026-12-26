#include "TextServiceTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/ModuleLoader.h>
#include <TextCatalog/StartupCulture.h>
#include <string.h>

using namespace rocks;
namespace startup_culture_tests_file {

using namespace rocks::textcatalogtest;
using rocks::test::config::ConfigFixture;
using rocks::test::config::DevelopmentRules;

// 처음 언어 고르기 시험이다(Docs/Design/Localization 8.2절, LZ3d2).

constexpr const char* NotAvailableTemplate =
    "The culture '{Culture}' from the {Source} is not available ({Error}); trying the next choice";
constexpr const char* NotTagTemplate =
    "The culture '{Culture}' from the {Source} is not a culture tag ({Error}); trying the next "
    "choice";
constexpr const char* NotLoadedTemplate =
    "The culture '{Culture}' from the {Source} could not be loaded ({Error})";
constexpr const char* CommandLineTemplate =
    "The culture '{Culture}' given with {Prefix} could not be used ({Error})";
constexpr const char* ChosenTemplate = "Culture '{Culture}' was chosen from the {Source}";
constexpr const char* EmptyArgumentTemplate = "{Prefix} has no culture tag";
constexpr const char* FormatSettingTemplate =
    "The format culture '{Culture}' from the setting cannot be used ({Error}); trying the next "
    "choice";
constexpr const char* FormatOsTemplate =
    "The OS format culture '{Culture}' cannot be used ({Error}); numbers and dates follow the text "
    "culture";
constexpr const char* FormatUntranslatedTemplate =
    "The OS format culture '{Culture}' has no translation; numbers and dates follow the text "
    "culture";
constexpr const char* FormatChosenTemplate = "Numbers and dates use the culture '{Culture}'";
constexpr const char* TwiceTemplate = "{Prefix} is given more than once";

// Engine 루트에 원문과 ko 번역이 있는 시험 폴더와 서비스다.
struct StartupFixture {
    StartupFixture() noexcept : engine(CatalogRootPath(folder, "Engine")) {
        ready = folder.created && WriteKorean(folder);
        roots[0] = engine.View();
        service = MakeService(Span<const StringView>(roots));
    }

    Result<StartupCultureSource> Apply(Span<const StringView> arguments, StringView setting,
                                       Span<const StringView> os) noexcept {
        StartupCultureRequest request;
        request.arguments = arguments;
        request.setting = setting;
        request.osLanguages = os;
        return ApplyStartupCulture(*service, request);
    }

    CatalogScratchDirectory folder;
    String engine;
    StringView roots[1];
    UniquePtr<TextService> service;
    bool ready = false;
};

TEST(StartupCulture_FindsArgument) {
    StringView value = "stale";
    const StringView none[] = {"--engine", "--culture", "--Culture=ko", "-culture=ko"};
    auto found = FindCultureArgument(Span<const StringView>(none), value);
    REQUIRE(found);
    CHECK(!found.Value());
    CHECK(value.IsEmpty());

    const StringView one[] = {"--engine", "--culture=ko-KR", "--window"};
    found = FindCultureArgument(Span<const StringView>(one), value);
    REQUIRE(found);
    CHECK(found.Value());
    CHECK(value == "ko-KR");

    const StringView empty[] = {"--culture="};
    found = FindCultureArgument(Span<const StringView>(empty), value);
    REQUIRE(found);
    CHECK(found.Value());
    CHECK(value.IsEmpty());

    const StringView twice[] = {"--culture=ko", "--culture=ja"};
    CHECK(FindCultureArgument(Span<const StringView>(twice), value).Error() ==
          ErrorCode::InvalidArgument);
}

// 명령줄이 이긴다. 명령줄 값을 쓸 수 없으면(폴더 없음·빈 값·틀린 태그·두 번) 다음으로 가지 않고
// Error와 그 오류다.
TEST(StartupCulture_CommandLineWinsAndFailsLoudly) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    StartupFixture fixture;
    REQUIRE(fixture.ready);
    const StringView os[] = {"ja", "en-US"};

    const StringView missing[] = {"--culture=fr"};
    CHECK(
        fixture.Apply(Span<const StringView>(missing), "ko", Span<const StringView>(os)).Error() ==
        ErrorCode::NotFound);
    CHECK(fixture.service->Culture() == "en");
    CHECK(logs.Count(LogLevel::Error, CommandLineTemplate) == 1);

    const StringView empty[] = {"--culture="};
    CHECK(fixture.Apply(Span<const StringView>(empty), "ko", Span<const StringView>(os)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, EmptyArgumentTemplate) == 1);
    const StringView bad[] = {"--culture=ko-"};
    CHECK(fixture.Apply(Span<const StringView>(bad), "ko", Span<const StringView>(os)).Error() ==
          ErrorCode::InvalidArgument);
    const StringView twice[] = {"--culture=ko", "--culture=ko"};
    CHECK(fixture.Apply(Span<const StringView>(twice), "ko", Span<const StringView>(os)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, TwiceTemplate) == 1);
    CHECK(fixture.service->Culture() == "en");

    const StringView given[] = {"--culture=ko"};
    auto chosen = fixture.Apply(Span<const StringView>(given), "fr", Span<const StringView>(os));
    REQUIRE(chosen);
    CHECK(chosen.Value() == StartupCultureSource::CommandLine);
    CHECK(fixture.service->Culture() == "ko");
    CHECK(logs.Count(LogLevel::Info, ChosenTemplate) == 1);
}

// 설정이 OS보다 먼저다. 설정의 쓸 수 없는 언어·틀린 태그는 Warning 뒤 OS로 간다.
TEST(StartupCulture_SettingThenOs) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    StartupFixture fixture;
    REQUIRE(fixture.ready);
    const StringView os[] = {"ko-KR"};

    auto chosen = fixture.Apply({}, "KO", Span<const StringView>(os));
    REQUIRE(chosen);
    CHECK(chosen.Value() == StartupCultureSource::Setting);
    CHECK(fixture.service->Culture() == "ko");

    chosen = fixture.Apply({}, "fr", Span<const StringView>(os));
    REQUIRE(chosen);
    CHECK(chosen.Value() == StartupCultureSource::Os);
    CHECK(fixture.service->Culture() == "ko-KR");
    CHECK(logs.Count(LogLevel::Warning, NotAvailableTemplate) == 1);

    chosen = fixture.Apply({}, "ko!", Span<const StringView>(os));
    REQUIRE(chosen);
    CHECK(chosen.Value() == StartupCultureSource::Os);
    CHECK(logs.Count(LogLevel::Warning, NotTagTemplate) == 1);

    // 표에 없는 언어와 확장형이 너무 긴 태그(Parse는 받는다)도 언어 값의 문제라 Warning 뒤
    // 다음이다.
    chosen = fixture.Apply({}, "xx", Span<const StringView>(os));
    REQUIRE(chosen);
    CHECK(chosen.Value() == StartupCultureSource::Os);
    // 62 byte라 읽히지만 확장형(ko-Kore-KR-…)은 70 byte다.
    const StringView longTag = "ko-variant1-variant2-variant3-variant4-variant5-variant6-abcde";
    REQUIRE(CultureTag::Parse(longTag));
    REQUIRE(ExpandCultureTag(CultureTag::Parse(longTag).Value()).Error() ==
            ErrorCode::CapacityExceeded);
    chosen = fixture.Apply({}, longTag, Span<const StringView>(os));
    REQUIRE(chosen);
    CHECK(chosen.Value() == StartupCultureSource::Os);
    CHECK(logs.Count(LogLevel::Warning, NotAvailableTemplate) == 3);
}

// pseudo 언어(8.5절 — LZ3g)는 CLDR 표에 없어도 명령줄·설정에서 고를 수 있다. 출시 빌드는 쓸 수
// 없는 언어다: 명령줄이면 Error와 Unsupported, 설정이면 Warning 뒤 다음이다.
TEST(StartupCulture_PseudoIsChosenOutsideRelease) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    StartupFixture fixture;
    REQUIRE(fixture.ready);
    const StringView os[] = {"ko"};
    const StringView given[] = {"--culture=pseudo"};

    if (IsReleaseBuild) {
        CHECK(
            fixture.Apply(Span<const StringView>(given), "", Span<const StringView>(os)).Error() ==
            ErrorCode::Unsupported);
        CHECK(logs.Count(LogLevel::Error, CommandLineTemplate) == 1);
        auto chosen = fixture.Apply({}, "en-XA", Span<const StringView>(os));
        REQUIRE(chosen);
        CHECK(chosen.Value() == StartupCultureSource::Os);
        CHECK(fixture.service->Culture() == "ko");
        CHECK(logs.Count(LogLevel::Warning, NotAvailableTemplate) == 1);

        // OS 목록의 pseudo는 다른 OS 언어처럼 Info 뒤 다음이다.
        const StringView developer[] = {"en-XA", "ko"};
        chosen = fixture.Apply({}, "", Span<const StringView>(developer));
        REQUIRE(chosen);
        CHECK(chosen.Value() == StartupCultureSource::Os);
        CHECK(fixture.service->Culture() == "ko");
        CHECK(logs.Count(LogLevel::Info, NotAvailableTemplate) == 1);
        return;
    }

    auto chosen = fixture.Apply(Span<const StringView>(given), "ko", Span<const StringView>(os));
    REQUIRE(chosen);
    CHECK(chosen.Value() == StartupCultureSource::CommandLine);
    CHECK(fixture.service->Culture() == "pseudo");
    CHECK(fixture.service->Acquire().IsPseudo());

    chosen = fixture.Apply({}, "en-XA", Span<const StringView>(os));
    REQUIRE(chosen);
    CHECK(chosen.Value() == StartupCultureSource::Setting);
    CHECK(fixture.service->Culture() == "en-XA");

    // OS 목록 첫 언어가 en-XA(Android 개발자 옵션의 pseudo 언어)면 그대로 고른다.
    const StringView developer[] = {"en-XA", "ko"};
    chosen = fixture.Apply({}, "", Span<const StringView>(developer));
    REQUIRE(chosen);
    CHECK(chosen.Value() == StartupCultureSource::Os);
    CHECK(fixture.service->Acquire().IsPseudo());
    CHECK(logs.Count(LogLevel::Warning, NotAvailableTemplate) == 0);
}

// OS 목록은 앞에서부터 본다: 표에 없는 언어·catalog 없는 언어는 게임이 그 언어를 내지 않은 것이
// 정상이라 Info 뒤 다음, 틀린 태그·확장형이 너무 긴 태그는 Warning 뒤 다음, en-US는 원문으로
// 성공한다. 아무것도 없으면 원문이다.
TEST(StartupCulture_OsListThenSource) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    StartupFixture fixture;
    REQUIRE(fixture.ready);

    const StringView longTag = "ko-variant1-variant2-variant3-variant4-variant5-variant6-abcde";
    const StringView os[] = {"xx", "ja-JP", "", longTag, "en-US", "ko"};
    auto chosen = fixture.Apply({}, "", Span<const StringView>(os));
    REQUIRE(chosen);
    CHECK(chosen.Value() == StartupCultureSource::Os);
    CHECK(fixture.service->Culture() == "en-US");
    CHECK(fixture.service->Acquire().Chain().IsEmpty());
    CHECK(logs.Count(LogLevel::Info, NotAvailableTemplate) == 2);
    CHECK(logs.Count(LogLevel::Warning, NotAvailableTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, NotTagTemplate) == 1);

    REQUIRE(fixture.service->SetCulture("ko"));
    chosen = fixture.Apply({}, "", {});
    REQUIRE(chosen);
    CHECK(chosen.Value() == StartupCultureSource::Source);
    CHECK(fixture.service->Culture() == "en");
    CHECK(fixture.service->Acquire().Chain().IsEmpty());
}

// catalog 문제(같은 키 다른 원문)는 다음 언어에서도 되풀이되므로 설정·OS에서도 실패다.
TEST(StartupCulture_CatalogProblemFails) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    StartupFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(WriteCatalog(fixture.folder, "Engine", "en", "en", "Conflict",
                         "    \"Edit.Copy\": { source: \"Copy it\" },\n"));
    const StringView os[] = {"en-US"};
    CHECK(fixture.Apply({}, "ko", Span<const StringView>(os)).Error() == ErrorCode::AlreadyExists);
    CHECK(fixture.service->Culture() == "en");
    CHECK(logs.Count(LogLevel::Error, NotLoadedTemplate) == 1);

    // OS 값에서도 같다.
    const StringView korean[] = {"ko", "en-US"};
    CHECK(fixture.Apply({}, "", Span<const StringView>(korean)).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(fixture.service->Culture() == "en");
    CHECK(logs.Count(LogLevel::Error, NotLoadedTemplate) == 2);
}

// 서식 언어 고르기의 한 경우다(8.8절 순서). 빈 뷰는 없음이다.
struct FormatChoiceCase {
    StringView cultureArgument;
    StringView formatArgument;
    StringView setting;
    StringView formatSetting;
    StringView osLanguage;
    StringView osFormat;
    OsFormatCultureUse use;
    StringView culture;
    StringView formatCulture;
};

// 순서 여섯 단계를 하나씩, 그리고 앞 단계가 뒤를 이기는 짝으로 본다. 어느 경우든 게시는 한 번이다.
TEST(StartupCulture_ChoosesTheFormatCulture) {
    constexpr OsFormatCultureUse Game = OsFormatCultureUse::Translated;
    constexpr OsFormatCultureUse Editor = OsFormatCultureUse::Any;
    const FormatChoiceCase cases[] = {
        // 1. 명령줄 서식 언어가 모두를 이긴다.
        {"--culture=ko", "--format-culture=de", "", "fr", "", "en-GB", Editor, "ko", "de"},
        {"", "--format-culture=de", "ko", "fr", "", "en-GB", Editor, "ko", "de"},
        // 2. 명령줄 화면 언어는 설정과 OS의 서식 언어를 덮는다.
        {"--culture=ko", "", "", "fr", "", "en-GB", Game, "ko", "ko"},
        {"--culture=ko", "", "", "fr", "", "en-GB", Editor, "ko", "ko"},
        // 3. 서식 언어 설정이다.
        {"", "", "ko", "fr", "", "en-GB", Game, "ko", "fr"},
        {"", "", "", "fr", "ko", "en-GB", Editor, "ko", "fr"},
        // 4. 화면 언어를 설정이 정했으면 게임은 그것을 따르고 에디터는 OS 지역 서식이다.
        {"", "", "ko", "", "", "en-GB", Game, "ko", "ko"},
        {"", "", "ko", "", "", "en-GB", Editor, "ko", "en-GB"},
        // 설정 언어를 쓸 수 없어 다음으로 갔으면 설정이 정한 것이 아니다.
        {"", "", "ja", "", "ko", "en-GB", Game, "ko", "en-GB"},
        // 5. OS 지역 서식은 게임이 번역을 가졌거나 원문 언어일 때, 에디터는 언제나다.
        {"", "", "", "", "ko", "en-GB", Game, "ko", "en-GB"},
        {"", "", "", "", "", "ko-KR", Game, "en", "ko-KR"},
        {"", "", "", "", "", "de-DE", Game, "en", "en"},
        {"", "", "", "", "", "de-DE", Editor, "en", "de-DE"},
        // 6. 아무것도 없으면 화면 언어다.
        {"", "", "", "", "ko", "", Editor, "ko", "ko"},
        // 쓸 수 없는 설정·OS 값은 다음 순서로 간다.
        {"", "", "", "xx", "", "en-GB", Game, "en", "en-GB"},
        {"", "", "", "en-XA", "", "en-GB", Game, "en", "en-GB"},
        {"", "", "", "", "ko", "xx", Editor, "ko", "ko"},
    };
    for (const FormatChoiceCase& row : cases) {
        StartupFixture fixture;
        REQUIRE(fixture.ready);
        uint32 published = 0;
        REQUIRE(fixture.service->OnTextRevisionChanged().TryAddLambda(
            [&published](uint64) noexcept { ++published; }));
        StringView arguments[2];
        usize argumentCount = 0;
        for (const StringView argument : {row.cultureArgument, row.formatArgument}) {
            if (!argument.IsEmpty()) {
                arguments[argumentCount++] = argument;
            }
        }

        const StringView languages[] = {row.osLanguage};
        StartupCultureRequest request;
        request.arguments = Span<const StringView>(arguments, argumentCount);
        request.setting = row.setting;
        request.formatSetting = row.formatSetting;
        request.osLanguages = Span<const StringView>(languages, row.osLanguage.IsEmpty() ? 0 : 1);
        request.osFormatLanguage = row.osFormat;
        request.osFormats = row.use;
        REQUIRE(ApplyStartupCulture(*fixture.service, request));
        CHECK(fixture.service->Culture() == row.culture);
        CHECK(fixture.service->FormatCulture() == row.formatCulture);
        CHECK(published == 1);
    }
}

// 서식 언어 고르기의 로그다: 못 쓰는 설정·OS 값은 Warning, 번역 없는 OS 지역은 정상이라 Info,
// 화면 언어와 다르게 고르면 Info 한 줄이다.
TEST(StartupCulture_LogsTheFormatCulture) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    StartupFixture fixture;
    REQUIRE(fixture.ready);
    StartupCultureRequest request;
    request.formatSetting = "xx";
    request.osFormatLanguage = "de-DE";
    REQUIRE(ApplyStartupCulture(*fixture.service, request));
    CHECK(logs.Count(LogLevel::Warning, FormatSettingTemplate) == 1);
    CHECK(logs.Count(LogLevel::Info, FormatUntranslatedTemplate) == 1);
    CHECK(logs.Count(LogLevel::Info, FormatChosenTemplate) == 0);

    request.formatSetting = StringView();
    request.osFormatLanguage = "xx";
    REQUIRE(ApplyStartupCulture(*fixture.service, request));
    CHECK(logs.Count(LogLevel::Warning, FormatOsTemplate) == 1);
    CHECK(logs.Count(LogLevel::Info, FormatChosenTemplate) == 0);

    request.osFormatLanguage = "en-GB";
    REQUIRE(ApplyStartupCulture(*fixture.service, request));
    CHECK(logs.Count(LogLevel::Info, FormatChosenTemplate) == 1);

    // 설정이 화면 언어를 정한 게임은 OS 지역 서식을 쓰지 않으므로 찾지도 알리지도 않는다.
    request.setting = "ko";
    request.osFormatLanguage = "de-DE";
    REQUIRE(ApplyStartupCulture(*fixture.service, request));
    request.osFormatLanguage = "xx";
    REQUIRE(ApplyStartupCulture(*fixture.service, request));
    CHECK(logs.Count(LogLevel::Info, FormatUntranslatedTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, FormatOsTemplate) == 1);

    // 화면 언어 후보를 여럿 거쳐도 한 번만 알린다.
    const StringView languages[] = {"ja", "fr"};
    request.setting = StringView();
    request.osLanguages = Span<const StringView>(languages);
    request.osFormatLanguage = "de-DE";
    REQUIRE(ApplyStartupCulture(*fixture.service, request));
    CHECK(logs.Count(LogLevel::Info, FormatUntranslatedTemplate) == 2);
}

// 명령줄 서식 언어는 명시 요청이라 쓸 수 없으면 Error와 그 오류이고 게시하지 않는다.
TEST(StartupCulture_FormatArgumentFailsLoudly) {
    StringView value = "stale";
    const StringView given[] = {"--format-culture", "--format-culture=de"};
    auto found = FindFormatCultureArgument(Span<const StringView>(given), value);
    REQUIRE(found);
    CHECK(found.Value());
    CHECK(value == "de");

    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    StartupFixture fixture;
    REQUIRE(fixture.ready);
    const uint64 before = fixture.service->Acquire().Revision();
    struct BadArgument {
        StringView argument;
        ErrorCode expected;
    };

    const BadArgument bad[] = {{"--format-culture=", ErrorCode::InvalidArgument},
                               {"--format-culture=de-", ErrorCode::InvalidArgument},
                               {"--format-culture=en-XA", ErrorCode::InvalidArgument},
                               {"--format-culture=xx", ErrorCode::Unsupported}};
    for (const BadArgument& row : bad) {
        const StringView arguments[] = {row.argument, "--culture=ko"};
        CHECK(fixture.Apply(Span<const StringView>(arguments), "", {}).Error() == row.expected);
    }

    const StringView twice[] = {"--format-culture=de", "--format-culture=de"};
    CHECK(fixture.Apply(Span<const StringView>(twice), "", {}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, EmptyArgumentTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, CommandLineTemplate) == 3);
    CHECK(logs.Count(LogLevel::Error, TwiceTemplate) == 1);
    CHECK(fixture.service->Acquire().Revision() == before);
    CHECK(fixture.service->Culture() == "en");
}

// 모듈 진입점: 실행 파일 모듈 표의 TextCatalog 행에 RegisterSettings가 있고(HostSettings가 부르는
// 경로), 그것이 internationalization 영역과 internationalization.culture를 등록한다. 등록 뒤 대입을
// 받는다. 두 번 불러도 성공이다(영역 AlreadyExists를 통과).
TEST(StartupCulture_ModuleEntryRegistersSetting) {
    const ModuleEntry* found = nullptr;
    ModuleLoader& modules = test::ProcessModules();
    const ModuleTable table = modules.Table();
    for (usize index = 0; index < table.Size(); ++index) {
        if (strcmp(table[index].name, "TextCatalog") == 0) {
            found = &modules.EntryAt(index);
        }
    }

    REQUIRE(found != nullptr && found->registerSettings != nullptr);
    ConfigFixture fixture(DevelopmentRules());
    config::ConfigContext& context = fixture.Context();
    REQUIRE(found->registerSettings(context));
    CHECK(found->registerSettings(context));
    CHECK(context.RegisterConsoleRegion(CultureSettingRegion).Error() == ErrorCode::AlreadyExists);
    CHECK(context.AddAssignment(config::ConfigLayer::Console, "test", CultureSettingName, "ko"));
    CHECK(context.AddAssignment(config::ConfigLayer::Console, "format", FormatCultureSettingName,
                                "de"));
}

// 이 플랫폼의 OS 목록이 CultureTag로 읽힌다(Android 시험 실행기는 등록 전이라 비어 있다).
TEST(StartupCulture_ReadsOsLanguages) {
    OsUiLanguages os;
    ReadOsUiLanguages(os);
    if (!IsAndroid) {
        CHECK(os.count >= 1);
    }

    for (const StringView language : os.View()) {
        CHECK(CultureTag::Parse(language));
    }

    OsUiLanguages format;
    ReadOsFormatLanguage(format);
    CHECK(format.count <= 1);
    if (!IsAndroid) {
        CHECK(CultureTag::Parse(format.First()));
    }
}

} // namespace startup_culture_tests_file
