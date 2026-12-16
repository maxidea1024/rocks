#include <EditorFramework/SourceCode/SourceCodeAccess.h>

#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/EditorBackend.module.generated.h>
#include <EditorBackend/SourceCode/SourceCodeAccessSettings.generated.h>
#include <EditorBackend/SourceCode/SourceCodeAccessSettings.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <SourceCodeAccess/SourceCodeLauncher.h>
#include <TestSupport/Environment.h>
#include <TestSupport/Test.h>

#include <cstdio>

// 셸 원천 열기 서비스 시험이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 d1-D2·d1-D4):
// 가짜 실행기로 VS Code 인자(프로젝트 폴더 첫 인자, 줄·열 0 → 1), 찾지 못함·실행 실패의 Warning과
// 알림, 설정이 고른 시스템 기본·Visual Studio(아직 Unsupported), 빈 경로를 본다. 붙지 않은 알림
// 서비스는 알림을 버리며 그 글을 Warning으로 남기므로 알림 글은 그 Warning으로 확인한다. 이 기계의
// 실제 열기는 ROCKS_REAL_SOURCE_OPEN(열 원천 파일의 절대 경로)이 있을 때만 돈다.

namespace source_code_access_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

// 시험 원천 경로·프로젝트 폴더·VS Code 실행 파일이다.
constexpr StringView AccessTestSource = "C:/Game/Scripts/Main.spark";
constexpr StringView AccessTestProject = "C:/Game";
constexpr StringView AccessTestCode = "C:/Tools/Code/Code.exe";
// 줄·열이 0일 때와 값이 있을 때의 VS Code 위치 인자다.
constexpr StringView AccessTestFirstLocation = "C:/Game/Scripts/Main.spark:1:1";
constexpr StringView AccessTestLocation = "C:/Game/Scripts/Main.spark:12:5";
constexpr uint32 AccessTestLine = 12;
constexpr uint32 AccessTestColumn = 5;
// 실패 Warning과 버린 알림 Warning의 앞부분이다.
constexpr StringView AccessCodeNotFoundWarning =
    "Could not open C:/Game/Scripts/Main.spark in Visual Studio Code (NotFound)";
constexpr StringView AccessCodeDroppedNotice =
    "A notification was dropped (NotReady): Could not open C:/Game/Scripts/Main.spark in Visual "
    "Studio Code";
constexpr StringView AccessStudioDroppedNotice =
    "A notification was dropped (NotReady): Could not open C:/Game/Scripts/Main.spark in Visual "
    "Studio";
constexpr StringView AccessDefaultDroppedNotice =
    "A notification was dropped (NotReady): Could not open C:/Game/Scripts/Main.spark in the "
    "default application";
// 실제 열기 시험의 환경 변수와 줄·열이다.
constexpr const char* RealSourceOpenVariable = "ROCKS_REAL_SOURCE_OPEN";
constexpr uint32 RealSourceOpenLine = 3;
constexpr uint32 RealSourceOpenColumn = 5;
// 시험 설정 문맥의 Registry 문맥 ID다(시험 전용 고정 값).
constexpr ContextId SourceCodeAccessConfigContext{0x534F555243454143ull, 1};

template <class T>
ErrorCode AccessErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 부른 것을 적는 가짜 실행기다. 결과는 시험이 정한다.
class FakeSourceLauncher final : public source_code::SourceCodeLauncher {
public:
    explicit FakeSourceLauncher(Allocator& allocator) noexcept
        : arguments(allocator), opened(allocator), allocator_(allocator) {
    }

    Result<void> FindVisualStudioCode(String& executable) noexcept override {
        ++finds;
        if (findError != ErrorCode::None) {
            return Result<void>::Failure(findError);
        }

        return executable.TryAssign(AccessTestCode);
    }

    Result<void> Launch(StringView executable, Span<const StringView> launched) noexcept override {
        ++launches;
        launchedCode = executable == AccessTestCode;
        arguments.Clear();
        for (StringView argument : launched) {
            String copy(allocator_);
            if (auto kept = copy.TryAssign(argument); !kept) {
                return kept;
            }

            if (auto kept = arguments.TryPushBack(Move(copy)); !kept) {
                return kept;
            }
        }

        return launchError == ErrorCode::None ? Result<void>::Success()
                                              : Result<void>::Failure(launchError);
    }

    Result<void> OpenWithDefaultApp(StringView path) noexcept override {
        ++defaultOpens;
        return opened.TryAssign(path);
    }

    // 마지막 Launch 인자가 expected와 같은지다.
    bool LaunchedWith(Span<const StringView> expected) const noexcept {
        if (!launchedCode || arguments.Size() != expected.Size()) {
            return false;
        }

        for (usize index = 0; index < expected.Size(); ++index) {
            if (arguments[index].View() != expected[index]) {
                return false;
            }
        }

        return true;
    }

    ErrorCode findError = ErrorCode::None;
    ErrorCode launchError = ErrorCode::None;
    uint32 finds = 0;
    uint32 launches = 0;
    uint32 defaultOpens = 0;
    bool launchedCode = false;
    Array<String> arguments;
    String opened;

private:
    Allocator& allocator_;
};

// EditorFramework Warning을 센다: 실패 Warning(expected 앞부분)과 버린 알림(dropped 앞부분).
class AccessLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level != LogLevel::Warning || event.category != "EditorFramework") {
            return Result<void>::Success();
        }

        ++warnings;
        if (!failure.IsEmpty() &&
            event.message.StartsWith(failure, StringComparison::CaseSensitive)) {
            ++failures;
        }

        if (!dropped.IsEmpty() &&
            event.message.StartsWith(dropped, StringComparison::CaseSensitive)) {
            ++droppedNotices;
        }

        return Result<void>::Success();
    }

    StringView failure{};
    StringView dropped{};
    uint32 warnings = 0;
    uint32 failures = 0;
    uint32 droppedNotices = 0;
};

// 시험의 수동 로그 시스템이다.
struct AccessLogs {
    AccessLogs(StringView failure, StringView dropped) noexcept : logs(allocator, MakeConfig()) {
        sink.failure = failure;
        sink.dropped = dropped;
        started = logs.AddSink(sink) && logs.Start();
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    SystemAllocator allocator;
    AccessLogSink sink;
    LogSystem logs;
    bool started = false;
};

// SourceCodeAccessSettings를 등록한 config 문맥이다. 소멸 순서: 문맥 → Registry → 등록 → pool →
// 형식.
struct AccessConfig {
    explicit AccessConfig(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, SourceCodeAccessConfigContext, MakeOptions(names)) {
        REQUIRE(names.Initialize());
        REQUIRE(generated::EditorBackend::RegisterModuleTypes(registration));
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
        REQUIRE(config->RegisterSettings<SourceCodeAccessSettings>());
        REQUIRE(config->Sync());
    }

    ~AccessConfig() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    // 세션 층에 editor 값을 둔다(설정 화면에서 바꾼 것과 같다).
    void SetEditor(StringView value) noexcept {
        SystemAllocator allocator;
        StringBuilder<128> text(allocator);
        REQUIRE(text.TryAppendFormat(R"({{"SourceCodeAccess": {{"editor": "{}"}}}})", value));
        REQUIRE(config->AddLayerText(config::ConfigLayer::Session, "source-code-access-test",
                                     "Editor", "<source-code-access-test>", text.View()));
        REQUIRE(config->Sync());
    }

    static RegistryOptions MakeOptions(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
};

} // namespace

// 설정이 없으면 VS Code다: 프로젝트 폴더가 첫 인자이고 줄·열 0은 1이다. 폴더를 비우면 `-g`부터다.
TEST(SourceCodeAccess_VisualStudioCodeArguments) {
    SystemAllocator allocator;
    FakeSourceLauncher launcher(allocator);
    EditorNotifications notifications;
    SourceCodeAccess access(allocator, launcher, nullptr, notifications);
    REQUIRE(access.SetProjectDirectory(AccessTestProject));

    REQUIRE(access.OpenFileAtLine(AccessTestSource, 0, 0));
    const StringView first[] = {AccessTestProject, "-g", AccessTestFirstLocation};
    CHECK(launcher.LaunchedWith(first));

    REQUIRE(access.OpenFileAtLine(AccessTestSource, AccessTestLine, AccessTestColumn));
    const StringView located[] = {AccessTestProject, "-g", AccessTestLocation};
    CHECK(launcher.LaunchedWith(located));

    REQUIRE(access.SetProjectDirectory({}));
    REQUIRE(access.OpenFileAtLine(AccessTestSource, AccessTestLine, AccessTestColumn));
    const StringView bare[] = {"-g", AccessTestLocation};
    CHECK(launcher.LaunchedWith(bare));
    CHECK(launcher.finds == 3);
    CHECK(launcher.launches == 3);
    CHECK(launcher.defaultOpens == 0);
}

// 찾지 못하면 NotFound와 Warning·알림이다(다른 편집기로 넘어가지 않는다). 실행 실패는 그 원인이다.
TEST(SourceCodeAccess_FailuresWarnAndNotify) {
    SystemAllocator allocator;
    AccessLogs logs(AccessCodeNotFoundWarning, AccessCodeDroppedNotice);
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    FakeSourceLauncher launcher(allocator);
    EditorNotifications notifications;
    SourceCodeAccess access(allocator, launcher, nullptr, notifications);

    launcher.findError = ErrorCode::NotFound;
    CHECK(AccessErrorOf(access.OpenFileAtLine(AccessTestSource, AccessTestLine,
                                              AccessTestColumn)) == ErrorCode::NotFound);
    CHECK(launcher.launches == 0);
    CHECK(launcher.defaultOpens == 0);
    (void)logs.logs.Pump();
    CHECK(logs.sink.failures == 1);
    CHECK(logs.sink.droppedNotices == 1);
    // 원인 한 줄, Show Log 링크 없음(셸 밖), 버린 알림이다.
    CHECK(logs.sink.warnings == 3);

    launcher.findError = ErrorCode::None;
    launcher.launchError = ErrorCode::DependencyFailed;
    CHECK(AccessErrorOf(access.OpenFileAtLine(AccessTestSource, AccessTestLine,
                                              AccessTestColumn)) == ErrorCode::DependencyFailed);
    CHECK(launcher.launches == 1);
    (void)logs.logs.Pump();
    CHECK(logs.sink.failures == 1);
    CHECK(logs.sink.droppedNotices == 2);
    CHECK(logs.sink.warnings == 6);

    // 빈 경로는 실행기를 부르지 않는다.
    CHECK(AccessErrorOf(access.OpenFileAtLine({}, AccessTestLine, AccessTestColumn)) ==
          ErrorCode::InvalidArgument);
    CHECK(launcher.finds == 2);
    CHECK(launcher.launches == 1);
}

// 설정이 고른 편집기를 열 때마다 읽는다: 시스템 기본은 경로만 넘기고, Visual Studio는 아직
// Unsupported와 Warning·알림이다. 다시 VS Code로 바꾸면 다음 열기부터 VS Code다.
TEST(SourceCodeAccess_ReadsTheEditorSetting) {
    SystemAllocator allocator;
    AccessConfig settings(allocator);
    FakeSourceLauncher launcher(allocator);
    EditorNotifications notifications;
    SourceCodeAccess access(allocator, launcher, settings.config.Get(), notifications);

    settings.SetEditor("SystemDefault");
    REQUIRE(access.OpenFileAtLine(AccessTestSource, AccessTestLine, AccessTestColumn));
    CHECK(launcher.defaultOpens == 1);
    CHECK(launcher.opened.View() == AccessTestSource);
    CHECK(launcher.finds == 0);

    {
        AccessLogs logs({}, AccessStudioDroppedNotice);
        REQUIRE(logs.started);
        LogInstallScope installed(logs.logs);
        settings.SetEditor("VisualStudio");
        CHECK(AccessErrorOf(access.OpenFileAtLine(AccessTestSource, AccessTestLine,
                                                  AccessTestColumn)) == ErrorCode::Unsupported);
        (void)logs.logs.Pump();
        CHECK(logs.sink.droppedNotices == 1);
        CHECK(launcher.finds == 0);
        CHECK(launcher.launches == 0);
        CHECK(launcher.defaultOpens == 1);
    }

    settings.SetEditor("VisualStudioCode");
    REQUIRE(access.OpenFileAtLine(AccessTestSource, AccessTestLine, AccessTestColumn));
    const StringView bare[] = {"-g", AccessTestLocation};
    CHECK(launcher.LaunchedWith(bare));
}

// 시스템 기본 실패 알림의 편집기 이름이다.
TEST(SourceCodeAccess_DefaultAppFailureNamesTheDefaultApplication) {
    SystemAllocator allocator;
    AccessConfig settings(allocator);
    settings.SetEditor("SystemDefault");
    source_code::PlatformSourceCodeLauncher launcher(allocator);
    AccessLogs logs({}, AccessDefaultDroppedNotice);
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    EditorNotifications notifications;
    SourceCodeAccess access(allocator, launcher, settings.config.Get(), notifications);
    // 없는 파일이다(Windows NotFound, 그 밖 Unsupported — 어느 쪽이든 실패와 알림이다).
    CHECK(!access.OpenFileAtLine(AccessTestSource, AccessTestLine, AccessTestColumn));
    (void)logs.logs.Pump();
    CHECK(logs.sink.droppedNotices == 1);
}

// 이 기계의 실제 열기다(d1-D4): ROCKS_REAL_SOURCE_OPEN이 열 원천 파일의 절대 경로일 때만 돈다. 그
// 파일의 폴더를 프로젝트 폴더로 두고 3줄 5열로 연다. 창 화면은 사람이 아니라 실행한 쪽이 직접
// 확인해 32.122절에 기록한다.
TEST(SourceCodeAccess_RealOpen) {
    SystemAllocator allocator;
    StringBuilder<512> path(allocator);
    if (!test::ReadEnvironmentVariable(RealSourceOpenVariable, path) || path.View().IsEmpty()) {
        printf("NOTE SourceCodeAccess_RealOpen: %s is not set; the real open is skipped\n",
               RealSourceOpenVariable);
        return;
    }

    StringView folder;
    StringView name;
    const bool split = path.View().Split("/", folder, name, StringComparison::CaseSensitive,
                                         StringSearchDirection::FromEnd) ||
                       path.View().Split("\\", folder, name, StringComparison::CaseSensitive,
                                         StringSearchDirection::FromEnd);
    REQUIRE(split);
    source_code::PlatformSourceCodeLauncher launcher(allocator);
    EditorNotifications notifications;
    SourceCodeAccess access(allocator, launcher, nullptr, notifications);
    REQUIRE(access.SetProjectDirectory(folder));
    CHECK(access.OpenFileAtLine(path.View(), RealSourceOpenLine, RealSourceOpenColumn));
}

} // namespace source_code_access_tests_file
