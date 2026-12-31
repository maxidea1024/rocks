#include "ArgumentMatch.h"
#include "AutoLoadChoice.h"
#include "BuildIdentity.h"
#include "LaunchStages.h"
#include "PluginExclusion.h"
#include "TerminationRequest.h"

#include <Base/Compiler.h>
#include <Base/PlacementNew.h>
#include <Base/TypeTraits.h>
#include <Core/App/ProcessCommandLine.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Error.h>
#include <Core/Memory/BinnedAllocator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Launch/Application.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ProjectManifestPluginCheck.h>
#include <Platform/Atomics.h>
#include <Platform/CrashReporting.h>
#include <Platform/Fatal.h>
#include <Platform/DynamicLibrary.h>
#include <Platform/Memory.h>
#include <Platform/Process.h>
#include <Platform/ProcessEntry.h>
#include <Projects/AutoLoadProject.h>
#include <Projects/EnabledPluginSet.h>
#include <Projects/EngineDirectory.h>
#include <Projects/ModuleDescriptor.h>
#include <Projects/PluginCatalog.h>
#include <Projects/PluginDescriptor.h>
#include <Projects/PluginReference.h>
#include <Projects/PluginResolveContext.h>
#include <Projects/ProjectDescriptor.h>
#include <Projects/ProjectLocation.h>

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

namespace rocks::launch {

namespace {

inline constexpr LogCategory LogLaunch{"Launch"};

// 기본 크래시 폴더 뿌리다(platform 기본값과 같다). 설정이 폴더를 지웠을 때 되돌릴 값이다.
constexpr char DefaultCrashDirectory[] = "Saved/Crashes";

// 명령줄 캡처 실패 줄의 칸이다(원인 이름과 상한 숫자를 담는다).
constexpr usize DiagnosticLineBytes = 256;

// 정리 뒤 lease가 남은 모듈을 이름까지 기록하는 상한이다(넘는 모듈은 수만 기록한다).
constexpr usize MaxLeaseReportNames = 16;

// 프로젝트 manifest가 있는 게임 Editor 빌드 출력 폴더 이름의 조각이다(Docs/Design/RocksStrata
// 30.4절 6 — 빌드 CLI GameProjectLayout과 같은 `<호스트>-<타깃 소문자>-<구성 소문자>`). 프로젝트를
// 여는 앱(Strata)은 Windows·macOS 데스크톱에만 있다.
constexpr StringView ProjectBuildHost = ROCKS_PLATFORM_WINDOWS ? "windows" : "macos";
constexpr StringView ProjectBuildConfiguration = ROCKS_BUILD_DEBUG         ? "debug"
                                                 : ROCKS_BUILD_DEVELOPMENT ? "development"
                                                                           : "release";
constexpr StringView ProjectEditorTargetSuffix = "editor";

// 연 프로젝트의 플러그인 해석 문맥이다(Docs/Design/RocksStrata 30.4절 5 ST7b2d): Editor 타깃,
// 호스트 플랫폼, 이 빌드의 구성(Asan·Coverage는 ROCKS_BUILD_DEBUG라 Debug). Editor 타깃 이름은
// `<프로젝트>Editor`다(STD121).
constexpr PluginResolveContext ProjectPluginContext =
    MakePluginContext(DescriptorTargetType::Editor);
constexpr StringView ProjectEditorTargetName = "Editor";
// 엔진·프로젝트 플러그인 폴더 이름과 엔진 폴더 경로 칸이다.
constexpr StringView PluginsFolder = "/Plugins";
constexpr usize EngineDirectoryBytes = 4096;

// 붙일 프로젝트 manifest의 플러그인을 기술자로 다시 풀어 대조한다(30.4절 5 ST7b2d). manifest
// targetPlugins는 빌드가 조건을 평가한 값이므로 조건 없는 참조다. 해석 실패면 그 문구, 모듈 있는 켠
// 플러그인과 manifest plugins가 다르면 차이 문구로 거부한다.
class DescriptorPluginCheck final : public ProjectManifestPluginCheck {
public:
    DescriptorPluginCheck(Allocator& allocator, StringView targetName,
                          const ProjectDescriptor& project, const PluginCatalog& catalog) noexcept
        : allocator_(allocator), targetName_(targetName), project_(project), catalog_(catalog) {
    }

    StringView Check(const ProjectManifestPlugins& plugins) noexcept override {
        Array<PluginReference> references(allocator_);
        if (!references.TryReserve(plugins.targetPluginNames.Size())) {
            return "Out of memory while checking the project plugins";
        }

        for (usize index = 0; index < plugins.targetPluginNames.Size(); ++index) {
            (void)references.TryPushBack(
                PluginReference{.name = plugins.targetPluginNames[index],
                                .enabled = plugins.targetPluginEnabled[index],
                                .targets = DescriptorValueSet{},
                                .platforms = DescriptorValueSet{},
                                .configurations = DescriptorValueSet{}});
        }

        if (!enabled_.TryResolve(ProjectPluginContext, targetName_,
                                 Span<const PluginReference>(references.Data(), references.Size()),
                                 project_, catalog_)) {
            return enabled_.ErrorText();
        }

        return enabled_.DescribeDifference(plugins.plugins, PluginDifference::Exact,
                                           Span<char>(reason_));
    }

    // 타깃 참조까지 넣어 푼 켠 플러그인이다(Check가 통과한 뒤에 쓴다).
    const EnabledPluginSet& Enabled() const noexcept {
        return enabled_;
    }

private:
    Allocator& allocator_;
    StringView targetName_;
    const ProjectDescriptor& project_;
    const PluginCatalog& catalog_;
    EnabledPluginSet enabled_;
    char reason_[EnabledPluginSet::ErrorTextBytes]{};
};

// report 문자 칸에 text를 쓴다(넘치면 자르고 truncated를 켠다).
template <usize Capacity>
void SetReportText(ModuleLoadReport& report, char (&field)[Capacity], StringView text) noexcept {
    FixedStringBuilder builder{Span<char>(field)};
    builder.Clear();
    (void)builder.TryAppend(text);
    if (builder.Truncated()) {
        report.truncated = true;
    }
}

#if !ROCKS_MONOLITHIC
// Modular 진입의 manifest 경로 칸과 실패 줄 칸이다(실행 파일 경로 + manifest 이름, report 문구를
// 담는다).
constexpr usize ModularPathBytes = 4096;
constexpr usize ModularDiagnosticBytes = 1024;
// Modular 시동 크래시 수집의 프로그램 이름 칸과, 실행 파일 이름을 쓸 수 없을 때의 이름이다.
constexpr usize BootstrapProgramBytes = 64;
constexpr char BootstrapProgramName[] = "ModularLaunch";
#endif

constinit uint32 terminationRequested = 0;

void OnTerminationRequest() noexcept {
    RequestTermination();
}

// 로그를 시작하기 전(또는 시작하지 못한) 단계의 진단은 stderr에 바로 쓴다.
void WriteText(const char* text) noexcept {
    usize length = 0;
    while (text[length] != '\0') {
        ++length;
    }

    platform::WriteDiagnostic(text, length);
}

void WriteLine(const char* text) noexcept {
    WriteText(text);
    platform::WriteDiagnostic("\n", 1);
}

bool SameText(const char* left, const char* right) noexcept {
    if (left == nullptr || right == nullptr) {
        return left == right;
    }

    return platform::CStringEquals(left, right);
}

bool SuppressesDialogs(ApplicationKind kind, const ApplicationSettings& settings) noexcept {
    return kind == ApplicationKind::TestRunner || settings.suppressSystemErrorDialogs;
}

// 크래시 수집 설정 칸(폴더 제외)을 source에서 target으로 옮긴다. 새 설정을 쓸 수 없을 때 이전
// 설정으로 되돌린다.
void CopyCrashInstallation(const ApplicationSettings& source,
                           ApplicationSettings& target) noexcept {
    target.crashReporting = source.crashReporting;
    target.dumpDetail = source.dumpDetail;
    target.helperDumpDeadlineMilliseconds = source.helperDumpDeadlineMilliseconds;
    target.crashCallbackBudgetMilliseconds = source.crashCallbackBudgetMilliseconds;
    target.crashCaptureTimeoutMilliseconds = source.crashCaptureTimeoutMilliseconds;
    target.inProcessDumpTimeoutMilliseconds = source.inProcessDumpTimeoutMilliseconds;
    target.concurrentCrashGraceMilliseconds = source.concurrentCrashGraceMilliseconds;
    target.reportWhenDebuggerAttached = source.reportWhenDebuggerAttached;
    target.captureHeapCorruption = source.captureHeapCorruption;
    target.crashHelperPath = source.crashHelperPath;
}

// 0이 아니면 그 값, 0이면 기본값이다.
uint32 OrDefault(uint32 value, uint32 fallback) noexcept {
    return value != 0 ? value : fallback;
}

} // namespace

// RunApplication의 상태와 단계다. ApplicationContext의 private 칸을 채운다.
class ApplicationRunner {
public:
    ApplicationRunner(const ApplicationDescription& description, int argc, wchar_t** wide,
                      char** narrow, bool embedded, ModuleLoader* preloaded,
                      const char* manifestName) noexcept
        : description_(description), argc_(argc), wide_(wide), narrow_(narrow), embedded_(embedded),
          settings_(description.settings), projectDirectory_(allocator_), projectName_(allocator_),
          projectManifest_(allocator_), projectTarget_(allocator_), projectExpected_(allocator_),
          preloaded_(preloaded), manifestName_(manifestName) {
    }

    int Run() noexcept;

    void MarkStage(platform::RunPhase phase, const char* name) noexcept {
        platform::SetRunPhase(phase, name);
    }

private:
    static constexpr usize StageCount = 7;

    // 보호 프레임 안의 본문이다(인라인되지 않는 별도 함수, D34).
    static int GuardedStages(void* context) noexcept;
    // 돌아오지 못하는 메인 스레드 호스트(iOS)가 본문이 끝난 뒤 메인 스레드에서 부른다. 호스트 뒤에
    // 하던 정리(남은 단계 정리·크래시 수집 떼기)를 하고 종료 코드로 프로세스를 끝낸다.
    [[noreturn]] static void FinishFromHost(int exitCode) noexcept;
    // 호스트 본문을 돌리는 실행 상태다(FinishFromHost가 찾는다). 프로세스에 하나다.
    static ApplicationRunner* hostedRunner_;
    static int RunBody(ApplicationRunner& runner) noexcept;
    // 본문(description_.run)이다. 메인 스레드 호스트가 다른 스레드에서 부를 수 있게 void* 모양이다.
    static int RunDescription(void* context) noexcept;
    // 메인 스레드 호스트가 만든 본문 스레드에서 모듈을 시작하고 본문을 돌고 모듈을 내린다(로더
    // 스레드만 단계를 시작한다). Monolithic은 로더를 그 스레드가 만들고, Modular는 진입이 만든
    // 로더를 넘겨받는다(ModuleLoader::AdoptCurrentThread).
    static int RunHostedDescription(void* context) noexcept;
    // 본문을 메인 스레드 호스트가 만든 다른 스레드에서 도는지다.
    bool Hosted() const noexcept {
        return !embedded_ && settings_.mainThreadHost != nullptr && !onHostThread_;
    }

    static bool StartCommandLine(ApplicationRunner& runner) noexcept;
    static bool StartSettings(ApplicationRunner& runner) noexcept;
    static bool StartTerminationRequests(ApplicationRunner& runner) noexcept;
    static void StopTerminationRequests(ApplicationRunner& runner) noexcept;
    static bool StartDefaultAllocator(ApplicationRunner& runner) noexcept;
    static void StopDefaultAllocator(ApplicationRunner& runner) noexcept;
    static bool StartToolLog(ApplicationRunner& runner) noexcept;
    static void StopToolLog(ApplicationRunner& runner) noexcept;
    static bool StartProject(ApplicationRunner& runner) noexcept;
    // 자동 로드 파일이 가리키는 프로젝트로 연다(위치 인자가 없을 때 — 실패해도 프로젝트 없이 간다).
    static void StartAutoLoadProject(ApplicationRunner& runner) noexcept;
    // argument(폴더·기술자)로 프로젝트 칸을 채운다. 실패하면 Error를 남기고 거짓이다.
    static bool OpenProject(ApplicationRunner& runner, StringView argument) noexcept;
    static void StopProject(ApplicationRunner& runner) noexcept;
    static bool StartModules(ApplicationRunner& runner) noexcept;
    static void StopModules(ApplicationRunner& runner) noexcept;
    // 연 프로젝트의 manifest를 loader에 붙이고 project_에 결과를 싣는다(부트 단계 전).
    void AttachProject(ModuleLoader& loader) noexcept;
    // 모듈 없는 프로젝트의 모듈 있는 엔진 플러그인이 실행 파일 manifest plugins에 모두 있는지
    // 본다(30.4절 5 ST7b2d). 빠지면 project_가 Failed다.
    void CheckEnginePlugins(const ModuleLoader& loader) noexcept;
    // 연 프로젝트가 켜지 않은 엔진 플러그인의 모듈을 로더 테이블에서 뺀다(Docs/Design/BuildTargets
    // 3.13절). 실패하면 그 모듈이 남은 채로 계속한다.
    void ExcludeDisabledPlugins(ModuleLoader& loader, const EnabledPluginSet& enabled) noexcept;
    // 프로젝트 모듈을 싣지 못한 결과(report)를 project_에 싣고 Warning 한 줄을 남긴다.
    void FailProjectModules(const ModuleLoadReport& report) noexcept;

    // 프로세스 모듈 로더다(Modular 진입이 만든 것 또는 Monolithic에서 만든 것, 없으면 nullptr).
    ModuleLoader* Loader() noexcept {
        return preloaded_ != nullptr ? preloaded_ : modules_.Get();
    }

    // 범용 할당자다(Binned가 아니면 SystemAllocator).
    Allocator& DefaultAllocatorObject() noexcept {
        return binned_ != nullptr ? static_cast<Allocator&>(*binned_) : allocator_;
    }

    platform::CrashReportingOptions
    MakeCrashOptions(const ApplicationSettings& settings) const noexcept;
    bool SameCrashInstallation(const ApplicationSettings& left,
                               const ApplicationSettings& right) const noexcept;
    bool InstallCrashReporting(const ApplicationSettings& settings) noexcept;
    bool ReplaceCrashReporting(const ApplicationSettings& early) noexcept;
    void ApplyCrashSettings(const ApplicationSettings& early) noexcept;

    const ApplicationDescription& description_;
    int argc_;
    wchar_t** wide_;
    char** narrow_;
    // 진입 방식이다(RunEmbeddedApplication). configure가 바꿀 수 없다.
    bool embedded_;
    ApplicationSettings settings_;
    bool crashInstalled_ = false;
    bool terminationHandlerInstalled_ = false;
    char identity_[detail::BuildIdentityBytes] = {};
    SystemAllocator allocator_;
    // 연 프로젝트(ApplicationDescription::opensProject)의 폴더·이름·manifest 경로와 결과다
    // ("Launch.Project"·"Launch.Modules"가 채운다). projectHasModules_는 기술자에 모듈이 있는지다.
    String projectDirectory_;
    String projectName_;
    String projectManifest_;
    ProjectInfo project_;
    bool projectHasModules_ = false;
    // 연 프로젝트의 기술자·플러그인 카탈로그(엔진·프로젝트 Plugins)·Editor 타깃 이름이다. 붙이기의
    // 플러그인 대조가 쓴다. projectEnabled_는 모듈 없는 프로젝트의 켠 플러그인(타깃 참조 없음)이다.
    ProjectDescriptor projectDescriptor_;
    PluginCatalog projectPlugins_;
    String projectTarget_;
    EnabledPluginSet projectEnabled_;
    // 이 프로젝트 Editor 빌드가 만들 게임 모듈 이름이다(ProjectInfo::expectedModules — 기술자·켠
    // 플러그인 기술자를 가리킨다).
    Array<StringView> projectExpected_;
    char projectPluginReason_[EnabledPluginSet::ErrorTextBytes] = {};
    // 범용 할당자(DefaultAllocatorKind::Binned)다. 설정을 적용한 뒤에 만든다(없으면 allocator_가
    // 범용 할당자다).
    alignas(BinnedAllocator) unsigned char binnedStorage_[sizeof(BinnedAllocator)] = {};
    BinnedAllocator* binned_ = nullptr;
    ApplicationContext context_;
    // 도구 로그(ToolLogging::Stderr)다. 시작한 경우에만 만든다.
    alignas(LogSystem) unsigned char logStorage_[sizeof(LogSystem)] = {};
    alignas(StderrLogSink) unsigned char sinkStorage_[sizeof(StderrLogSink)] = {};
    alignas(LogInstallScope) unsigned char scopeStorage_[sizeof(LogInstallScope)] = {};
    LogSystem* toolLog_ = nullptr;
    StderrLogSink* toolSink_ = nullptr;
    LogInstallScope* toolScope_ = nullptr;
    // Modular 진입이 manifest로 만든 로더다(빌린다 — 실행 흐름 뒤 그 진입이 파괴한다). 있으면
    // "Launch.Modules"는 로더를 만들지 않고 부트 모듈만 시작한다.
    ModuleLoader* preloaded_ = nullptr;
    // Modular 진입의 실행 파일 manifest 파일 이름이다(프로젝트 manifest도 같은 이름 — 30.4절 6).
    // Monolithic·내장 진입은 nullptr이다.
    const char* manifestName_ = nullptr;
    // 본문 스레드(RunHostedDescription)에서 모듈을 시작·정지하는 중이다.
    bool onHostThread_ = false;
    // 시작 단계와 시작한 단계 기록이다(GuardedStages가 채운다). FinishFromHost가 남은 정리를 한다.
    detail::LaunchStage<ApplicationRunner> stages_[StageCount] = {};
    detail::LaunchStageProgress<StageCount> stageProgress_;
    // 프로세스 모듈 로더다(Monolithic — 범용 할당자로 만든다). 범용 할당자보다 먼저 파괴한다(단계
    // 역순).
    UniquePtr<ModuleLoader> modules_;
};

platform::CrashReportingOptions
ApplicationRunner::MakeCrashOptions(const ApplicationSettings& settings) const noexcept {
    platform::CrashReportingOptions options;
    options.programName = description_.name;
    options.outputDirectory = settings.crashDirectory;
    options.identity = identity_;
    options.helperExecutable = settings.crashHelperPath;
    options.embedded = embedded_;
    options.reportWhenDebuggerAttached = settings.reportWhenDebuggerAttached;
    options.captureHeapCorruption = settings.captureHeapCorruption;
    options.dumpDetail = settings.dumpDetail;
    options.helperDumpDeadlineMilliseconds = settings.helperDumpDeadlineMilliseconds;
    options.callbackBudgetMilliseconds =
        OrDefault(settings.crashCallbackBudgetMilliseconds,
                  platform::CrashReportingOptions::DefaultCallbackBudgetMilliseconds);
    options.captureTimeoutMilliseconds =
        OrDefault(settings.crashCaptureTimeoutMilliseconds,
                  platform::CrashReportingOptions::DefaultCaptureTimeoutMilliseconds);
    options.inProcessDumpTimeoutMilliseconds =
        OrDefault(settings.inProcessDumpTimeoutMilliseconds,
                  platform::CrashReportingOptions::DefaultInProcessDumpTimeoutMilliseconds);
    options.concurrentCrashGraceMilliseconds =
        OrDefault(settings.concurrentCrashGraceMilliseconds,
                  platform::CrashReportingOptions::DefaultConcurrentCrashGraceMilliseconds);
    // 도우미는 설정을 다 읽은 뒤 띄운다(설정이 수집을 끄면 띄우지 않는다). 내장 진입은 도우미가
    // 없다.
    options.helper = settings.crashReporting == CrashReportingMode::Full && !embedded_
                         ? platform::CrashHelperPolicy::Deferred
                         : platform::CrashHelperPolicy::InProcess;
    options.argumentCount = argc_ > 0 ? static_cast<uint32>(argc_ - 1) : 0u;
    return options;
}

// 크래시 수집기를 다시 설치해야 하는 설정(폴더 제외)이 같은가다. 내장 진입에서 Full과 InProcess는
// 같은 내장 보고다.
bool ApplicationRunner::SameCrashInstallation(const ApplicationSettings& left,
                                              const ApplicationSettings& right) const noexcept {
    const bool sameMode = left.crashReporting == right.crashReporting ||
                          (embedded_ && left.crashReporting != CrashReportingMode::Off &&
                           right.crashReporting != CrashReportingMode::Off);
    return sameMode && left.dumpDetail == right.dumpDetail &&
           left.helperDumpDeadlineMilliseconds == right.helperDumpDeadlineMilliseconds &&
           left.crashCallbackBudgetMilliseconds == right.crashCallbackBudgetMilliseconds &&
           left.crashCaptureTimeoutMilliseconds == right.crashCaptureTimeoutMilliseconds &&
           left.inProcessDumpTimeoutMilliseconds == right.inProcessDumpTimeoutMilliseconds &&
           left.concurrentCrashGraceMilliseconds == right.concurrentCrashGraceMilliseconds &&
           left.reportWhenDebuggerAttached == right.reportWhenDebuggerAttached &&
           left.captureHeapCorruption == right.captureHeapCorruption &&
           SameText(left.crashHelperPath, right.crashHelperPath);
}

bool ApplicationRunner::InstallCrashReporting(const ApplicationSettings& settings) noexcept {
    if (settings.crashReporting == CrashReportingMode::Off) {
        return true;
    }

    crashInstalled_ = platform::InstallCrashReporting(MakeCrashOptions(settings)) ==
                      platform::CrashReportingStatus::Installed;
    return crashInstalled_;
}

// 수집 방식·예산이 바뀌었다. 새 설정을 떼기 전에 검사하고(잘못되면 지금 설치를 그대로 둔다), 떼고
// 다시 건다(그 사이 아주 짧게 보호가 없다). 다시 걸지 못하면 이전 설정과 이전 폴더로 되돌려 건다
// (새 폴더 때문에 실패했을 수 있으므로 폴더는 ApplyCrashSettings의 SetCrashOutputDirectory 분기가
// 따로 시도한다). 새 설정으로 설치했으면 true다(폴더도 그때 적용됐다).
bool ApplicationRunner::ReplaceCrashReporting(const ApplicationSettings& early) noexcept {
    if (settings_.crashReporting != CrashReportingMode::Off &&
        !platform::ValidateCrashReportingOptions(MakeCrashOptions(settings_))) {
        Log::Warning(LogLaunch,
                     "The crash reporting settings are invalid; keeping the previous ones");
        CopyCrashInstallation(early, settings_);
        return false;
    }

    if (crashInstalled_) {
        platform::RemoveCrashReporting();
        crashInstalled_ = false;
    }

    if (InstallCrashReporting(settings_)) {
        return true;
    }

    Log::Warning(LogLaunch, "The crash reporting settings could not be installed; restoring the "
                            "previous ones");
    const char* requestedDirectory = settings_.crashDirectory;
    CopyCrashInstallation(early, settings_);
    settings_.crashDirectory = early.crashDirectory;
    if (!InstallCrashReporting(settings_)) {
        Log::Warning(LogLaunch, "Crash reporting could not be restored; continuing without crash "
                                "reports");
    }

    settings_.crashDirectory = requestedDirectory;
    return false;
}

void ApplicationRunner::ApplyCrashSettings(const ApplicationSettings& early) noexcept {
    const bool reinstalled =
        !SameCrashInstallation(early, settings_) && ReplaceCrashReporting(early);
    if (crashInstalled_ && !reinstalled &&
        !SameText(early.crashDirectory, settings_.crashDirectory)) {
        const char* directory =
            settings_.crashDirectory != nullptr ? settings_.crashDirectory : DefaultCrashDirectory;
        if (!platform::SetCrashOutputDirectory(directory)) {
            Log::Warning(LogLaunch,
                         "The crash directory {Directory} is invalid; keeping the previous one",
                         StringView(directory));
            settings_.crashDirectory = early.crashDirectory;
        }
    }

    if (crashInstalled_ && settings_.crashReporting == CrashReportingMode::Full &&
        platform::StartCrashHelper() == platform::CrashHelperStart::Failed) {
        Log::Warning(LogLaunch,
                     "The crash dump helper could not start; crashes will be written in process");
    }
}

bool ApplicationRunner::StartCommandLine(ApplicationRunner& runner) noexcept {
    const Result<void> captured = runner.wide_ != nullptr
                                      ? ProcessCommandLine::Capture(runner.argc_, runner.wide_)
                                      : ProcessCommandLine::Capture(runner.argc_, runner.narrow_);
    if (!captured) {
        char line[DiagnosticLineBytes];
        FixedStringBuilder text{Span<char>(line)};
        (void)text.TryAppendFormat("Rocks launch: the command line arguments could not be "
                                   "captured ({})",
                                   StringView(ErrorCodeName(captured.Error())));
        if (captured.Error() == ErrorCode::CapacityExceeded) {
            (void)text.TryAppendFormat("; at most {} arguments and {} bytes",
                                       ProcessCommandLine::MaxArguments,
                                       ProcessCommandLine::MaxTotalBytes);
        }

        WriteLine(line);
        return false;
    }

    return true;
}

bool ApplicationRunner::StartSettings(ApplicationRunner& runner) noexcept {
    const ApplicationSettings early = runner.settings_;
    if (runner.description_.configure != nullptr) {
        runner.description_.configure(ProcessCommandLine::Get().Arguments(), runner.settings_);
    }

    if (SuppressesDialogs(runner.description_.kind, runner.settings_) &&
        !SuppressesDialogs(runner.description_.kind, early)) {
        platform::SuppressSystemErrorDialogs();
    }

    runner.ApplyCrashSettings(early);
    return true;
}

bool ApplicationRunner::StartTerminationRequests(ApplicationRunner& runner) noexcept {
    // 내장 진입은 호스트의 Ctrl-C·SIGINT·SIGTERM 처리를 그대로 둔다.
    if (!runner.settings_.handleTerminationRequests || runner.embedded_) {
        return true;
    }

    runner.terminationHandlerInstalled_ =
        platform::InstallTerminationRequestHandler(&OnTerminationRequest);
    if (!runner.terminationHandlerInstalled_) {
        Log::Warning(LogLaunch, "Termination requests (Ctrl-C) could not be handled; they end the "
                                "process immediately");
    }

    return runner.terminationHandlerInstalled_;
}

void ApplicationRunner::StopTerminationRequests(ApplicationRunner& runner) noexcept {
    if (runner.terminationHandlerInstalled_) {
        platform::RemoveTerminationRequestHandler();
        runner.terminationHandlerInstalled_ = false;
    }
}

bool ApplicationRunner::StartDefaultAllocator(ApplicationRunner& runner) noexcept {
    if (runner.settings_.defaultAllocator == DefaultAllocatorKind::Binned) {
        // 상위는 Launch의 SystemAllocator다(큰 블록과 예약하지 못했을 때의 모든 요청이 그리로
        // 간다).
        runner.binned_ = ::new (runner.binnedStorage_) BinnedAllocator(runner.allocator_);
    }

    return true;
}

void ApplicationRunner::StopDefaultAllocator(ApplicationRunner& runner) noexcept {
    if (runner.binned_ == nullptr) {
        return;
    }

    // 정적 소멸 없이 끝내는 경로(RequestExitWithoutStaticTeardown)는 남은 할당을 검사하지 않는다:
    // 멈춘 스레드가 할당을 쥔 채일 수 있다. SystemAllocator를 파괴하지 않고 끝내는 것과 같다
    // (ExitProcessWithoutTeardown).
    // 내장 진입은 그 요청을 무시하므로 파괴한다.
    if (runner.context_.exitWithoutStaticTeardown_ && !runner.embedded_) {
        return;
    }

    // 본문이 할당을 남겼으면 여기서 Fatal이다(BinnedAllocator의 계약).
    runner.binned_->~BinnedAllocator();
    runner.binned_ = nullptr;
}

bool ApplicationRunner::StartToolLog(ApplicationRunner& runner) noexcept {
    if (runner.settings_.toolLogging != ToolLogging::Stderr) {
        return true;
    }

    LogSystem* logs =
        ::new (runner.logStorage_) LogSystem(runner.allocator_, LogSystemConfig::ForTool());
    StderrLogSink* sink = ::new (runner.sinkStorage_) StderrLogSink();
    if (!logs->AddSink(*sink) || !logs->Start()) {
        // 로그 없이 계속한다(Warning 이상은 비상 경로로 stderr에 간다, D22).
        logs->~LogSystem();
        sink->~StderrLogSink();
        WriteLine("Rocks launch: the tool log could not start; continuing without it");
        return false;
    }

    runner.toolLog_ = logs;
    runner.toolSink_ = sink;
    runner.toolScope_ = ::new (runner.scopeStorage_) LogInstallScope(*logs);
    return true;
}

void ApplicationRunner::StopToolLog(ApplicationRunner& runner) noexcept {
    if (runner.toolLog_ == nullptr) {
        return;
    }

    runner.toolScope_->~LogInstallScope();
    runner.toolLog_->Stop();
    runner.toolLog_->~LogSystem();
    runner.toolSink_->~StderrLogSink();
    runner.toolScope_ = nullptr;
    runner.toolLog_ = nullptr;
    runner.toolSink_ = nullptr;
}

bool ApplicationRunner::StartProject(ApplicationRunner& runner) noexcept {
    if (!runner.description_.opensProject) {
        return true;
    }

    // 위치 인자(`--`로 시작하지 않는 것)가 프로젝트다(Docs/Design/RocksStrata 22장 STD43 — Launch로
    // 옮김). 없으면 자동 로드 파일(43장 STD263)을 보고, 그것도 없으면 프로젝트 없이 시작한다.
    StringView argument;
    for (const StringView candidate : ProcessCommandLine::Get().Arguments()) {
        if (candidate.StartsWith("--")) {
            continue;
        }

        if (!argument.IsEmpty()) {
            Log::Error(LogLaunch, "Only one project argument is accepted: '{First}' and '{Second}'",
                       argument, candidate);
            return false;
        }

        argument = candidate;
    }

    if (argument.IsEmpty()) {
        StartAutoLoadProject(runner);
        return true;
    }

    return OpenProject(runner, argument);
}

void ApplicationRunner::StartAutoLoadProject(ApplicationRunner& runner) noexcept {
    const ApplicationDescription& description = runner.description_;
    if (description.autoLoadProjectFile.IsEmpty()) {
        return;
    }

    String file(runner.allocator_);
    if (auto made = MakeUserDataPath(description.autoLoadProjectFile, file); !made) {
        Log::Warning(LogLaunch,
                     "The user folder of the auto-load file '{File}' was not found ({Error}); "
                     "starting without a project",
                     description.autoLoadProjectFile, StringView(ErrorCodeName(made.Error())));
        return;
    }

    String project(runner.allocator_);
    if (detail::ChooseAutoLoadProject(file.View(), ProcessCommandLine::Get().Arguments(),
                                      description.autoLoadSkipArguments,
                                      project) != detail::AutoLoadChoice::Load) {
        return;
    }

    Log::Info(LogLaunch, "Auto-loading the most recent project '{Project}'", project.View());
    if (!OpenProject(runner, project.View())) {
        // 사람이 고른 인자와 달리 끝내지 않는다(홈 화면에서 다른 프로젝트를 고를 수 있어야 한다).
        Log::Warning(LogLaunch, "Starting without the project '{Project}'", project.View());
        StopProject(runner);
        runner.projectDirectory_.Clear();
        runner.projectName_.Clear();
    }
}

bool ApplicationRunner::OpenProject(ApplicationRunner& runner, StringView argument) noexcept {
    if (auto resolved =
            ResolveProjectArgument(argument, runner.projectDirectory_, runner.projectName_);
        !resolved) {
        Log::Error(LogLaunch,
                   "The project '{Project}' could not be opened ({Error}); give a folder that "
                   "holds a .rocksproject file or the file itself",
                   argument, StringView(ErrorCodeName(resolved.Error())));
        return false;
    }

    // 기술자 modules로 프로젝트 manifest가 필요한지 정한다(붙이기는 "Launch.Modules").
    String descriptorPath(runner.allocator_);
    if (!descriptorPath.TryAppend(runner.projectDirectory_.View()) ||
        !descriptorPath.TryAppend("/") || !descriptorPath.TryAppend(runner.projectName_.View()) ||
        !descriptorPath.TryAppend(ProjectDescriptorExtension)) {
        Log::Error(LogLaunch, "Out of memory while opening the project '{Project}'", argument);
        return false;
    }

    ProjectDescriptor& descriptor = runner.projectDescriptor_;
    if (auto read = descriptor.TryRead(descriptorPath.View()); !read) {
        Log::Error(LogLaunch, "The project '{Project}' could not be opened: {Reason}", argument,
                   descriptor.ErrorText());
        return false;
    }

    // 플러그인 카탈로그: <엔진>/Plugins와 <프로젝트>/Plugins다(30.4절 5 ST7b2d).
    char engine[EngineDirectoryBytes];
    const Result<usize> engineFound = FindEngineDirectory(Span<char>(engine));
    if (!engineFound) {
        Log::Error(LogLaunch,
                   "The project '{Project}' could not be opened: the engine folder was not found "
                   "({Error})",
                   argument, StringView(ErrorCodeName(engineFound.Error())));
        return false;
    }

    String enginePlugins(runner.allocator_);
    String projectPlugins(runner.allocator_);
    if (!enginePlugins.TryAppend(StringView(engine, engineFound.Value())) ||
        !enginePlugins.TryAppend(PluginsFolder) ||
        !projectPlugins.TryAppend(runner.projectDirectory_.View()) ||
        !projectPlugins.TryAppend(PluginsFolder) ||
        !runner.projectTarget_.TryAppend(runner.projectName_.View()) ||
        !runner.projectTarget_.TryAppend(ProjectEditorTargetName)) {
        Log::Error(LogLaunch, "Out of memory while opening the project '{Project}'", argument);
        return false;
    }

    const StringView engineRoots[] = {enginePlugins.View()};
    if (auto found = runner.projectPlugins_.TryDiscover(Span<const StringView>(engineRoots),
                                                        projectPlugins.View());
        !found) {
        Log::Error(LogLaunch, "The project '{Project}' could not be opened: {Reason}", argument,
                   runner.projectPlugins_.ErrorText());
        return false;
    }

    // 기술자에 모듈이 있으면 manifest가 필요하다(대조는 붙이기의 check). 켠 플러그인은 늘 타깃 참조
    // 없이 푼다: 모듈 없는 프로젝트는 그것으로 manifest 필요 여부(모듈 있는 프로젝트 플러그인)와
    // 엔진 플러그인 대조를 하고, 다시 빌드 창은 그것으로 빌드가 만들 게임 모듈 목록을 보인다(30.4절
    // 7 ST7d3). 기술자에 모듈이 있으면 해석 실패는 목록을 기술자 modules로 줄일 뿐이다(붙이기의
    // check가 manifest targetPlugins로 다시 풀어 같은 이유로 거부한다).
    const bool descriptorModules = descriptor.ModuleCount() != 0;
    bool needsManifest = descriptorModules;
    EnabledPluginSet& enabled = runner.projectEnabled_;
    const Result<void> resolved =
        enabled.TryResolve(ProjectPluginContext, runner.projectTarget_.View(),
                           Span<const PluginReference>(), descriptor, runner.projectPlugins_);
    if (!resolved && !descriptorModules) {
        Log::Error(LogLaunch, "The project '{Project}' could not be opened: {Reason}", argument,
                   enabled.ErrorText());
        return false;
    }

    Array<StringView>& expected = runner.projectExpected_;
    expected.Clear();
    bool stored = true;
    for (usize index = 0; index < descriptor.ModuleCount(); ++index) {
        const ModuleDescriptor& module = descriptor.Module(index);
        if (EnabledPluginSet::IncludesModule(module, ProjectPluginContext)) {
            stored = stored && expected.TryPushBack(module.name);
        }
    }

    for (usize index = 0; resolved && index < enabled.Count(); ++index) {
        if (runner.projectPlugins_.OriginAt(enabled.CatalogIndex(index)) != PluginOrigin::Project) {
            continue;
        }

        needsManifest = needsManifest || enabled.HasIncludedModules(index);
        const PluginDescriptor& plugin = enabled.At(index);
        for (usize module = 0; module < plugin.ModuleCount(); ++module) {
            if (EnabledPluginSet::IncludesModule(plugin.Module(module), ProjectPluginContext)) {
                stored = stored && expected.TryPushBack(plugin.Module(module).name);
            }
        }
    }

    if (!stored) {
        Log::Error(LogLaunch, "Out of memory while opening the project '{Project}'", argument);
        return false;
    }

    runner.project_.directory = runner.projectDirectory_.View();
    runner.project_.name = runner.projectName_.View();
    runner.project_.expectedModules = Span<const StringView>(expected.Data(), expected.Size());
    runner.projectHasModules_ = needsManifest;
    runner.project_.modules =
        runner.projectHasModules_ ? ProjectModulesState::None : ProjectModulesState::NoCodeModules;
    return true;
}

void ApplicationRunner::StopProject(ApplicationRunner& runner) noexcept {
    runner.project_ = ProjectInfo{};
    runner.projectHasModules_ = false;
    runner.projectTarget_.Clear();
    runner.projectExpected_.Clear();
}

void ApplicationRunner::FailProjectModules(const ModuleLoadReport& report) noexcept {
    project_.modules = ProjectModulesState::Failed;
    project_.report = report;
    Log::Warning(LogLaunch,
                 "Project {Project} modules were not loaded ({Code}, module '{Module}', stage "
                 "'{Stage}'): {Message}; starting with engine modules only",
                 project_.name, StringView(ModuleLoadCodeName(report.code)),
                 StringView(report.failed), StringView(report.stage), StringView(report.message));
}

void ApplicationRunner::CheckEnginePlugins(const ModuleLoader& loader) noexcept {
    // Monolithic·내장 진입은 실행 파일 manifest가 없다: 엔진 플러그인은 링크 때 정해지고 대조할
    // 목록이 없으므로 그 사실을 남긴다.
    if (manifestName_ == nullptr) {
        Log::Info(LogLaunch,
                  "Project {Project}: engine plugins are not compared (this executable has no "
                  "module manifest)",
                  project_.name);
        return;
    }

    Array<StringView> built(allocator_);
    if (!built.TryReserve(loader.ManifestPluginCount())) {
        ModuleLoadReport report;
        report.code = ModuleLoadCode::Incompatible;
        report.error = ErrorCode::OutOfMemory;
        SetReportText(report, report.stage, ProjectManifestPluginsStage);
        SetReportText(report, report.message, "Out of memory while checking the project plugins");
        FailProjectModules(report);
        return;
    }

    for (usize index = 0; index < loader.ManifestPluginCount(); ++index) {
        (void)built.TryPushBack(loader.ManifestPluginName(index));
    }

    // 실행 파일에만 있는 엔진 플러그인은 대조하지 않는다(30.7절 — 켜지 않아도 실린다).
    const StringView difference = projectEnabled_.DescribeDifference(
        Span<const StringView>(built.Data(), built.Size()), PluginDifference::DescriptorsOnly,
        Span<char>(projectPluginReason_));
    if (difference.IsEmpty()) {
        return;
    }

    ModuleLoadReport report;
    report.code = ModuleLoadCode::Incompatible;
    SetReportText(report, report.stage, ProjectManifestPluginsStage);
    SetReportText(report, report.message, difference);
    FailProjectModules(report);
}

void ApplicationRunner::AttachProject(ModuleLoader& loader) noexcept {
    // 프로젝트 manifest 경로: <프로젝트>/out/<호스트>-<프로젝트 소문자>editor-<구성>/bin/<manifest
    // 파일 이름>. Monolithic·내장 진입(manifest 이름 없음)은 로더가 NotSupported를 돌려준다.
    ModuleLoadReport report;
    bool built = true;
    if (manifestName_ != nullptr) {
        String lowerName(allocator_);
        built = lowerName.TryAssign(projectName_.View()).IsOk();
        lowerName.ToLowerAscii();
        built = built && projectManifest_.TryAppend(projectDirectory_.View()) &&
                projectManifest_.TryAppend("/out/") &&
                projectManifest_.TryAppend(ProjectBuildHost) && projectManifest_.TryAppend("-") &&
                projectManifest_.TryAppend(lowerName.View()) &&
                projectManifest_.TryAppend(ProjectEditorTargetSuffix) &&
                projectManifest_.TryAppend("-") &&
                projectManifest_.TryAppend(ProjectBuildConfiguration) &&
                projectManifest_.TryAppend("/bin/") &&
                projectManifest_.TryAppend(StringView(manifestName_));
    }

    project_.manifestPath = projectManifest_.View();
    if (!built) {
        Log::Warning(LogLaunch,
                     "Out of memory while building the manifest path of project {Project}; "
                     "starting with engine modules only",
                     project_.name);
        report.code = ModuleLoadCode::Incompatible;
        report.error = ErrorCode::OutOfMemory;
        project_.modules = ProjectModulesState::Failed;
        project_.report = report;
        ExcludeDisabledPlugins(loader, projectEnabled_);
        return;
    }

    // 붙이기 전에 manifest의 플러그인을 기술자 해석과 대조한다(30.4절 5 ST7b2d).
    DescriptorPluginCheck check(allocator_, projectTarget_.View(), projectDescriptor_,
                                projectPlugins_);
    if (!loader.TryAttachManifest(projectManifest_.View(), report, &check)) {
        FailProjectModules(report);
        ExcludeDisabledPlugins(loader, projectEnabled_);
        return;
    }

    project_.modules = ProjectModulesState::Attached;
    project_.attachedModules = loader.AttachedModuleCount();
    Log::Info(LogLaunch, "Project {Project}: attached {Count} game modules from {Manifest}",
              project_.name, project_.attachedModules, project_.manifestPath);
    // 빌드가 쓴 타깃 참조까지 넣어 푼 목록이 기준이다.
    ExcludeDisabledPlugins(loader, check.Enabled());
}

void ApplicationRunner::ExcludeDisabledPlugins(ModuleLoader& loader,
                                               const EnabledPluginSet& enabled) noexcept {
    if (detail::HasAnyArgument(ProcessCommandLine::Get().Arguments(),
                               description_.keepDisabledPluginArguments)) {
        return;
    }

    Array<const PluginDescriptor*> disabled(allocator_);
    if (auto listed = enabled.AppendDisabledEnginePlugins(disabled); !listed) {
        Log::Warning(LogLaunch,
                     "Project {Project}: the modules of its disabled engine plugins stay loaded "
                     "({Error})",
                     project_.name, StringView(ErrorCodeName(listed.Error())));
        return;
    }

    const usize excluded = detail::ExcludePluginModules(
        loader, Span<const PluginDescriptor* const>(disabled.Data(), disabled.Size()),
        project_.name, allocator_);
    if (excluded != 0) {
        Log::Info(LogLaunch,
                  "Project {Project}: {Count} modules of engine plugins it does not enable were "
                  "left out",
                  project_.name, excluded);
    }
}

bool ApplicationRunner::StartModules(ApplicationRunner& runner) noexcept {
    // 메인 스레드 호스트가 있으면 로더 스레드가 본문 스레드여야 하므로 본문 스레드에서 시작한다
    // (RunHostedDescription).
    if (runner.Hosted()) {
        return true;
    }

    // 로더를 정하고 부트 모듈(EarliestPossible)을 시작한다(Docs/Design/ModuleLoader 3.11·
    // 3.14절). Monolithic은 이 실행 파일의 모듈 표로 로더를 만들고, Modular는 Modular 진입이
    // manifest로 만든 로더를 쓴다. 실패는 여기서 한 번 기록한다(로더는 기록하지 않는다).
    if (runner.preloaded_ == nullptr) {
#if ROCKS_MONOLITHIC
        auto created =
            ModuleLoader::TryCreate(runner.DefaultAllocatorObject(), GeneratedModuleTable());
        if (!created) {
            Log::Error(LogLaunch, "The module loader could not be created: {Error}",
                       StringView(ErrorCodeName(created.Error())));
            return false;
        }

        runner.modules_ = Move(created.Value());
#else
        // Modular에는 정적 모듈 표가 없다. 내장 진입처럼 Modular 진입을 거치지 않은 실행은 모듈을
        // 시작할 수 없다.
        Log::Error(LogLaunch, "Modular builds start their modules from the module manifest; this "
                              "entry has no module loader (use the Modular executable entry)");
        return false;
#endif
    }

    ModuleLoader& loader = *runner.Loader();
    // 연 프로젝트의 게임 모듈 행은 어떤 모듈도 시작하기 전에 붙인다(표를 바꾸면 기록이 다시
    // 만들어진다 — Docs/Design/RocksStrata 30.4절 2). 실패해도 엔진 모듈로 계속한다.
    if (runner.projectHasModules_) {
        runner.AttachProject(loader);
    } else if (runner.project_.modules == ProjectModulesState::NoCodeModules) {
        runner.CheckEnginePlugins(loader);
        runner.ExcludeDisabledPlugins(loader, runner.projectEnabled_);
    }

    const ModuleLoadReport started = loader.StartPhase(LoadingPhase::EarliestPossible);
    if (!started.IsOk()) {
        Log::Error(LogLaunch, "Boot module {Module} failed to start ({Code}) at {Stage}: {Message}",
                   StringView(started.failed), StringView(ModuleLoadCodeName(started.code)),
                   StringView(started.stage), StringView(started.message));
        loader.ShutdownGroup(ModuleGroup::Process);
        runner.modules_.Reset();
        return false;
    }

    return true;
}

void ApplicationRunner::StopModules(ApplicationRunner& runner) noexcept {
    ModuleLoader* loader = runner.Loader();
    if (loader == nullptr || runner.Hosted()) {
        return;
    }

    // 정적 소멸 없이 끝내는 경로는 로더를 내리지도 파괴하지도 않는다: 멈춘 출력 스레드를 포기한
    // 본문이 남긴 설정 문맥이 모듈 lease를 쥐고 있다(범용 할당자와 같은 규칙). 내장 진입은 그
    // 요청을 무시하므로 내린다. Modular 진입의 로더는 Run이 정적 소멸 없이 끝나므로
    // (ExitProcessWithoutTeardown) 그대로 남는다.
    if (runner.context_.exitWithoutStaticTeardown_ && !runner.embedded_) {
        if (runner.modules_) {
            alignas(UniquePtr<ModuleLoader>) static unsigned char
                abandoned[sizeof(UniquePtr<ModuleLoader>)];
            ::new (abandoned) UniquePtr<ModuleLoader>(Move(runner.modules_));
        }

        return;
    }

    loader->ShutdownGroup(ModuleGroup::Process);
    // 남은 lease는 모듈 코드를 가리키는 등록이 남은 것이다. 파괴의 Fatal(마지막 안전장치) 전에
    // 원인을 남긴다. Modular 진입의 로더는 그 진입이 실행 흐름 뒤에 파괴한다.
    StringView holders[MaxLeaseReportNames];
    const usize leftover = loader->ModulesWithLeases(Span<StringView>(holders));
    for (usize index = 0; index < leftover && index < MaxLeaseReportNames; ++index) {
        Log::Error(LogLaunch,
                   "Module {Module} still has code leases after shutdown; a registration that "
                   "points at its code was not released",
                   holders[index]);
    }

    if (leftover > MaxLeaseReportNames) {
        Log::Error(LogLaunch,
                   "{Count} more modules still have code leases after shutdown (names not listed)",
                   leftover - MaxLeaseReportNames);
    }

    runner.modules_.Reset();
}

int ApplicationRunner::RunBody(ApplicationRunner& runner) noexcept {
    ApplicationContext& context = runner.context_;
    context.allocator_ = &runner.allocator_;
    context.defaultAllocator_ = &runner.DefaultAllocatorObject();
    context.modules_ = runner.Loader();

    context.toolLog_ = runner.toolLog_;
    context.settings_ = &runner.settings_;
    context.project_ = &runner.project_;
    // 메인 스레드 호스트가 있으면 본문을 그 호스트가 만든 스레드에서 돌린다(MacPlatform 3절).
    const MainThreadHostFunction host =
        runner.embedded_ ? nullptr : runner.settings_.mainThreadHost;
    if (host != nullptr) {
        hostedRunner_ = &runner;
    }

    const int exitCode = host == nullptr ? RunDescription(&runner)
                                         : host(&RunHostedDescription, &runner, &FinishFromHost);
    // Modular 진입이 이 스레드에서 로더를 파괴하므로 본문 스레드에서 되찾는다.
    if (host != nullptr && runner.preloaded_ != nullptr) {
        runner.preloaded_->AdoptCurrentThread();
    }

    hostedRunner_ = nullptr;
    context.toolLog_ = nullptr;
    context.modules_ = nullptr;
    return exitCode;
}

int ApplicationRunner::RunDescription(void* context) noexcept {
    ApplicationRunner& runner = *static_cast<ApplicationRunner*>(context);
    return runner.description_.run(runner.context_);
}

int ApplicationRunner::RunHostedDescription(void* context) noexcept {
    ApplicationRunner& runner = *static_cast<ApplicationRunner*>(context);
    // 이 스레드에서는 Start/StopModules가 건너뛰지 않고 모듈을 시작하고 내린다.
    runner.onHostThread_ = true;
    if (runner.preloaded_ != nullptr) {
        runner.preloaded_->AdoptCurrentThread();
    }

    const bool started = StartModules(runner);
    int exitCode = ModuleStartupFailureExitCode;
    if (started) {
        runner.context_.modules_ = runner.Loader();
        exitCode = RunDescription(&runner);
        StopModules(runner);
        runner.context_.modules_ = nullptr;
    }

    runner.onHostThread_ = false;
    return exitCode;
}

ApplicationRunner* ApplicationRunner::hostedRunner_ = nullptr;

void ApplicationRunner::FinishFromHost(int exitCode) noexcept {
    ApplicationRunner* runner = hostedRunner_;
    if (runner == nullptr) {
        platform::Fatal("Rocks launch: a main thread host finished without a hosted application");
    }

    hostedRunner_ = nullptr;
    runner->context_.toolLog_ = nullptr;
    runner->context_.modules_ = nullptr;
    if (runner->preloaded_ != nullptr) {
        runner->preloaded_->AdoptCurrentThread();
    }

    detail::StopLaunchStages(runner->stages_, *runner, runner->stageProgress_);
    if (runner->crashInstalled_) {
        platform::RemoveCrashReporting();
        runner->crashInstalled_ = false;
    }

    if (runner->context_.exitWithoutStaticTeardown_) {
        platform::ExitProcessWithoutTeardown(exitCode);
    }

    exit(exitCode);
}

ROCKS_NOINLINE int ApplicationRunner::GuardedStages(void* context) noexcept {
    ApplicationRunner& runner = *static_cast<ApplicationRunner*>(context);
    const detail::LaunchStage<ApplicationRunner> stages[StageCount] = {
        {"Launch.CommandLine", &StartCommandLine, nullptr, detail::StageFailure::Abort,
         runner.description_.commandLineFailureExitCode},
        {"Launch.Settings", &StartSettings, nullptr, detail::StageFailure::Continue, 0},
        {"Launch.TerminationRequests", &StartTerminationRequests, &StopTerminationRequests,
         detail::StageFailure::Continue, 0},
        {"Launch.DefaultAllocator", &StartDefaultAllocator, &StopDefaultAllocator,
         detail::StageFailure::Continue, 0},
        {"Launch.ToolLog", &StartToolLog, &StopToolLog, detail::StageFailure::Continue, 0},
        {"Launch.Project", &StartProject, &StopProject, detail::StageFailure::Abort,
         runner.description_.projectOpenFailureExitCode},
        {"Launch.Modules", &StartModules, &StopModules, detail::StageFailure::Abort,
         ModuleStartupFailureExitCode},
    };
    for (usize index = 0; index < StageCount; ++index) {
        runner.stages_[index] = stages[index];
    }

    return detail::RunLaunchStages(runner.stages_, runner, &RunBody, runner.stageProgress_);
}

int ApplicationRunner::Run() noexcept {
    if (description_.name == nullptr || description_.run == nullptr) {
        platform::Fatal(
            "Rocks launch: the application description needs a name and a run function");
    }

    // 1) 이른 크래시 수집: 명령줄·설정보다 먼저 건다(설명의 기본 설정으로).
    if (SuppressesDialogs(description_.kind, settings_)) {
        platform::SuppressSystemErrorDialogs();
    }

    (void)detail::FormatBuildIdentity(identity_, sizeof(identity_));
    if (!InstallCrashReporting(settings_)) {
        // 수집 없이 계속한다(설계 8.1절 1단계).
        WriteLine("Rocks launch: crash reporting could not be installed; continuing without crash "
                  "reports");
    }

    // 2) 보호 프레임 안에서 단계와 본문을 돈다.
    const int exitCode = platform::RunWithCrashGuard(&GuardedStages, this);
    // 3) 보호 프레임 밖에서 수집기를 뗀다(도우미에 정상 종료를 먼저 알린다).
    if (crashInstalled_) {
        platform::RemoveCrashReporting();
        crashInstalled_ = false;
    }

    if (context_.exitWithoutStaticTeardown_ && !embedded_) {
        platform::ExitProcessWithoutTeardown(exitCode);
    }

    return exitCode;
}

namespace {

// 실행 상태를 만들어 단계와 본문을 돈다. preloaded는 Modular 진입이 만든 로더다(없으면 nullptr).
template <typename Character>
int RunRunner(const ApplicationDescription& description, int argc, Character** argv, bool embedded,
              ModuleLoader* preloaded, const char* manifestName) noexcept {
    // 상태는 크고(도구 로그 저장소) 프로세스에 하나이므로 정적 저장소에 둔다.
    alignas(ApplicationRunner) static unsigned char storage[sizeof(ApplicationRunner)];
    ApplicationRunner* runner = nullptr;
    if constexpr (IsSameV<Character, wchar_t>) {
        runner = ::new (storage)
            ApplicationRunner(description, argc, argv, nullptr, embedded, preloaded, manifestName);
    } else {
        runner = ::new (storage)
            ApplicationRunner(description, argc, nullptr, argv, embedded, preloaded, manifestName);
    }

    const int exitCode = runner->Run();
    runner->~ApplicationRunner();
    return exitCode;
}

// 독립 실행 진입은 도우미 모드 분기가 다른 무엇보다 먼저다(Launch 상태·할당기·로그를 만들지
// 않는다). 내장 진입은 호스트의 인자를 도우미 표지로 해석하지 않는다.
template <typename Character>
int RunEntry(const ApplicationDescription& description, int argc, Character** argv,
             bool embedded) noexcept {
    int helperExit = 0;
    if (!embedded && platform::RunCrashHelperIfRequested(argc, argv, helperExit)) {
        return helperExit;
    }

    return RunRunner(description, argc, argv, embedded, nullptr, nullptr);
}

#if !ROCKS_MONOLITHIC
using ApplicationDescriptionFunction = const ApplicationDescription* (*)() noexcept;

// Modular 진입 실패 한 줄을 stderr에 쓴다(크래시 수집·도구 로그가 아직 없다).
void WriteModularFailure(StringView manifest, const ModuleLoadReport& report) noexcept {
    char line[ModularDiagnosticBytes];
    (void)snprintf(line, sizeof(line),
                   "Rocks launch: the modules could not be loaded from %.*s (%s, module '%s', "
                   "stage '%s'): %s",
                   static_cast<int>(manifest.ByteCount()), manifest.Data(),
                   ModuleLoadCodeName(report.code), report.failed, report.stage, report.message);
    WriteLine(line);
}

// 시동 크래시 수집의 프로그램 이름이다: 실행 파일 이름(확장자 앞)이 크래시 폴더 이름 규칙(ASCII
// 글자·숫자·'.'·'_'·'-')에 맞으면 그것, 아니면 BootstrapProgramName이다.
void BootstrapProgram(const char* path, usize bytes, char (&out)[BootstrapProgramBytes]) noexcept {
    usize start = bytes;
    while (start != 0 && path[start - 1] != '/' && path[start - 1] != '\\') {
        --start;
    }

    usize end = bytes;
    for (usize index = start; index < bytes; ++index) {
        if (path[index] == '.') {
            end = index;
        }
    }

    bool valid = end > start && end - start < BootstrapProgramBytes;
    for (usize index = start; valid && index < end; ++index) {
        const char c = path[index];
        valid = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                c == '_' || c == '-';
    }

    const char* name = valid ? path + start : BootstrapProgramName;
    const usize length = valid ? end - start : sizeof(BootstrapProgramName) - 1;
    memcpy(out, name, length);
    out[length] = '\0';
}

// Modular 진입 본문이다(Docs/Design/ModuleLoader 3.14절). 도우미 분기 → manifest 경로(실행
// 파일 폴더 + 이름) → 시동 크래시 수집(프로세스 안 덤프) → 시동 할당자로 manifest 로더 → 호스트
// 모듈의 앱 기술 → 시동 수집 해제 → RunApplication과 같은 흐름 → lease·로더·시동 할당자 정리
// 순서다.
template <typename Character>
int RunModularEntry(int argc, Character** argv, const char* manifestName,
                    const char* descriptionSymbol) noexcept {
    int helperExit = 0;
    if (platform::RunCrashHelperIfRequested(argc, argv, helperExit)) {
        return helperExit;
    }

    char path[ModularPathBytes];
    usize bytes = 0;
    if (manifestName == nullptr || !platform::GetExecutablePath(path, sizeof(path), bytes)) {
        WriteLine("Rocks launch: the executable path is unavailable, so the module manifest "
                  "cannot be found");
        return ModuleStartupFailureExitCode;
    }

    // 실행 파일 폴더(마지막 경로 구분자까지)에 manifest 이름을 붙인다.
    usize folder = bytes;
    while (folder != 0 && path[folder - 1] != '/' && path[folder - 1] != '\\') {
        --folder;
    }

    const usize nameBytes = strlen(manifestName);
    if (folder == 0 || folder + nameBytes >= sizeof(path)) {
        WriteLine("Rocks launch: the module manifest path does not fit or has no folder");
        return ModuleStartupFailureExitCode;
    }

    // 모듈 라이브러리를 싣고(정적 초기화·진입 기술 호출) 앱 기술을 읽는 동안의 크래시도 남긴다. 앱
    // 기술의 크래시 설정은 아직 모르므로 프로세스 안 덤프·기본 폴더로 걸고, 실행 흐름이 기술
    // 설정으로 다시 걸기 직전에 뗀다(그 사이 아주 짧게 보호가 없다 — configure 재설치와 같다).
    char program[BootstrapProgramBytes];
    BootstrapProgram(path, bytes, program);
    char identity[detail::BuildIdentityBytes] = {};
    (void)detail::FormatBuildIdentity(identity, sizeof(identity));
    platform::CrashReportingOptions crash;
    crash.programName = program;
    crash.outputDirectory = DefaultCrashDirectory;
    crash.identity = identity;
    crash.helper = platform::CrashHelperPolicy::InProcess;
    crash.argumentCount = argc > 0 ? static_cast<uint32>(argc - 1) : 0u;
    bool bootstrapCrash =
        platform::InstallCrashReporting(crash) == platform::CrashReportingStatus::Installed;

    memcpy(path + folder, manifestName, nameBytes + 1);
    const StringView manifest(path, folder + nameBytes);

    // 시동 할당자와 로더다. 범용 할당자의 종류는 호스트 모듈 안의 앱 기술이 정하므로 로더는 시동
    // 할당자에서 만든다. 상태는 프로세스에 하나이므로 정적 저장소에 둔다.
    alignas(SystemAllocator) static unsigned char allocatorStorage[sizeof(SystemAllocator)];
    SystemAllocator* allocator = ::new (allocatorStorage) SystemAllocator();
    int exitCode = ModuleStartupFailureExitCode;
    {
        ModuleLoadReport report;
        auto created = ModuleLoader::TryCreateFromManifest(*allocator, manifest, report);
        if (!created) {
            WriteModularFailure(manifest, report);
        } else {
            UniquePtr<ModuleLoader> loader = Move(created.Value());
            void* address = nullptr;
            platform::DynamicLibraryLease lease;
            if (!loader->FindHostSymbol(descriptionSymbol, address, lease)) {
                char line[ModularDiagnosticBytes];
                (void)snprintf(line, sizeof(line),
                               "Rocks launch: the host module in %s does not export %s (does the "
                               "application entry macro match the executable subsystem?)",
                               path, descriptionSymbol);
                WriteLine(line);
            } else {
                const ApplicationDescription* description =
                    reinterpret_cast<ApplicationDescriptionFunction>(address)();
                if (description == nullptr) {
                    platform::Fatal("Rocks launch: the host module returned no application "
                                    "description");
                }

                if (bootstrapCrash) {
                    platform::RemoveCrashReporting();
                    bootstrapCrash = false;
                }

                exitCode = RunRunner(*description, argc, argv, false, loader.Get(), manifestName);
            }

            // 앱 기술의 lease를 놓은 뒤 로더를 파괴한다(모든 모듈을 내리고 라이브러리를 역순으로
            // 닫는다).
            lease.Reset();
        }
    }

    if (bootstrapCrash) {
        platform::RemoveCrashReporting();
    }

    allocator->~SystemAllocator();
    return exitCode;
}
#endif

} // namespace

int RunApplication(const ApplicationDescription& description, int argc, wchar_t** argv) noexcept {
    return RunEntry(description, argc, argv, false);
}

int RunApplication(const ApplicationDescription& description, int argc, char** argv) noexcept {
    return RunEntry(description, argc, argv, false);
}

int RunEmbeddedApplication(const ApplicationDescription& description, int argc,
                           wchar_t** argv) noexcept {
    return RunEntry(description, argc, argv, true);
}

int RunEmbeddedApplication(const ApplicationDescription& description, int argc,
                           char** argv) noexcept {
    return RunEntry(description, argc, argv, true);
}

int RunWindowedApplication(const ApplicationDescription& description) noexcept {
    int argc = 0;
    wchar_t** argv = nullptr;
    if (!platform::GetWindowedEntryArguments(argc, argv)) {
        WriteLine("Rocks launch: the windowed entry arguments are unavailable");
        return description.commandLineFailureExitCode;
    }

    return RunApplication(description, argc, argv);
}

void RequestTermination() noexcept {
    platform::AtomicStore<platform::MemoryOrder::Release>(&terminationRequested, 1u);
}

bool IsTerminationRequested() noexcept {
    return platform::AtomicLoad<platform::MemoryOrder::Acquire>(&terminationRequested) != 0;
}

namespace detail {

void ClearTerminationRequest() noexcept {
    platform::AtomicStore<platform::MemoryOrder::Release>(&terminationRequested, 0u);
}

} // namespace detail

Span<const StringView> ApplicationContext::Arguments() const noexcept {
    return ProcessCommandLine::Get().Arguments();
}

StringView ApplicationContext::ExecutablePath() const noexcept {
    return ProcessCommandLine::Get().ExecutablePath();
}

Allocator& ApplicationContext::DefaultAllocator() noexcept {
    return *defaultAllocator_;
}

Allocator& ApplicationContext::SystemAllocator() noexcept {
    return *allocator_;
}

ModuleLoader& ApplicationContext::Modules() noexcept {
    return *modules_;
}

LogSystem* ApplicationContext::ToolLog() noexcept {
    return toolLog_;
}

const ApplicationSettings& ApplicationContext::Settings() const noexcept {
    return *settings_;
}

void ApplicationContext::SetStage(platform::RunPhase phase, const char* stageName) noexcept {
    platform::SetRunPhase(phase, stageName);
}

const ProjectInfo& ApplicationContext::Project() const noexcept {
    if (project_ == nullptr) {
        platform::Fatal("ApplicationContext::Project is only available while the body runs");
    }

    return *project_;
}

const char* ProjectModulesStateName(ProjectModulesState state) noexcept {
    switch (state) {
    case ProjectModulesState::None:
        return "None";
    case ProjectModulesState::Attached:
        return "Attached";
    case ProjectModulesState::NoCodeModules:
        return "NoCodeModules";
    case ProjectModulesState::Failed:
        return "Failed";
    }

    return "Unknown";
}

void ApplicationContext::RequestExitWithoutStaticTeardown() noexcept {
    exitWithoutStaticTeardown_ = true;
}

} // namespace rocks::launch

#if !ROCKS_MONOLITHIC
extern "C" int RocksLaunchModularApplication(int argc, char** argv, const char* manifest) noexcept {
    return rocks::launch::RunModularEntry(argc, argv, manifest,
                                          rocks::launch::ApplicationDescriptionSymbol);
}

extern "C" int RocksLaunchModularWideApplication(int argc, wchar_t** argv,
                                                 const char* manifest) noexcept {
    return rocks::launch::RunModularEntry(argc, argv, manifest,
                                          rocks::launch::ApplicationDescriptionSymbol);
}

extern "C" int RocksLaunchModularWindowedApplication(const char* manifest) noexcept {
    int argc = 0;
    wchar_t** argv = nullptr;
    if (!rocks::platform::GetWindowedEntryArguments(argc, argv)) {
        rocks::launch::WriteLine("Rocks launch: the windowed entry arguments are unavailable");
        return rocks::launch::CommandLineFailureExitCode;
    }

    return rocks::launch::RunModularEntry(argc, argv, manifest,
                                          rocks::launch::WindowedApplicationDescriptionSymbol);
}
#endif
