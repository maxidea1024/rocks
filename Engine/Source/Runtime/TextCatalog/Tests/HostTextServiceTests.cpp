#include "TextServiceTestSupport.h"
#include "../Private/HostTextSource.h"
#include "../Private/TextCatalogSettings.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CatalogBinary.h>
#include <Localization/CodeTextRegistry.h>
#include <TextCatalog/HostTextService.h>
#include <TextCatalog/StartupCulture.h>

using namespace rocks;
namespace host_text_service_tests_file {

using namespace rocks::textcatalogtest;

// 엔진 호스트의 TextService 시작 시험이다(Docs/Design/Localization 8.3절 "호스트 연결", LZ3d4).

constexpr const char* NoEngineDirTemplate =
    "The text service has no engine directory; engine translations are not available";
constexpr const char* CommandLineTemplate =
    "The culture '{Culture}' given with {Prefix} could not be used ({Error})";
constexpr const char* ChosenTemplate = "Culture '{Culture}' was chosen from the {Source}";
constexpr const char* LoadFailedTemplate =
    "The culture '{Culture}' from the {Source} could not be loaded ({Error})";
constexpr const char* OwnerTemplate =
    "Another text service already fills the code text registry; only one host text service may "
    "set fillsCodeTextRegistry";
constexpr const char* FillFailedTemplate =
    "The code text registry could not be filled from the source text files ({Error}); saved code "
    "texts show their stored source";
constexpr const char* NoSourceFilesTemplate =
    "No source text files were found; the code text registry stays empty";
// 렌더한 메시지에서 출처를 본다(출처 이름은 템플릿이 아니라 인자 값이다).
constexpr const char* FromOsText = "from the OS";
constexpr const char* FromSourceText = "from the source language";

// scratch 아래 Engine·Project의 Content/Localization에 ko 번역을 쓴다. 엔진은 Edit.Copy, 프로젝트는
// Game.Start다.
bool WriteHostCatalogs(const CatalogScratchDirectory& folder) noexcept {
    SystemAllocator allocator;
    StringBuilder<512> engine(allocator);
    AppendAcceptedEntry(engine, "Edit.Copy", "복사", "Copy");
    StringBuilder<512> project(allocator);
    AppendAcceptedEntry(project, "Game.Start", "시작", "Start");
    return WriteCatalog(folder, "Engine/Content/Localization", "en", "en", "Edit",
                        "    \"Edit.Copy\": { source: \"Copy\" },\n") &&
           WriteCatalog(folder, "Engine/Content/Localization", "ko", "ko", "Edit", engine.View()) &&
           WriteCatalog(folder, "Project/Content/Localization", "en", "en", "Game",
                        "    \"Game.Start\": { source: \"Start\" },\n") &&
           WriteCatalog(folder, "Project/Content/Localization", "ko", "ko", "Game", project.View());
}

// OS 목록을 쓰지 않는 기술자다(시험 결과가 기계의 OS 언어에 따라 달라지지 않게). 코드 문구
// 등록부는 채우지 않는다(한 시험이 서비스를 여럿 함께 만든다 — 소유 서비스는 하나다).
HostTextServiceDesc FixedDesc(StringView engineDir, StringView projectDir) noexcept {
    HostTextServiceDesc desc;
    desc.engineDir = engineDir;
    desc.projectDir = projectDir;
    desc.useOsLanguages = false;
    desc.fillsCodeTextRegistry = false;
    // 번역 파일을 읽는 규칙이다(출시 빌드 시험에서도). 출시 규칙은 그것을 보는 시험이 켠다.
    desc.release = false;
    return desc;
}

// 엔진과 프로젝트의 Content/Localization을 함께 읽는다(명령줄이 이긴다).
TEST(HostTextService_ReadsEngineAndProjectRoots) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteHostCatalogs(folder));
    const String engine = CatalogRootPath(folder, "Engine");
    const String project = CatalogRootPath(folder, "Project");
    const StringView arguments[] = {"--engine", "--culture=ko"};
    HostTextServiceDesc desc = FixedDesc(engine.View(), project.View());
    desc.arguments = Span<const StringView>(arguments);
    desc.setting = "en";
    auto started = StartHostTextService(desc);
    REQUIRE(started);
    TextService& service = *started.Value();
    CHECK(service.Culture() == "ko");
    const TextContextSnapshot context = service.Acquire();
    CHECK(ShowWith(context, "Edit.Copy", "Copy").View() == "복사");
    CHECK(ShowWith(context, "Game.Start", "Start").View() == "시작");

    // 프로젝트가 없으면 엔진 루트만이다(끝 구분자가 있어도 같다).
    String slashed(TextAllocator());
    REQUIRE(slashed.TryAssign(engine.View()));
    REQUIRE(slashed.TryAppend("/"));
    HostTextServiceDesc engineOnly = FixedDesc(slashed.View(), {});
    engineOnly.arguments = Span<const StringView>(arguments);
    auto alone = StartHostTextService(engineOnly);
    REQUIRE(alone);
    const TextContextSnapshot engineContext = alone.Value()->Acquire();
    CHECK(ShowWith(engineContext, "Edit.Copy", "Copy").View() == "복사");
    CHECK(ShowWith(engineContext, "Game.Start", "Start").View() == "Start");

    // 끝 구분자가 '\'여도 하나만 붙인다. POSIX에서는 '\'가 구분자가 아니라 파일 이름 글자다.
    if (!ROCKS_PLATFORM_WINDOWS) {
        return;
    }

    String backslashed(TextAllocator());
    REQUIRE(backslashed.TryAssign(engine.View()));
    REQUIRE(backslashed.TryAppend("\\"));
    HostTextServiceDesc backslashDesc = FixedDesc(backslashed.View(), {});
    backslashDesc.arguments = Span<const StringView>(arguments);
    auto backslash = StartHostTextService(backslashDesc);
    REQUIRE(backslash);
    CHECK(ShowWith(backslash.Value()->Acquire(), "Edit.Copy", "Copy").View() == "복사");
}

// 설정 값이 OS보다 먼저이고, OS 목록을 쓰지 않으면 원문이다. 폴더가 없어도 원문으로 뜬다.
TEST(HostTextService_SettingAndSourceFallback) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteHostCatalogs(folder));
    const String engine = CatalogRootPath(folder, "Engine");

    HostTextServiceDesc desc = FixedDesc(engine.View(), {});
    desc.setting = "ko";
    auto fromSetting = StartHostTextService(desc);
    REQUIRE(fromSetting);
    CHECK(fromSetting.Value()->Culture() == "ko");

    // OS 목록을 쓰지 않으면 OS 출처 로그가 하나도 없고 원문 출처로 고른다.
    {
        ServiceLogs logs;
        LogInstallScope installed(logs.logs);
        logs.capture.Watch(FromOsText);
        logs.capture.Watch(FromSourceText);
        auto fixed = StartHostTextService(FixedDesc(engine.View(), {}));
        REQUIRE(fixed);
        CHECK(fixed.Value()->Culture() == "en");
        CHECK(fixed.Value()->Acquire().Chain().IsEmpty());
        CHECK(logs.Count(LogLevel::Info, ChosenTemplate) == 1);
        CHECK(logs.capture.Containing(FromSourceText) == 1);
        CHECK(logs.capture.Containing(FromOsText) == 0);
    }

    const String empty = CatalogRootPath(folder, "Missing");
    auto bare = StartHostTextService(FixedDesc(empty.View(), {}));
    REQUIRE(bare);
    CHECK(bare.Value()->Culture() == "en");
}

// 서식 언어(8.8절): 설정 문맥이 없는 호스트의 formatSetting과 명령줄 --format-culture=를 넘긴다.
TEST(HostTextService_ChoosesTheFormatCulture) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteHostCatalogs(folder));
    const String engine = CatalogRootPath(folder, "Engine");
    HostTextServiceDesc desc = FixedDesc(engine.View(), {});
    desc.setting = "ko";
    desc.formatSetting = "de";
    auto fromSetting = StartHostTextService(desc);
    REQUIRE(fromSetting);
    CHECK(fromSetting.Value()->Culture() == "ko");
    CHECK(fromSetting.Value()->FormatCulture() == "de");

    const StringView arguments[] = {"--format-culture=fr"};
    desc.arguments = Span<const StringView>(arguments);
    auto fromArgument = StartHostTextService(desc);
    REQUIRE(fromArgument);
    CHECK(fromArgument.Value()->Culture() == "ko");
    CHECK(fromArgument.Value()->FormatCulture() == "fr");
}

// OS 목록을 쓰는 실행도 어떤 OS 언어에서든 뜬다(번역 없는 언어는 다음으로 간다).
TEST(HostTextService_UsesOsLanguages) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteHostCatalogs(folder));
    const String engine = CatalogRootPath(folder, "Engine");
    HostTextServiceDesc desc = FixedDesc(engine.View(), {});
    desc.useOsLanguages = true;
    auto started = StartHostTextService(desc);
    REQUIRE(started);
    CHECK(!started.Value()->Culture().IsEmpty());
}

// 엔진 디렉터리가 비면 Warning 뒤 프로젝트 루트만으로 시작한다(코드 기본값으로 도는 호스트).
TEST(HostTextService_NoEngineDirectory) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteHostCatalogs(folder));
    const String project = CatalogRootPath(folder, "Project");
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    HostTextServiceDesc desc = FixedDesc({}, project.View());
    desc.setting = "ko";
    auto started = StartHostTextService(desc);
    REQUIRE(started);
    CHECK(logs.Count(LogLevel::Warning, NoEngineDirTemplate) == 1);
    const TextContextSnapshot context = started.Value()->Acquire();
    CHECK(ShowWith(context, "Game.Start", "Start").View() == "시작");
    CHECK(ShowWith(context, "Edit.Copy", "Copy").View() == "Copy");

    auto bare = StartHostTextService(FixedDesc({}, {}));
    REQUIRE(bare);
    CHECK(bare.Value()->Culture() == "en");
    CHECK(logs.Count(LogLevel::Warning, NoEngineDirTemplate) == 2);
}

// 쓸 수 없는 명령줄 값과 catalog 문제(설정 출처 포함)는 Error 로그 하나와 그 오류다(호스트는
// 다시 남기지 않고 시작 실패).
TEST(HostTextService_Failures) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteHostCatalogs(folder));
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView arguments[] = {"--culture=ja"};
    HostTextServiceDesc desc = FixedDesc(engine.View(), {});
    desc.arguments = Span<const StringView>(arguments);
    auto missing = StartHostTextService(desc);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    CHECK(logs.Count(LogLevel::Error, CommandLineTemplate) == 1);

    // 엔진과 프로젝트가 같은 키를 다른 원문으로 두면 설정 출처에서도 시작 실패다.
    REQUIRE(WriteCatalog(folder, "Project/Content/Localization", "en", "en", "Clash",
                         "    \"Edit.Copy\": { source: \"Duplicate\" },\n"));
    const String project = CatalogRootPath(folder, "Project");
    HostTextServiceDesc clash = FixedDesc(engine.View(), project.View());
    clash.setting = "ko";
    auto conflicted = StartHostTextService(clash);
    CHECK(!conflicted && conflicted.Error() == ErrorCode::AlreadyExists);
    CHECK(logs.Count(LogLevel::Error, LoadFailedTemplate) == 1);
}

// 기본 기술자는 엔진·프로젝트 원문 파일로 코드 문구 등록부를 채운다(7.3절 LZ3h4). 채우는 서비스가
// 이미 있으면 시작 실패, 채우지 않는 서비스는 함께 뜬다, 원문 충돌은 Error만 남기고 시작한다.
TEST(HostTextService_FillsTheCodeTextRegistry) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteHostCatalogs(folder));
    const String engine = CatalogRootPath(folder, "Engine");
    const String project = CatalogRootPath(folder, "Project");
    CHECK(HostTextServiceDesc{}.fillsCodeTextRegistry);
    HostTextServiceDesc desc = FixedDesc(engine.View(), project.View());
    desc.fillsCodeTextRegistry = true;
    {
        auto owner = StartHostTextService(desc);
        REQUIRE(owner);
        CHECK(CodeTextRegistrySize() == 2);
        CHECK(RegisteredSource("Edit.Copy").View() == "Copy");
        CHECK(RegisteredSource("Game.Start").View() == "Start");

        auto second = StartHostTextService(desc);
        CHECK(!second && second.Error() == ErrorCode::AlreadyRegistered);
        CHECK(logs.Count(LogLevel::Error, OwnerTemplate) == 1);
        auto quiet = StartHostTextService(FixedDesc(engine.View(), {}));
        CHECK(quiet);
        CHECK(CodeTextRegistrySize() == 2);
    }

    // 소유 서비스가 사라지면 등록부가 비고, 원문 충돌은 시작을 막지 않는다.
    CHECK(CodeTextRegistrySize() == 0);
    REQUIRE(WriteCatalog(folder, "Project/Content/Localization", "en", "en", "Clash",
                         "    \"Edit.Copy\": { source: \"Duplicate\" },\n"));
    auto clashed = StartHostTextService(desc);
    REQUIRE(clashed);
    CHECK(clashed.Value()->Culture() == "en");
    CHECK(logs.Count(LogLevel::Error, FillFailedTemplate) == 1);
    CHECK(CodeTextRegistrySize() == 0);
    clashed.Value().Reset();

    // 원문 언어 파일이 하나도 없으면(엔진 폴더 없는 호스트) Info 뒤 채우지 않은 상태로 둔다.
    HostTextServiceDesc bare = FixedDesc({}, {});
    bare.fillsCodeTextRegistry = true;
    auto empty = StartHostTextService(bare);
    REQUIRE(empty);
    CHECK(logs.Count(LogLevel::Info, NoSourceFilesTemplate) == 1);
    CHECK(CodeTextRegistrySize() == 0);
    CHECK(RegisteredSource("Edit.Copy").View() == "<missing>");
}

constexpr const char* CookedChosenTemplate =
    "Texts are read from the cooked content ({Count} cultures)";
constexpr const char* FilesChosenTemplate =
    "Texts are read from the translation files, not from the cooked content ({Count} cultures "
    "there)";
constexpr const char* NoCookedSourceTemplate =
    "The cooked content has no source texts; only the texts in the code are shown (cook the "
    "content again with asset-cook)";
constexpr const char* PreviewCookedTemplate =
    "The game preview text service reads translation files; it needs a development build and no "
    "cooked texts";
constexpr const char* NotWatchedTemplate = "Translation files are not watched ({Error})";

// 쿠킹한 문구 파일 하나다(파일과, 매니페스트 행에서 얻을 값).
struct HostCookedFile {
    HostCookedFile(const CatalogScratchDirectory& folder, StringView culture, StringView key,
                   StringView source, StringView text) noexcept
        : path(TextAllocator()) {
        const CatalogEntry entries[] = {{CodeKeyTextId(key), CodeTextSourceRevision(source), text}};
        auto made = CatalogSnapshot::Create(culture, 1, Span<const CatalogEntry>(entries));
        if (!made) {
            return;
        }

        // 원문 언어면 키 표도 쓴다.
        const StringView keys[] = {key};
        Array<uint8> content(TextAllocator());
        const auto written =
            culture == SourceCultureFolder
                ? WriteCatalogBinary(made.Value(), Span<const StringView>(keys), content)
                : WriteCatalogBinary(made.Value(), content);
        StringBuilder<256> relative(TextAllocator());
        relative.Append("Cooked/").Append(culture).Append("-0123.textcat");
        path = CatalogRootPath(folder, relative.View());
        file.culture = culture;
        file.path = path.View();
        file.bytes = content.Size();
        file.hash = ContentHasher::Hash(content.View());
        ready =
            written && folder.MakeFolders("Cooked") &&
            folder.Write(relative.View(),
                         StringView(reinterpret_cast<const char*>(content.Data()), content.Size()));
    }

    HostCookedFile(const HostCookedFile&) = delete;
    HostCookedFile& operator=(const HostCookedFile&) = delete;

    String path;
    CookedTextFile file;
    bool ready = false;
};

// 고르는 규칙의 모든 조합이다(7.6절 "LZ5b2c3 구현 규칙" 호스트 — 출시 빌드 규칙은 개발 빌드에서
// 값으로 본다).
TEST(HostTextService_CookedTextRules) {
    constexpr uint32 InputBits = 4;
    for (uint32 bits = 0; bits < (1u << InputBits); ++bits) {
        textcatalog::HostTextSourceInput input;
        input.release = (bits & 1u) != 0;
        input.configured = (bits & 2u) != 0;
        input.hasCookedSource = (bits & 4u) != 0;
        input.hasEngineTexts = (bits & 8u) != 0;
        bool expected = false;
        if (input.release) {
            expected = true;
        } else if (input.configured && input.hasCookedSource) {
            expected = true;
        } else if (!input.hasEngineTexts && input.hasCookedSource) {
            expected = true;
        }

        CHECK(textcatalog::ReadsCookedTexts(input) == expected);
    }

    CHECK(HostTextServiceDesc{}.release == IsReleaseBuild);
}

// 정한 쿠킹 루트는 쿠킹한 문구를(번역·등록부·언어 바꾸기) 읽는다. 정하지 않은 루트와 원문 파일이
// 없는 정한 루트는 번역 파일을, 엔진 번역 폴더가 없으면 쿠킹한 문구를 읽는다.
TEST(HostTextService_ReadsCookedTexts) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteHostCatalogs(folder));
    const HostCookedFile korean(folder, "ko", "Edit.Copy", "Copy", "쿠킹한 복사");
    const HostCookedFile english(folder, "en", "Edit.Copy", "Copy", "Copy");
    REQUIRE(korean.ready && english.ready);
    const CookedTextFile files[] = {english.file, korean.file};
    const String engine = CatalogRootPath(folder, "Engine");
    HostTextServiceDesc desc = FixedDesc(engine.View(), {});
    desc.setting = "ko";
    desc.cookedRootConfigured = true;

    // 쿠킹한 원문이 없으면 정한 루트도 번역 파일이다(목록이 비었거나 en 행만 없음).
    for (const usize count : {usize{0}, usize{1}}) {
        desc.cookedTexts = Span<const CookedTextFile>(&korean.file, count);
        auto started = StartHostTextService(desc);
        REQUIRE(started);
        CHECK(ShowWith(started.Value()->Acquire(), "Edit.Copy", "Copy").View() == "복사");
    }

    CHECK(logs.Count(LogLevel::Info, FilesChosenTemplate) == 2);
    desc.cookedTexts = Span<const CookedTextFile>(files);
    {
        HostTextServiceDesc owner = desc;
        owner.fillsCodeTextRegistry = true;
        auto started = StartHostTextService(owner);
        REQUIRE(started);
        CHECK(started.Value()->Culture() == "ko");
        CHECK(ShowWith(started.Value()->Acquire(), "Edit.Copy", "Copy").View() == "쿠킹한 복사");
        CHECK(CodeTextRegistrySize() == 1);
        CHECK(RegisteredSource("Edit.Copy").View() == "Copy");
        CHECK(logs.Count(LogLevel::Info, CookedChosenTemplate) == 1);
        REQUIRE(started.Value()->SetCulture("en"));
        CHECK(ShowWith(started.Value()->Acquire(), "Edit.Copy", "Copy").View() == "Copy");
        REQUIRE(started.Value()->SetCulture("ko"));
        CHECK(ShowWith(started.Value()->Acquire(), "Edit.Copy", "Copy").View() == "쿠킹한 복사");
    }

    // 정하지 않은 기본 루트는 엔진 번역 폴더가 있으면 번역 파일이다.
    desc.cookedRootConfigured = false;
    {
        auto started = StartHostTextService(desc);
        REQUIRE(started);
        CHECK(ShowWith(started.Value()->Acquire(), "Edit.Copy", "Copy").View() == "복사");
        CHECK(logs.Count(LogLevel::Info, FilesChosenTemplate) == 3);
    }

    // 원본 없이 묶은 개발 빌드다.
    const String bundle = CatalogRootPath(folder, "Bundle");
    desc.engineDir = bundle.View();
    {
        auto started = StartHostTextService(desc);
        REQUIRE(started);
        CHECK(ShowWith(started.Value()->Acquire(), "Edit.Copy", "Copy").View() == "쿠킹한 복사");
        CHECK(logs.Count(LogLevel::Info, CookedChosenTemplate) == 2);
    }

    CHECK(logs.Count(LogLevel::Warning, NoEngineDirTemplate) == 0);
    CHECK(logs.Count(LogLevel::Error, NoCookedSourceTemplate) == 0);
}

// 출시 규칙은 엔진 번역 폴더가 있고 루트를 정하지 않아도 쿠킹한 문구만 읽는다. 목록이 비었거나 원문
// 파일이 없으면 Error 뒤 코드의 원문으로 시작하고 번역 파일은 읽지 않는다. 엔진 디렉터리가 없어도
// 경고하지 않는다.
TEST(HostTextService_ReleaseReadsOnlyCookedTexts) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteHostCatalogs(folder));
    const HostCookedFile korean(folder, "ko", "Edit.Copy", "Copy", "쿠킹한 복사");
    const HostCookedFile english(folder, "en", "Edit.Copy", "Copy", "Copy");
    REQUIRE(korean.ready && english.ready);
    const CookedTextFile files[] = {english.file, korean.file};
    const String engine = CatalogRootPath(folder, "Engine");
    const String project = CatalogRootPath(folder, "Project");
    HostTextServiceDesc desc = FixedDesc(engine.View(), project.View());
    desc.release = true;
    desc.setting = "ko";
    desc.cookedTexts = Span<const CookedTextFile>(files);
    {
        auto started = StartHostTextService(desc);
        REQUIRE(started);
        CHECK(started.Value()->Culture() == "ko");
        CHECK(ShowWith(started.Value()->Acquire(), "Edit.Copy", "Copy").View() == "쿠킹한 복사");
        CHECK(ShowWith(started.Value()->Acquire(), "Game.Start", "Start").View() == "Start");
        CHECK(logs.Count(LogLevel::Error, NoCookedSourceTemplate) == 0);
    }

    uint32 failures = 0;
    for (const usize count : {usize{0}, usize{1}}) {
        desc.cookedTexts = Span<const CookedTextFile>(&korean.file, count);
        auto started = StartHostTextService(desc);
        REQUIRE(started);
        CHECK(started.Value()->Culture() == "en");
        CHECK(ShowWith(started.Value()->Acquire(), "Edit.Copy", "Copy").View() == "Copy");
        CHECK(started.Value()->SetCulture("ko").Error() == ErrorCode::NotFound);
        CHECK(logs.Count(LogLevel::Error, NoCookedSourceTemplate) == ++failures);
    }

    desc.engineDir = {};
    CHECK(StartHostTextService(desc));
    CHECK(logs.Count(LogLevel::Warning, NoEngineDirTemplate) == 0);
    CHECK(logs.Count(LogLevel::Info, FilesChosenTemplate) == 0);
}

// 설정 문맥이 있어도 쿠킹한 문구는 감시하지 않고(경고도 sync hook도 없다) 언어 설정은 따른다.
TEST(HostTextService_CookedTextsFollowTheSettingUnwatched) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteHostCatalogs(folder));
    const HostCookedFile korean(folder, "ko", "Edit.Copy", "Copy", "쿠킹한 복사");
    const HostCookedFile english(folder, "en", "Edit.Copy", "Copy", "Copy");
    REQUIRE(korean.ready && english.ready);
    const CookedTextFile files[] = {english.file, korean.file};
    const String engine = CatalogRootPath(folder, "Engine");
    test::config::ConfigFixture fixture(test::config::DevelopmentRules());
    config::ConfigContext& settings = fixture.Context();
    REQUIRE(textcatalog::RegisterTextCatalogSettings(settings));
    REQUIRE(settings.Sync());
    HostTextServiceDesc desc = FixedDesc(engine.View(), {});
    desc.cookedTexts = Span<const CookedTextFile>(files);
    desc.cookedRootConfigured = true;
    desc.cultureSettingName = CultureSettingName;
    desc.formatCultureSettingName = FormatCultureSettingName;
    desc.config = &settings;
    auto started = StartHostTextService(desc);
    REQUIRE(started);
    TextService& service = *started.Value();
    CHECK(service.Culture() == "en");
    CHECK(logs.Count(LogLevel::Info, CookedChosenTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, NotWatchedTemplate) == 0);

    REQUIRE(
        settings.AddAssignment(config::ConfigLayer::Console, "korean", CultureSettingName, "ko"));
    REQUIRE(settings.Sync());
    CHECK(service.Culture() == "ko");
    CHECK(ShowWith(service.Acquire(), "Edit.Copy", "Copy").View() == "쿠킹한 복사");
}

// 게임 미리보기는 쿠킹한 문구를 받지 않고(조용히 무시하지 않는다) 출시 규칙에서는 뜨지 않는다.
TEST(HostTextService_PreviewRejectsCookedTexts) {
    ServiceLogs logs;
    LogInstallScope installed(logs.logs);
    const CookedTextFile file{"en", "Cooked/en.textcat", 1, {}};
    HostTextServiceDesc desc = FixedDesc({}, {});
    desc.role = HostTextServiceRole::GamePreview;
    desc.cookedTexts = Span<const CookedTextFile>(&file, 1);
    auto rejected = StartHostTextService(desc);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    desc.cookedTexts = {};
    desc.release = true;
    auto released = StartHostTextService(desc);
    CHECK(!released && released.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, PreviewCookedTemplate) == 2);
}

} // namespace host_text_service_tests_file
