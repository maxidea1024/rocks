#include "../Private/Shell/ShellPreviewText.h"
#include "ShellLocalizationTestSupport.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/EditorBackend.module.generated.h>
#include <EditorBackend/Localization/EditorCultureOptions.h>
#include <EditorBackend/Localization/PreviewCultureOptions.h>
#include <EditorBackend/Localization/RegionAndLanguageSettings.generated.h>
#include <EditorBackend/Localization/RegionAndLanguageSettings.h>
#include <EditorShellApi/EditorShell.h>
#include <Localization/TextContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <TextCatalog/StartupCulture.h>
#include <TextCatalog/TextService.h>

// 게임 미리보기 언어 시험이다(Docs/Design/Localization 8.4절 "구현(LZ3f3)"): ApplyPreviewCulture가
// 빈 값은 원문, 있는 언어는 그 언어(Info), 쓸 수 없는 값(폴더 없음·태그 문법·catalog 문제)은
// Warning 뒤 원문. TryoutTextProvider는 게임용 서비스가 있으면 그것을 범위로 설치하고 닫히면 앞
// 공급자로 돌아가며, 없으면 지금 기본 공급자 그대로다. 설정 등록은 콘솔 영역 순서와 무관하고 기본은
// 빈 값이다. 셸 Tryout이 세션 시작·Step을 그 범위로 감싸는 것은 Strata self-test Tryout 경로가
// 지난다(Step 안쪽의 기본 공급자는 ST10e 게임 UI 때 본다). 설정은 RegionAndLanguageSettings
// 필드이고(LZ5e2) 설정 화면 후보는 PreviewCultureOptions가 출처로 채운다. 에디터 UI 언어(LZ5e5a)는
// 같은 struct의 editorLanguage 필드이고 후보는 EditorCultureOptions다.

namespace shell_preview_text_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::localizationtest;

namespace {

// 빈 ko 번역 파일이다(폴더가 있으면 그 언어를 고를 수 있다).
constexpr StringView PreviewKoreanFile =
    "{\n  format: 1,\n  culture: \"ko\",\n  domain: \"Game\",\n  texts: {\n  },\n}\n";
// 같은 키를 다른 원문으로 정의한 두 원문 파일이다(catalog 문제 — AlreadyExists).
constexpr StringView PreviewClashOneFile = "{\n  format: 1,\n  culture: \"en\",\n  domain: "
                                           "\"One\",\n  texts: {\n    \"Game.Start\": { source: "
                                           "\"Start\" },\n  },\n}\n";
constexpr StringView PreviewClashTwoFile = "{\n  format: 1,\n  culture: \"en\",\n  domain: "
                                           "\"Two\",\n  texts: {\n    \"Game.Start\": { source: "
                                           "\"Begin\" },\n  },\n}\n";
constexpr StringView PreviewWarningPrefix = "The preview culture";
constexpr StringView PreviewChosenPrefix = "Tryout previews the culture";
constexpr StringView PreviewSourceFailedPrefix = "The game preview text could not use";
constexpr StringView PreviewListFailedPrefix = "The localized languages could not be listed";
constexpr StringView EditorAttachFailedPrefix = "The editor language options could not attach";

// Registry 문맥 ID다(시험 전용 고정 값).
constexpr ContextId PreviewSettingContext{0x5052455649455743, 1};

// 초기화한 설정 문맥 하나다(EditorBackend 형식 등록 — RegionAndLanguageSettings). 소멸 순서: 문맥 →
// Registry → 등록 → pool → 형식.
struct PreviewSettingScene {
    PreviewSettingScene() noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, PreviewSettingContext, MakeOptions(names)) {
        REQUIRE(names.Initialize());
        REQUIRE(generated::EditorBackend::RegisterModuleTypes(registration));
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
    }

    ~PreviewSettingScene() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions MakeOptions(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
};

// EditorFramework 범주의 미리보기 로그를 센다.
class PreviewLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category != "EditorFramework") {
            return Result<void>::Success();
        }

        if (event.level == LogLevel::Warning &&
            event.message.StartsWith(PreviewWarningPrefix, StringComparison::CaseSensitive)) {
            ++warnings;
        } else if (event.level == LogLevel::Warning &&
                   event.message.StartsWith(PreviewListFailedPrefix,
                                            StringComparison::CaseSensitive)) {
            ++listWarnings;
        } else if (event.level == LogLevel::Warning &&
                   event.message.StartsWith(EditorAttachFailedPrefix,
                                            StringComparison::CaseSensitive)) {
            ++attachWarnings;
        } else if (event.level == LogLevel::Info &&
                   event.message.StartsWith(PreviewChosenPrefix, StringComparison::CaseSensitive)) {
            ++chosen;
        } else if (event.level == LogLevel::Error &&
                   event.message.StartsWith(PreviewSourceFailedPrefix,
                                            StringComparison::CaseSensitive)) {
            ++errors;
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;
    uint32 chosen = 0;
    uint32 errors = 0;
    uint32 listWarnings = 0;
    uint32 attachWarnings = 0;
};

// 미리보기 로그를 받는 수동 로그 시스템이다.
struct PreviewLogs {
    PreviewLogs() noexcept : logs(allocator, MakeConfig()) {
        started = logs.AddSink(sink) && logs.Start();
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    void Pump() noexcept {
        (void)logs.Pump();
    }

    SystemAllocator allocator;
    PreviewLogSink sink;
    LogSystem logs;
    bool started = false;
};

// root 하나로 게임용 서비스를 만든다.
UniquePtr<TextService> MakePreviewService(StringView root) noexcept {
    const StringView roots[] = {root};
    TextServiceDesc desc;
    desc.roots = Span<const StringView>(roots);
    auto made = TextService::Create(desc);
    if (!made) {
        platform::Fatal("The test preview text service could not be created");
    }

    return Move(made.Value());
}

} // namespace

TEST(ShellPreviewText_AppliesTheSettingOrTheSource) {
    ShellLocalizationRoot folder;
    REQUIRE(folder.created);
    REQUIRE(folder.MakeFolder("ko"));
    REQUIRE(folder.Write("ko/Game.json5", PreviewKoreanFile));
    UniquePtr<TextService> preview = MakePreviewService(folder.View());
    PreviewLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);

    // 빈 값은 원문이다.
    REQUIRE(ApplyPreviewCulture(*preview, ""));
    logs.Pump();
    CHECK(preview->Culture() == "en");
    CHECK(logs.sink.chosen == 1);
    CHECK(logs.sink.warnings == 0);

    REQUIRE(ApplyPreviewCulture(*preview, "ko"));
    logs.Pump();
    CHECK(preview->Culture() == "ko");
    CHECK(logs.sink.chosen == 2);
    CHECK(logs.sink.warnings == 0);

    // 폴더 없는 언어는 Warning 뒤 원문이다.
    REQUIRE(ApplyPreviewCulture(*preview, "fr"));
    logs.Pump();
    CHECK(preview->Culture() == "en");
    CHECK(logs.sink.warnings == 1);
    CHECK(logs.sink.chosen == 3);

    // 원문 태그를 명시한 값도 원문이고, 사슬로 고르는 ko-KR은 ko 폴더다.
    REQUIRE(ApplyPreviewCulture(*preview, "en"));
    logs.Pump();
    CHECK(preview->Culture() == "en");
    CHECK(logs.sink.warnings == 1);
    CHECK(logs.sink.chosen == 4);
    REQUIRE(ApplyPreviewCulture(*preview, "ko-KR"));
    logs.Pump();
    CHECK(preview->Culture() == "ko-KR");
    CHECK(logs.sink.warnings == 1);
    CHECK(logs.sink.chosen == 5);

    // 태그 문법 오류도 Warning 뒤 원문이다.
    REQUIRE(ApplyPreviewCulture(*preview, "not a tag"));
    logs.Pump();
    CHECK(preview->Culture() == "en");
    CHECK(logs.sink.warnings == 2);
    CHECK(logs.sink.errors == 0);
}

// 원문 파일끼리 같은 키를 다르게 정의하면(catalog 문제) ko는 Warning 뒤 원문이다. 원문 언어는
// catalog를 읽지 않고 원문 문맥을 쓰므로 같은 문제로 실패하지 않는다.
TEST(ShellPreviewText_CatalogProblemFallsBackToTheSource) {
    ShellLocalizationRoot folder;
    REQUIRE(folder.created);
    REQUIRE(folder.MakeFolder("ko"));
    REQUIRE(folder.Write("ko/Game.json5", PreviewKoreanFile));
    REQUIRE(folder.MakeFolder("en"));
    REQUIRE(folder.Write("en/One.json5", PreviewClashOneFile));
    REQUIRE(folder.Write("en/Two.json5", PreviewClashTwoFile));
    UniquePtr<TextService> preview = MakePreviewService(folder.View());
    PreviewLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);

    REQUIRE(ApplyPreviewCulture(*preview, "ko"));
    logs.Pump();
    CHECK(logs.sink.warnings == 1);
    CHECK(logs.sink.errors == 0);
    CHECK(logs.sink.chosen == 1);
    CHECK(preview->Culture() == "en");
}

TEST(ShellPreviewText_TryoutProviderScope) {
    ShellLocalizationRoot folder;
    REQUIRE(folder.created);
    UniquePtr<TextService> editorUi = MakePreviewService(folder.View());
    UniquePtr<TextService> preview = MakePreviewService(folder.View());
    const TextContextProviderScope editorInstalled(editorUi.Get());

    // 게임용 서비스가 없으면 지금 기본 공급자 그대로다.
    CHECK(TryoutTextProvider(nullptr) == editorUi.Get());
    {
        const TextContextProviderScope tryout(TryoutTextProvider(preview.Get()));
        CHECK(DefaultTextContextProvider() == preview.Get());
    }

    CHECK(DefaultTextContextProvider() == editorUi.Get());
}

// 설정 등록은 콘솔 영역 internationalization을 누가 먼저 더했든 된다(TextCatalog 등록과 순서
// 무관). 기본은 빈 값이고 대입·Sync 뒤 새 값을 읽는다.
TEST(ShellPreviewText_SettingRegistersInEitherOrder) {
    {
        PreviewSettingScene scene;
        // TextCatalog가 먼저 영역을 더한 꼴이다.
        REQUIRE(scene.config->RegisterConsoleRegion(CultureSettingRegion));
        REQUIRE(RegisterPreviewCultureSetting(*scene.config));
        REQUIRE(scene.config->Sync());
        CHECK(ReadPreviewCultureSetting(*scene.config).IsEmpty());
    }

    PreviewSettingScene scene;
    REQUIRE(RegisterPreviewCultureSetting(*scene.config));
    // 뒤에 오는 TextCatalog 등록은 영역 AlreadyExists를 받아 그대로 쓴다.
    auto again = scene.config->RegisterConsoleRegion(CultureSettingRegion);
    CHECK(!again && again.Error() == ErrorCode::AlreadyExists);
    REQUIRE(scene.config->AddAssignment(config::ConfigLayer::Console, "preview",
                                        PreviewCultureSettingName, "ko"));
    REQUIRE(scene.config->Sync());
    CHECK(ReadPreviewCultureSetting(*scene.config) == "ko");
}

// 설정 struct를 등록하지 않은 문맥(Tryout 문맥 등)은 빈 값이다(LZ5e2).
TEST(ShellPreviewText_UnregisteredContextReadsEmpty) {
    PreviewSettingScene scene;
    REQUIRE(scene.config->Sync());
    CHECK(ReadPreviewCultureSetting(*scene.config).IsEmpty());
}

// 설정 화면 후보(8.4절 LZ5e2): 출처가 없으면 원문 언어 하나, 셸 출처를 걸면 원문 뒤 번역이 있는
// 언어들(원문 폴더는 한 번만), 출처가 실패하면 Warning 뒤 원문 하나다. 두 번 걸기는
// AlreadyExists, null list는 InvalidArgument, 미리보기 서비스가 없는 셸은 걸지 않는다.
TEST(RegionAndLanguage_PreviewOptions) {
    PreviewLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    const auto expectOptions = [](Span<const StringView> expected) noexcept {
        const Array<String> options = PreviewCultureOptions::PreviewGameLanguages();
        REQUIRE(options.Size() == expected.Size());
        for (usize index = 0; index < expected.Size(); ++index) {
            CHECK(options[index].View() == expected[index]);
        }
    };

    const StringView sourceOnly[] = {SourceTextCulture};
    expectOptions(Span<const StringView>(sourceOnly));

    ShellLocalizationRoot folder;
    REQUIRE(folder.created);
    REQUIRE(folder.MakeFolder("en"));
    REQUIRE(folder.MakeFolder("ko"));
    REQUIRE(folder.MakeFolder("de"));
    UniquePtr<TextService> preview = MakePreviewService(folder.View());
    {
        const ShellCultureOptionSources source(nullptr, preview.Get());
        REQUIRE(source.PreviewAttached());
        CHECK(!source.EditorAttached());
        const StringView listed[] = {SourceTextCulture, "de", "ko"};
        expectOptions(Span<const StringView>(listed));

        // 셸은 하나다 — 두 번째 출처는 걸지 못한다.
        CHECK(PreviewCultureOptions::SetSource(
                  {.list = &ListLocalizedCultures, .state = preview.Get()})
                  .Error() == ErrorCode::AlreadyExists);
        const ShellCultureOptionSources second(nullptr, preview.Get());
        CHECK(!second.PreviewAttached());

        // 목록 실패(대소문자만 다른 폴더)는 Warning 뒤 원문 하나다.
        REQUIRE(folder.MakeFolder("FR"));
        expectOptions(Span<const StringView>(sourceOnly));
        logs.Pump();
        CHECK(logs.sink.listWarnings == 1);
    }

    // 출처를 풀면 다시 원문 하나다.
    expectOptions(Span<const StringView>(sourceOnly));
    CHECK(PreviewCultureOptions::SetSource({}).Error() == ErrorCode::InvalidArgument);
    const ShellCultureOptionSources absent(nullptr, nullptr);
    CHECK(!absent.PreviewAttached());
    CHECK(!absent.EditorAttached());
    expectOptions(Span<const StringView>(sourceOnly));
}

// 에디터 UI 언어 후보(8.4절 LZ5e5a2): 에디터 UI 번역 서비스 출처를 걸면 원문 뒤 그 언어들이고
// 미리보기 후보와 따로다(각자 출처). 출처 실패는 Warning 뒤 원문 하나, 두 번 걸기 AlreadyExists, 빈
// 함수 포인터 InvalidArgument, 범위가 끝나면 원문 하나다.
TEST(RegionAndLanguage_EditorOptions) {
    PreviewLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    const auto expectOptions = [](const Array<String>& options,
                                  Span<const StringView> expected) noexcept {
        REQUIRE(options.Size() == expected.Size());
        for (usize index = 0; index < expected.Size(); ++index) {
            CHECK(options[index].View() == expected[index]);
        }
    };

    const StringView sourceOnly[] = {SourceTextCulture};
    expectOptions(EditorCultureOptions::EditorLanguages(), Span<const StringView>(sourceOnly));

    ShellLocalizationRoot editorFolder;
    REQUIRE(editorFolder.created);
    REQUIRE(editorFolder.MakeFolder("ja"));
    ShellLocalizationRoot previewFolder;
    REQUIRE(previewFolder.created);
    REQUIRE(previewFolder.MakeFolder("ko"));
    UniquePtr<TextService> ui = MakePreviewService(editorFolder.View());
    UniquePtr<TextService> preview = MakePreviewService(previewFolder.View());
    {
        const ShellCultureOptionSources source(ui.Get(), preview.Get());
        REQUIRE(source.EditorAttached());
        REQUIRE(source.PreviewAttached());
        const StringView editorListed[] = {SourceTextCulture, "ja"};
        const StringView previewListed[] = {SourceTextCulture, "ko"};
        expectOptions(EditorCultureOptions::EditorLanguages(),
                      Span<const StringView>(editorListed));
        expectOptions(PreviewCultureOptions::PreviewGameLanguages(),
                      Span<const StringView>(previewListed));

        CHECK(EditorCultureOptions::SetSource({.list = &ListLocalizedCultures, .state = ui.Get()})
                  .Error() == ErrorCode::AlreadyExists);
        const ShellCultureOptionSources second(ui.Get(), nullptr);
        CHECK(!second.EditorAttached());
        logs.Pump();
        CHECK(logs.sink.attachWarnings == 1);

        // 목록 실패(정규화 표기가 아닌 대문자 폴더 — 대소문자를 가리지 않는 파일 시스템에서도 새
        // 폴더다)는 Warning 뒤 원문 하나다. 미리보기 후보는 그대로다.
        REQUIRE(editorFolder.MakeFolder("FR"));
        expectOptions(EditorCultureOptions::EditorLanguages(), Span<const StringView>(sourceOnly));
        expectOptions(PreviewCultureOptions::PreviewGameLanguages(),
                      Span<const StringView>(previewListed));
        logs.Pump();
        CHECK(logs.sink.listWarnings == 1);
    }

    expectOptions(EditorCultureOptions::EditorLanguages(), Span<const StringView>(sourceOnly));
    CHECK(EditorCultureOptions::SetSource({}).Error() == ErrorCode::InvalidArgument);
}

// 에디터 UI 언어 설정(8.4절 LZ5e5a): EditorCultureSettingName이 editorLanguage 필드의 콘솔
// 이름이고, 그 이름을 따르는 서비스는 필드가 바뀌면 그 언어로 게시하며 같은 절의
// previewGameLanguage만 바뀌면 그대로다(설정 struct는 Sync 변경 목록에 struct 단위로 들어온다).
TEST(RegionAndLanguage_EditorLanguageFollows) {
    PreviewSettingScene scene;
    REQUIRE(RegisterPreviewCultureSetting(*scene.config));
    REQUIRE(scene.config->Sync());
    REQUIRE(scene.config->FindConsoleSetting(EditorCultureSettingName));
    auto empty = ReadCultureSetting(*scene.config, EditorCultureSettingName);
    REQUIRE(empty);
    CHECK(empty.Value().IsEmpty());

    ShellLocalizationRoot folder;
    REQUIRE(folder.created);
    REQUIRE(folder.MakeFolder("ko"));
    REQUIRE(folder.Write("ko/Game.json5", PreviewKoreanFile));
    // 게시 수다(다시 고르기는 같은 언어여도 새 revision을 게시한다). 서비스보다 오래 산다.
    uint32 revisions = 0;
    UniquePtr<TextService> ui = MakePreviewService(folder.View());
    REQUIRE(
        ui->OnTextRevisionChanged().TryAddLambda([&revisions](uint64) noexcept { ++revisions; }));
    TextCultureSettings names;
    names.culture = EditorCultureSettingName;
    names.formatCulture = EditorFormatCultureSettingName;
    REQUIRE(ui->FollowCultureSettings(*scene.config, names));

    REQUIRE(scene.config->AddAssignment(config::ConfigLayer::Console, "editor",
                                        EditorCultureSettingName, "ko"));
    REQUIRE(scene.config->Sync());
    CHECK(ui->Culture() == "ko");
    CHECK(revisions == 1);
    const void* found = scene.config->FindSettings(GeneratedType<RegionAndLanguageSettings>::Id());
    REQUIRE(found != nullptr);
    CHECK(static_cast<const RegionAndLanguageSettings*>(found)->editorLanguage.View() == "ko");

    // 미리보기 게임 언어만 바뀐 Sync는 에디터 UI 언어를 다시 고르지 않는다(같은 struct의 변경이라
    // 값을 비교한다 — 다시 골랐다면 revision이 올랐다).
    REQUIRE(scene.config->AddAssignment(config::ConfigLayer::Console, "preview",
                                        PreviewCultureSettingName, "ko"));
    REQUIRE(scene.config->Sync());
    CHECK(ui->Culture() == "ko");
    CHECK(revisions == 1);

    // 비우면 원문이다(OS 목록을 쓰지 않는 따르기).
    REQUIRE(scene.config->Unset(config::ConfigLayer::Console, "editor"));
    REQUIRE(scene.config->Sync());
    CHECK(ui->Culture() == SourceTextCulture);
    CHECK(revisions == 2);

    // 지역 서식 필드(8.8절 LZ10d)는 표기만 바꾼다. 상수가 그 필드의 콘솔 이름이다.
    REQUIRE(scene.config->AddAssignment(config::ConfigLayer::Console, "format",
                                        EditorFormatCultureSettingName, "de"));
    REQUIRE(scene.config->Sync());
    CHECK(ui->Culture() == SourceTextCulture);
    CHECK(ui->FormatCulture() == "de");
    CHECK(revisions == 3);
    found = scene.config->FindSettings(GeneratedType<RegionAndLanguageSettings>::Id());
    REQUIRE(found != nullptr);
    CHECK(static_cast<const RegionAndLanguageSettings*>(found)->editorFormatCulture.View() == "de");
}

} // namespace shell_preview_text_tests_file
