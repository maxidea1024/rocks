#include "TextServiceTestSupport.h"

#include <Base/Compiler.h>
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
}

} // namespace startup_culture_tests_file
