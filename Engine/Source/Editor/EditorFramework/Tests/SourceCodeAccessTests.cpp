#include <EditorFramework/SourceCode/SourceCodeAccess.h>

#include <Base/InitializerList.h>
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
#include <Platform/Clock.h>
#include <Platform/Thread.h>
#include <SourceCodeAccess/SourceCodeLauncher.h>
#include <TestSupport/Environment.h>
#include <TestSupport/Test.h>

#include <cstdio>

// 셸 원천 열기 서비스 시험이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 d1-D2·d1-D4,
// 32.125절 d2-D2·d2-D3·d2-D4): 가짜 실행기로 원천 확인(없는 파일은 편집기를 부르지 않음), VS Code
// 인자(프로젝트 폴더 첫 인자, 줄·열 0 → 1), 찾지 못함·실행 실패의 Warning과 알림, 설정이 고른
// 시스템 기본·Visual Studio, Visual Studio의 실행 중 열기·띄우기(`/Edit`)·대기 열기(0.5 s 재시도,
// 30 s Warning, 새 열기가 바꿈, 재시도 실패 Warning), 부모 job Warning 한 번, 빈 경로를 본다. 붙지
// 않은 알림 서비스는 알림을 버리며 그 글을 Warning으로 남기므로 알림 글은 그 Warning으로 확인한다.
// 이 기계의 실제 열기는 ROCKS_REAL_SOURCE_OPEN·ROCKS_REAL_VISUAL_STUDIO_OPEN(열 원천 파일의 절대
// 경로)이 있을 때만 돈다.

namespace source_code_access_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

// 시험 원천 경로·프로젝트 폴더·VS Code와 Visual Studio 실행 파일이다.
constexpr StringView AccessTestSource = "C:/Game/Scripts/Main.spark";
constexpr StringView AccessTestOtherSource = "C:/Game/Scripts/Other.spark";
// `/Edit`로 넘기는 Windows 구분자 경로다.
constexpr StringView AccessTestWindowsSource = "C:\\Game\\Scripts\\Main.spark";
constexpr StringView AccessTestProject = "C:/Game";
constexpr StringView AccessTestCode = "C:/Tools/Code/Code.exe";
constexpr StringView AccessTestDevenv = "C:/Tools/VS/devenv.exe";
// 줄·열이 0일 때와 값이 있을 때의 VS Code 위치 인자다.
constexpr StringView AccessTestFirstLocation = "C:/Game/Scripts/Main.spark:1:1";
constexpr StringView AccessTestLocation = "C:/Game/Scripts/Main.spark:12:5";
constexpr uint32 AccessTestLine = 12;
constexpr uint32 AccessTestColumn = 5;
constexpr uint32 AccessTestOtherLine = 7;
constexpr uint32 AccessTestOtherColumn = 2;
// 대기 열기 시각이다(초 — 2진 소수로 정확히 나타나는 값).
constexpr double AccessTickStart = 10.0;
constexpr double AccessTickEarly = 10.25;
constexpr double AccessTickRetry = 10.5;
constexpr double AccessTickSecondRetry = 11.0;
constexpr double AccessTickBeforeTimeout = 39.5;
constexpr double AccessTickTimeout = 40.0;
constexpr double AccessTickAfterTimeout = 41.0;
// 실패 Warning과 버린 알림 Warning의 앞부분이다.
constexpr StringView AccessCodeNotFoundWarning =
    "Could not open C:/Game/Scripts/Main.spark in Visual Studio Code (NotFound)";
constexpr StringView AccessCodeDroppedNotice =
    "A notification was dropped (NotReady): Could not open C:/Game/Scripts/Main.spark in Visual "
    "Studio Code";
constexpr StringView AccessStudioNotFoundWarning =
    "Could not open C:/Game/Scripts/Main.spark in Visual Studio (NotFound)";
constexpr StringView AccessStudioDroppedNotice =
    "A notification was dropped (NotReady): Could not open C:/Game/Scripts/Main.spark in Visual "
    "Studio";
constexpr StringView AccessDefaultDroppedNotice =
    "A notification was dropped (NotReady): Could not open C:/Game/Scripts/Main.spark in the "
    "default application";
constexpr StringView AccessStudioTimeoutWarning =
    "Visual Studio did not become ready to move to line 12 of C:/Game/Scripts/Main.spark";
constexpr StringView AccessStudioRetryWarning =
    "Could not move to line 12 of C:/Game/Scripts/Main.spark in Visual Studio (DependencyFailed)";
constexpr StringView AccessStudioWithoutLineWarning =
    "Visual Studio opened C:/Game/Scripts/Main.spark but could not move to line 12";
constexpr StringView AccessJobWarning =
    "Visual Studio Code was started inside the editor's job and closes when that job ends";
// 실제 열기 시험의 환경 변수와 줄·열, Visual Studio를 기다리는 상한·간격이다.
constexpr const char* RealSourceOpenVariable = "ROCKS_REAL_SOURCE_OPEN";
constexpr const char* RealVisualStudioOpenVariable = "ROCKS_REAL_VISUAL_STUDIO_OPEN";
constexpr uint32 RealSourceOpenLine = 3;
constexpr uint32 RealSourceOpenColumn = 5;
constexpr double RealVisualStudioWaitSeconds = 60.0;
constexpr uint32 RealVisualStudioPollMilliseconds = 100;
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
        : arguments(allocator), executable(allocator), opened(allocator), runningPath(allocator),
          allocator_(allocator) {
    }

    Result<void> CheckSourceFile(StringView path) noexcept override {
        (void)path;
        ++checks;
        return checkError == ErrorCode::None ? Result<void>::Success()
                                             : Result<void>::Failure(checkError);
    }

    Result<void> FindVisualStudioCode(String& found) noexcept override {
        ++finds;
        if (findError != ErrorCode::None) {
            return Result<void>::Failure(findError);
        }

        return found.TryAssign(AccessTestCode);
    }

    Result<void> FindVisualStudio(String& devenv) noexcept override {
        ++studioFinds;
        if (studioFindError != ErrorCode::None) {
            return Result<void>::Failure(studioFindError);
        }

        return devenv.TryAssign(AccessTestDevenv);
    }

    Result<source_code::VisualStudioOpen>
    OpenInRunningVisualStudio(StringView path, uint32 line, uint32 column) noexcept override {
        ++runningOpens;
        runningLine = line;
        runningColumn = column;
        if (auto kept = runningPath.TryAssign(path); !kept) {
            return Result<source_code::VisualStudioOpen>::Failure(kept.Error());
        }

        if (runningError != ErrorCode::None) {
            return Result<source_code::VisualStudioOpen>::Failure(runningError);
        }

        return Result<source_code::VisualStudioOpen>::Success(running);
    }

    Result<source_code::SourceLaunch> Launch(StringView launchedExecutable,
                                             Span<const StringView> launched) noexcept override {
        ++launches;
        arguments.Clear();
        if (auto kept = executable.TryAssign(launchedExecutable); !kept) {
            return Result<source_code::SourceLaunch>::Failure(kept.Error());
        }

        for (StringView argument : launched) {
            String copy(allocator_);
            if (auto kept = copy.TryAssign(argument); !kept) {
                return Result<source_code::SourceLaunch>::Failure(kept.Error());
            }

            if (auto kept = arguments.TryPushBack(Move(copy)); !kept) {
                return Result<source_code::SourceLaunch>::Failure(kept.Error());
            }
        }

        if (launchError != ErrorCode::None) {
            return Result<source_code::SourceLaunch>::Failure(launchError);
        }

        return Result<source_code::SourceLaunch>::Success(
            {.boundToParentJob = launchBoundToParentJob});
    }

    Result<void> OpenWithDefaultApp(StringView path) noexcept override {
        ++defaultOpens;
        return opened.TryAssign(path);
    }

    // 마지막 Launch가 expectedExecutable을 expected 인자로 띄웠는지다.
    bool LaunchedWith(StringView expectedExecutable,
                      Span<const StringView> expected) const noexcept {
        if (executable.View() != expectedExecutable || arguments.Size() != expected.Size()) {
            return false;
        }

        for (usize index = 0; index < expected.Size(); ++index) {
            if (arguments[index].View() != expected[index]) {
                return false;
            }
        }

        return true;
    }

    ErrorCode checkError = ErrorCode::None;
    ErrorCode findError = ErrorCode::None;
    ErrorCode studioFindError = ErrorCode::None;
    ErrorCode runningError = ErrorCode::None;
    ErrorCode launchError = ErrorCode::None;
    source_code::VisualStudioOpen running = source_code::VisualStudioOpen::Opened;
    bool launchBoundToParentJob = false;
    uint32 checks = 0;
    uint32 finds = 0;
    uint32 studioFinds = 0;
    uint32 runningOpens = 0;
    uint32 launches = 0;
    uint32 defaultOpens = 0;
    uint32 runningLine = 0;
    uint32 runningColumn = 0;
    Array<String> arguments;
    String executable;
    String opened;
    String runningPath;

private:
    Allocator& allocator_;
};

// EditorFramework Warning을 센다: 실패 Warning(failure 앞부분)과 버린 알림(dropped 앞부분).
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

// 설정을 Visual Studio로 둔 서비스와 가짜 실행기다.
struct StudioAccess {
    explicit StudioAccess(Allocator& allocator) noexcept
        : settings(allocator), launcher(allocator),
          access(allocator, launcher, settings.config.Get(), notifications) {
        settings.SetEditor("VisualStudio");
    }

    AccessConfig settings;
    FakeSourceLauncher launcher;
    EditorNotifications notifications;
    SourceCodeAccess access;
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
    CHECK(launcher.LaunchedWith(AccessTestCode, first));

    REQUIRE(access.OpenFileAtLine(AccessTestSource, AccessTestLine, AccessTestColumn));
    const StringView located[] = {AccessTestProject, "-g", AccessTestLocation};
    CHECK(launcher.LaunchedWith(AccessTestCode, located));

    REQUIRE(access.SetProjectDirectory({}));
    REQUIRE(access.OpenFileAtLine(AccessTestSource, AccessTestLine, AccessTestColumn));
    const StringView bare[] = {"-g", AccessTestLocation};
    CHECK(launcher.LaunchedWith(AccessTestCode, bare));
    CHECK(launcher.checks == 3);
    CHECK(launcher.finds == 3);
    CHECK(launcher.launches == 3);
    CHECK(launcher.defaultOpens == 0);
    CHECK(!access.HasPendingOpen());
}

// 확장이 받는 주소는 OS가 넘기는 것과 같은 인자로 연다. 설정한 편집기와 상관없다.
TEST(SourceCodeAccess_VisualStudioCodeUrl) {
    constexpr StringView Url = "vscode://rocks.sparks/levelScript/addReference?%7B%7D";
    SystemAllocator allocator;
    FakeSourceLauncher launcher(allocator);
    EditorNotifications notifications;
    SourceCodeAccess access(allocator, launcher, nullptr, notifications);
    REQUIRE(access.SetProjectDirectory(AccessTestProject));
    CHECK(access.ProjectDirectory() == AccessTestProject);
    CHECK(access.Editor() == SourceCodeEditor::VisualStudioCode);

    REQUIRE(access.OpenVisualStudioCodeUrl(Url, AccessTestSource));
    const StringView opened[] = {"--open-url", "--", Url};
    CHECK(launcher.LaunchedWith(AccessTestCode, opened));
    CHECK(launcher.checks == 1);

    // 다른 주소와 빈 경로는 실행기를 부르지 않는다.
    for (const StringView url : {StringView("https://example.com"), StringView("--wait")}) {
        CHECK(AccessErrorOf(access.OpenVisualStudioCodeUrl(url, AccessTestSource)) ==
              ErrorCode::InvalidArgument);
    }

    CHECK(AccessErrorOf(access.OpenVisualStudioCodeUrl(Url, {})) == ErrorCode::InvalidArgument);
    CHECK(launcher.checks == 1);
    CHECK(launcher.launches == 1);

    // 없는 원천이면 띄우지 않고, 찾지 못함은 그 원인이다.
    launcher.checkError = ErrorCode::NotFound;
    CHECK(AccessErrorOf(access.OpenVisualStudioCodeUrl(Url, AccessTestSource)) ==
          ErrorCode::NotFound);
    launcher.checkError = ErrorCode::None;
    launcher.findError = ErrorCode::NotFound;
    CHECK(AccessErrorOf(access.OpenVisualStudioCodeUrl(Url, AccessTestSource)) ==
          ErrorCode::NotFound);
    CHECK(launcher.launches == 1);
}

// 찾지 못하면 NotFound와 Warning·알림이다(다른 편집기로 넘어가지 않는다). 실행 실패는 그 원인이다.
// 없는 원천은 편집기를 부르지 않는다(d1 리뷰 S1).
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

    // 없는 원천은 찾기·띄우기 전에 NotFound다.
    launcher.launchError = ErrorCode::None;
    launcher.checkError = ErrorCode::NotFound;
    CHECK(AccessErrorOf(access.OpenFileAtLine(AccessTestSource, AccessTestLine,
                                              AccessTestColumn)) == ErrorCode::NotFound);
    CHECK(launcher.finds == 2);
    CHECK(launcher.launches == 1);
    (void)logs.logs.Pump();
    CHECK(logs.sink.failures == 2);
    CHECK(logs.sink.droppedNotices == 3);
    CHECK(logs.sink.warnings == 9);

    // 빈 경로는 실행기를 부르지 않는다.
    CHECK(AccessErrorOf(access.OpenFileAtLine({}, AccessTestLine, AccessTestColumn)) ==
          ErrorCode::InvalidArgument);
    CHECK(launcher.checks == 3);
    CHECK(launcher.finds == 2);
    CHECK(launcher.launches == 1);
}

// 설정이 고른 편집기를 열 때마다 읽는다: 시스템 기본은 경로만 넘기고, Visual Studio는 실행 중
// 인스턴스에 맡긴다. 다시 VS Code로 바꾸면 다음 열기부터 VS Code다.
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

    settings.SetEditor("VisualStudio");
    REQUIRE(access.OpenFileAtLine(AccessTestSource, AccessTestLine, AccessTestColumn));
    CHECK(launcher.runningOpens == 1);
    CHECK(launcher.finds == 0);
    CHECK(launcher.launches == 0);
    CHECK(launcher.defaultOpens == 1);

    settings.SetEditor("VisualStudioCode");
    REQUIRE(access.OpenFileAtLine(AccessTestSource, AccessTestLine, AccessTestColumn));
    const StringView bare[] = {"-g", AccessTestLocation};
    CHECK(launcher.LaunchedWith(AccessTestCode, bare));
}

// 실행 중 Visual Studio가 열면 끝이다(줄·열 0은 1). 인스턴스가 없으면 찾아 `/Edit <경로>`로 띄우고
// 대기 열기를 둔다.
TEST(SourceCodeAccess_VisualStudioRunningAndLaunched) {
    SystemAllocator allocator;
    StudioAccess studio(allocator);
    FakeSourceLauncher& launcher = studio.launcher;

    REQUIRE(studio.access.OpenFileAtLine(AccessTestSource, 0, 0));
    CHECK(launcher.runningOpens == 1);
    CHECK(launcher.runningPath.View() == AccessTestSource);
    CHECK(launcher.runningLine == 1);
    CHECK(launcher.runningColumn == 1);
    CHECK(launcher.studioFinds == 0);
    CHECK(!studio.access.HasPendingOpen());

    launcher.running = source_code::VisualStudioOpen::NoInstance;
    REQUIRE(studio.access.OpenFileAtLine(AccessTestSource, AccessTestLine, AccessTestColumn));
    CHECK(launcher.runningOpens == 2);
    CHECK(launcher.studioFinds == 1);
    const StringView edit[] = {"/Edit", AccessTestWindowsSource};
    CHECK(launcher.LaunchedWith(AccessTestDevenv, edit));
    CHECK(studio.access.HasPendingOpen());
    CHECK(launcher.finds == 0);
}

// 대기 열기는 열기 뒤 첫 Tick에서 시각을 잡고, 그 뒤 0.5 s마다 다시 해 본다. 띄운 Visual Studio가
// ROT에 오르기 전(NoInstance)과 바쁨(Busy)은 기다림을 잇고, 열리면 멈춘다.
TEST(SourceCodeAccess_VisualStudioPendingRetries) {
    SystemAllocator allocator;
    StudioAccess studio(allocator);
    FakeSourceLauncher& launcher = studio.launcher;
    launcher.running = source_code::VisualStudioOpen::Busy;
    REQUIRE(studio.access.OpenFileAtLine(AccessTestSource, AccessTestLine, AccessTestColumn));
    CHECK(studio.access.HasPendingOpen());
    CHECK(launcher.runningOpens == 1);
    CHECK(launcher.studioFinds == 0);

    studio.access.Tick(AccessTickStart);
    CHECK(launcher.runningOpens == 1);
    studio.access.Tick(AccessTickEarly);
    CHECK(launcher.runningOpens == 1);
    launcher.running = source_code::VisualStudioOpen::NoInstance;
    studio.access.Tick(AccessTickRetry);
    CHECK(launcher.runningOpens == 2);
    CHECK(launcher.runningLine == AccessTestLine);
    CHECK(launcher.runningColumn == AccessTestColumn);
    CHECK(studio.access.HasPendingOpen());
    // NoInstance는 Tick에서 다시 띄우지 않는다(이미 띄웠거나 바쁜 것을 기다린다).
    CHECK(launcher.studioFinds == 0);
    CHECK(launcher.launches == 0);

    launcher.running = source_code::VisualStudioOpen::Opened;
    studio.access.Tick(AccessTickSecondRetry);
    CHECK(launcher.runningOpens == 3);
    CHECK(!studio.access.HasPendingOpen());
    studio.access.Tick(AccessTickTimeout);
    CHECK(launcher.runningOpens == 3);
}

// 시작에서 30 s가 지나면 Warning 한 번을 남기고 지운다(알림은 없다).
TEST(SourceCodeAccess_VisualStudioPendingTimesOut) {
    SystemAllocator allocator;
    AccessLogs logs(AccessStudioTimeoutWarning, AccessStudioDroppedNotice);
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    StudioAccess studio(allocator);
    FakeSourceLauncher& launcher = studio.launcher;
    launcher.running = source_code::VisualStudioOpen::Busy;
    REQUIRE(studio.access.OpenFileAtLine(AccessTestSource, AccessTestLine, AccessTestColumn));
    studio.access.Tick(AccessTickStart);
    studio.access.Tick(AccessTickBeforeTimeout);
    CHECK(studio.access.HasPendingOpen());
    const uint32 attempts = launcher.runningOpens;
    studio.access.Tick(AccessTickTimeout);
    CHECK(!studio.access.HasPendingOpen());
    CHECK(launcher.runningOpens == attempts);
    studio.access.Tick(AccessTickAfterTimeout);
    (void)logs.logs.Pump();
    CHECK(logs.sink.failures == 1);
    CHECK(logs.sink.droppedNotices == 0);
    CHECK(logs.sink.warnings == 1);
}

// 파일은 열렸지만 줄 이동이 실패하면 바로 열기와 재시도 모두 Warning 한 번을 남기고 끝낸다(알림·
// 대기 없음 — d2 리뷰 S1).
TEST(SourceCodeAccess_VisualStudioOpenedWithoutLine) {
    SystemAllocator allocator;
    AccessLogs logs(AccessStudioWithoutLineWarning, AccessStudioDroppedNotice);
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    StudioAccess studio(allocator);
    FakeSourceLauncher& launcher = studio.launcher;
    launcher.running = source_code::VisualStudioOpen::OpenedWithoutLine;
    REQUIRE(studio.access.OpenFileAtLine(AccessTestSource, AccessTestLine, AccessTestColumn));
    CHECK(!studio.access.HasPendingOpen());
    CHECK(launcher.studioFinds == 0);

    launcher.running = source_code::VisualStudioOpen::Busy;
    REQUIRE(studio.access.OpenFileAtLine(AccessTestSource, AccessTestLine, AccessTestColumn));
    studio.access.Tick(AccessTickStart);
    launcher.running = source_code::VisualStudioOpen::OpenedWithoutLine;
    studio.access.Tick(AccessTickRetry);
    CHECK(!studio.access.HasPendingOpen());
    CHECK(launcher.runningOpens == 3);
    (void)logs.logs.Pump();
    CHECK(logs.sink.failures == 2);
    CHECK(logs.sink.droppedNotices == 0);
    CHECK(logs.sink.warnings == 2);
}

// 새 열기가 앞의 대기 열기를 바꾼다: 다음 재시도는 새 경로·줄·열이다.
TEST(SourceCodeAccess_NewOpenReplacesThePendingOne) {
    SystemAllocator allocator;
    StudioAccess studio(allocator);
    FakeSourceLauncher& launcher = studio.launcher;
    launcher.running = source_code::VisualStudioOpen::Busy;
    REQUIRE(studio.access.OpenFileAtLine(AccessTestSource, AccessTestLine, AccessTestColumn));
    studio.access.Tick(AccessTickStart);
    REQUIRE(studio.access.OpenFileAtLine(AccessTestOtherSource, AccessTestOtherLine,
                                         AccessTestOtherColumn));
    // 새 열기는 시각을 다시 잡는다(바로 다음 Tick은 부르지 않는다).
    studio.access.Tick(AccessTickRetry);
    CHECK(launcher.runningOpens == 2);
    studio.access.Tick(AccessTickSecondRetry);
    CHECK(launcher.runningOpens == 3);
    CHECK(launcher.runningPath.View() == AccessTestOtherSource);
    CHECK(launcher.runningLine == AccessTestOtherLine);
    CHECK(launcher.runningColumn == AccessTestOtherColumn);

    // 바로 열린 새 열기도 대기를 지운다.
    launcher.running = source_code::VisualStudioOpen::Opened;
    REQUIRE(studio.access.OpenFileAtLine(AccessTestSource, AccessTestLine, AccessTestColumn));
    CHECK(!studio.access.HasPendingOpen());
}

// 찾기 실패는 Warning·알림이고 대기 열기를 두지 않는다. 재시도의 실행기 실패는 Warning만 남기고
// 지운다.
TEST(SourceCodeAccess_VisualStudioFailures) {
    SystemAllocator allocator;
    StudioAccess studio(allocator);
    FakeSourceLauncher& launcher = studio.launcher;
    {
        AccessLogs logs(AccessStudioNotFoundWarning, AccessStudioDroppedNotice);
        REQUIRE(logs.started);
        LogInstallScope installed(logs.logs);
        launcher.running = source_code::VisualStudioOpen::NoInstance;
        launcher.studioFindError = ErrorCode::NotFound;
        CHECK(AccessErrorOf(studio.access.OpenFileAtLine(AccessTestSource, AccessTestLine,
                                                         AccessTestColumn)) == ErrorCode::NotFound);
        CHECK(launcher.launches == 0);
        CHECK(!studio.access.HasPendingOpen());
        (void)logs.logs.Pump();
        CHECK(logs.sink.failures == 1);
        CHECK(logs.sink.droppedNotices == 1);
    }

    AccessLogs logs(AccessStudioRetryWarning, AccessStudioDroppedNotice);
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    launcher.running = source_code::VisualStudioOpen::Busy;
    REQUIRE(studio.access.OpenFileAtLine(AccessTestSource, AccessTestLine, AccessTestColumn));
    studio.access.Tick(AccessTickStart);
    launcher.runningError = ErrorCode::DependencyFailed;
    studio.access.Tick(AccessTickRetry);
    CHECK(!studio.access.HasPendingOpen());
    (void)logs.logs.Pump();
    CHECK(logs.sink.failures == 1);
    CHECK(logs.sink.droppedNotices == 0);
    CHECK(logs.sink.warnings == 1);
}

// 부모 job에 묶인 실행은 셸 수명에 한 번 Warning이다(d1 리뷰 S2).
TEST(SourceCodeAccess_JobBoundLaunchWarnsOnce) {
    SystemAllocator allocator;
    AccessLogs logs(AccessJobWarning, {});
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    FakeSourceLauncher launcher(allocator);
    launcher.launchBoundToParentJob = true;
    EditorNotifications notifications;
    SourceCodeAccess access(allocator, launcher, nullptr, notifications);
    REQUIRE(access.OpenFileAtLine(AccessTestSource, AccessTestLine, AccessTestColumn));
    REQUIRE(access.OpenFileAtLine(AccessTestSource, AccessTestLine, AccessTestColumn));
    CHECK(launcher.launches == 2);
    (void)logs.logs.Pump();
    CHECK(logs.sink.failures == 1);
    CHECK(logs.sink.warnings == 1);
}

// 시스템 기본 실패 알림의 편집기 이름이다(없는 원천은 확인에서 NotFound).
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
    CHECK(AccessErrorOf(access.OpenFileAtLine(AccessTestSource, AccessTestLine,
                                              AccessTestColumn)) == ErrorCode::NotFound);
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

// 이 기계의 Visual Studio 실제 열기다(d2-D3): ROCKS_REAL_VISUAL_STUDIO_OPEN이 열 원천 파일의 절대
// 경로일 때만 돈다. 3줄 5열로 열고 대기 열기가 끝날 때까지(최대 60 s) 셸처럼 Tick을 돌린다. 실행
// 중 인스턴스와 새 인스턴스 두 경우의 창 화면은 실행한 쪽이 직접 확인해 32.125절에 기록한다.
TEST(SourceCodeAccess_RealVisualStudioOpen) {
    SystemAllocator allocator;
    StringBuilder<512> path(allocator);
    if (!test::ReadEnvironmentVariable(RealVisualStudioOpenVariable, path) ||
        path.View().IsEmpty()) {
        printf("NOTE SourceCodeAccess_RealVisualStudioOpen: %s is not set; the real open is "
               "skipped\n",
               RealVisualStudioOpenVariable);
        return;
    }

    // 줄 이동 실패(OpenedWithoutLine)·재시도 실패·시간 초과는 모두 Warning이다. 하나도 없어야 한다.
    AccessLogs logs{StringView(), StringView()};
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    AccessConfig settings(allocator);
    settings.SetEditor("VisualStudio");
    source_code::PlatformSourceCodeLauncher launcher(allocator);
    EditorNotifications notifications;
    SourceCodeAccess access(allocator, launcher, settings.config.Get(), notifications);
    REQUIRE(access.OpenFileAtLine(path.View(), RealSourceOpenLine, RealSourceOpenColumn));
    const auto seconds = []() noexcept {
        return static_cast<double>(platform::MonotonicTicks()) /
               static_cast<double>(platform::MonotonicTickFrequency());
    };
    const double start = seconds();
    while (access.HasPendingOpen() && seconds() - start < RealVisualStudioWaitSeconds) {
        access.Tick(seconds());
        platform::SleepFor(RealVisualStudioPollMilliseconds);
    }

    (void)logs.logs.Pump();
    printf("NOTE SourceCodeAccess_RealVisualStudioOpen: %s after %.1f s, %u warnings\n",
           access.HasPendingOpen() ? "still pending" : "settled", seconds() - start,
           logs.sink.warnings);
    CHECK(!access.HasPendingOpen());
    CHECK(logs.sink.warnings == 0);
}

} // namespace source_code_access_tests_file
