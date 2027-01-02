#include "StrataCommand.h"

#include "StrataGraphics.h"
#include "StrataLog.h"
#include "StrataModules.h"
#include "StrataSettings.h"

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EditorShellApi/EditorShell.h>
#include <HostConfig/HostSettings.h>
#include <Launch/Application.h>
#include <Localization/TextContext.h>
#include <LocalizationTools/TextSyncCommandlet.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ProjectManifestPluginCheck.h>
#include <Object/ModuleTypeRegistrations.h>
#include <Object/TypeRegistry.h>
#include <Platform/Atomics.h>
#include <Platform/Fatal.h>
#include <Platform/ProcessEntry.h>
#include <Platform/StandardStream.h>
#include <UiWindowHost/Rendering/StandaloneShaderHost.h>

namespace rocks::editor {

namespace {

// 명령 모드 종료 코드다(40.14절 6 — text-sync의 값과 같다).
constexpr int StrataCommandFailed = TextSyncCommandFailed;
constexpr int StrataCommandUsage = TextSyncCommandUsage;

// 호스트가 연 프로젝트를 호스트에 든 명령에 넘기는 인자 접두다(40.14절 3).
constexpr StringView StrataCommandProjectArgument = "--project=";
// 옵션 인자 접두다. 이것으로 시작하지 않는 인자는 Launch가 푼 프로젝트 위치 인자다(Launch
// StartProject와 같은 규칙).
constexpr StringView StrataCommandOptionPrefix = "--";
// 설정 대입 인자 접두다. 기능 모듈의 명령에서는 `--graphics=`와 함께 호스트가 쓴다(55.3절).
constexpr StringView StrataCommandSetArgument = "--set=";
// 모르는 명령 오류에 싣는 명령 이름 목록의 처음 크기다(넘치면 할당한다).
constexpr usize StrataCommandNamesBytes = 256;

// 호스트에 든 명령 하나다. 명령은 리플렉션 모듈을 모두 시작하고 등록기를 붙인 등록부를 받는다.
struct StrataCommandRow {
    StringView name;
    CommandletCallback run;
};

// TextSyncCommandContext를 만들어 text-sync를 부른다(context는 TypeRegistry*).
Result<int32> RunStrataTextSync(void* context, Span<const StringView> args,
                                CommandletOutput& output) noexcept {
    TextSyncCommandContext metadata{static_cast<TypeRegistry*>(context)};
    return RunTextSyncCommand(&metadata, args, output);
}

constexpr StrataCommandRow StrataCommandRows[] = {
    {"text-sync", &RunStrataTextSync},
};

// Output은 표준 출력, Error는 표준 오류다(40.14절 5).
Result<void> WriteStrataCommandOutput(void*, CommandletStream stream, StringView text) noexcept {
    const platform::StandardStream target = stream == CommandletStream::Output
                                                ? platform::StandardStream::Output
                                                : platform::StandardStream::Error;
    const platform::FileTransfer written =
        platform::WriteStandardStream(target, text.Data(), text.ByteCount());
    if (!written.status) {
        return Result<void>::Failure(FileErrorCode(written.status));
    }

    return Result<void>::Success();
}

// 멈추는 중이라고 알렸는지다. 명령은 아무 스레드에서나 물을 수 있다.
constinit uint32 stopNoticeCount = 0;

// 명령의 멈춤 요청 질문에 답한다(ShellCommandletArgs::isStopRequested). 요청을 처음 본 질문이 한 번
// 알린다(처리기는 OS 문맥이라 쓰지 않는다).
bool IsStrataStopRequested() noexcept {
    if (!launch::IsTerminationRequested()) {
        return false;
    }

    if (platform::AtomicExchange<platform::MemoryOrder::Relaxed>(&stopNoticeCount, 1u) == 0) {
        // 알리지 못해도 멈추는 데는 지장이 없다.
        (void)WriteStrataCommandOutput(nullptr, CommandletStream::Error,
                                       "Stopping after the current step; press Ctrl-C again to "
                                       "end now\n");
    }

    return true;
}

// 멈춤 요청을 묻는 명령을 돌리는 동안만 첫 Ctrl-C를 요청으로 받는다(55.3절 7).
class StrataStopRequestScope {
public:
    explicit StrataStopRequestScope(bool isWanted) noexcept
        : isInstalled_(isWanted &&
                       platform::InstallTerminationRequestHandler(&launch::RequestTermination)) {
        if (isWanted && !isInstalled_) {
            Log::Warning(LogRocksStrata,
                         "Stop requests could not be received; Ctrl-C ends the command at once");
        }
    }

    ~StrataStopRequestScope() {
        if (isInstalled_) {
            platform::RemoveTerminationRequestHandler();
        }
    }

    StrataStopRequestScope(const StrataStopRequestScope&) = delete;
    StrataStopRequestScope& operator=(const StrataStopRequestScope&) = delete;

private:
    bool isInstalled_;
};

// 모르는 명령 Error다. 아는 명령은 호스트에 든 것과 기능 모듈이 등록한 것(registered)이다.
void LogUnknownStrataCommand(Allocator& allocator, StringView name,
                             Span<const StringView> registered) noexcept {
    StringBuilder<StrataCommandNamesBytes> names(allocator);
    for (const StrataCommandRow& row : StrataCommandRows) {
        names.AppendFormat("{}{}", names.View().IsEmpty() ? "" : ", ", row.name);
    }

    for (const StringView command : registered) {
        names.AppendFormat(", {}", command);
    }

    Log::Error(LogRocksStrata, "Unknown command '{Name}' for --run=; the commands are: {Names}",
               name, names.View());
}

// `--run=` 값이다. 둘 이상이거나 빈 값이면 Error 뒤 빈 값이다.
StringView StrataCommandName(Span<const StringView> arguments) noexcept {
    StringView name;
    usize runCount = 0;
    for (const StringView argument : arguments) {
        if (!argument.StartsWith(StrataRunArgument, StringComparison::CaseSensitive)) {
            continue;
        }

        ++runCount;
        name = argument.SliceBytes(StrataRunArgument.ByteCount(),
                                   argument.ByteCount() - StrataRunArgument.ByteCount());
    }

    if (runCount != 1) {
        Log::Error(LogRocksStrata, "--run= was given {Count} times; give exactly one command",
                   runCount);
        return {};
    }

    if (name.IsEmpty()) {
        Log::Error(LogRocksStrata, "--run= needs a command name");
    }

    return name;
}

// 명령 인자다: `--run=`과 위치 인자(Launch가 푼 프로젝트)를 뺀 나머지를 그 순서로 담는다. 사용자가
// `--project=`를 주면 Error 뒤 InvalidArgument, 할당 실패는 Error 뒤 OutOfMemory다.
Result<void> CollectStrataCommandArguments(Span<const StringView> arguments,
                                           Array<StringView>& args) noexcept {
    for (const StringView argument : arguments) {
        if (argument.StartsWith(StrataCommandProjectArgument, StringComparison::CaseSensitive)) {
            Log::Error(LogRocksStrata,
                       "{Argument} is not accepted in the command mode; give the project as the "
                       "positional argument so that its modules are loaded",
                       argument);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!argument.StartsWith(StrataCommandOptionPrefix, StringComparison::CaseSensitive) ||
            argument.StartsWith(StrataRunArgument, StringComparison::CaseSensitive)) {
            continue;
        }

        if (auto pushed = args.TryPushBack(argument); !pushed) {
            Log::Error(LogRocksStrata, "Out of memory while collecting the command arguments");
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 연 프로젝트가 있으면 `--project=<폴더>`를 args 끝에 붙인다. projectArgument는 그 글자를 쥔다.
// 할당 실패는 Error 뒤 OutOfMemory다.
Result<void> AddStrataProjectArgument(StringView projectDirectory, String& projectArgument,
                                      Array<StringView>& args) noexcept {
    if (projectDirectory.IsEmpty()) {
        return Result<void>::Success();
    }

    if (!projectArgument.TryAppend(StrataCommandProjectArgument) ||
        !projectArgument.TryAppend(projectDirectory) || !args.TryPushBack(projectArgument.View())) {
        Log::Error(LogRocksStrata, "Out of memory while collecting the command arguments");
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// 붙이지 못한 프로젝트 게임 모듈의 Error다(Main.cpp 사람 없는 실행과 같은 문구 — 플러그인 대조
// 실패는 이미 다시 빌드를 안내한다).
void LogStrataCommandProjectFailed(const launch::ProjectInfo& project,
                                   StringView command) noexcept {
    const StringView message(project.report.message);
    if (StringView(project.report.stage) == ProjectManifestPluginsStage) {
        Log::Error(LogRocksStrata,
                   "The game modules of project {Project} could not be loaded ({Code}): {Message}; "
                   "{Command} does not run",
                   project.name, ModuleLoadCodeName(project.report.code), message, command);
        return;
    }

    Log::Error(LogRocksStrata,
               "The game modules of project {Project} could not be loaded ({Code}): {Message}; "
               "rebuild the project's Editor target before running {Command}",
               project.name, ModuleLoadCodeName(project.report.code), message, command);
}

// 표의 리플렉션 모듈(진입 기술 registerTypes가 있는 행)을 표 순서로 시작한다(40.14절 4). 붙은
// 등록기는 시작 직전에 그 모듈 타입을 등록한다.
bool StartStrataReflectionModules(ModuleLoader& modules) noexcept {
    const ModuleTable table = modules.Table();
    for (usize index = 0; index < modules.ModuleCount(); ++index) {
        const StringView name(table[index].name);
        if (modules.EntryAt(index).registerTypes == nullptr || modules.IsStarted(name)) {
            continue;
        }

        const ModuleLoadReport loaded = modules.Load(name);
        if (!loaded.IsOk()) {
            Log::Error(LogRocksStrata,
                       "The reflection module {Module} could not start: {Failed} at {Stage}: "
                       "{Message}",
                       name, StringView(loaded.failed), StringView(loaded.stage),
                       StringView(loaded.message));
            return false;
        }
    }

    return true;
}

// 명령의 결과를 종료 코드로 바꾼다(40.14절 6). Result 실패는 Error 로그와 1이다.
int StrataCommandExitCode(StringView name, const Result<int32>& ran) noexcept {
    if (ran) {
        return ran.Value();
    }

    Log::Error(LogRocksStrata, "The command {Command} failed ({Error})", name,
               StringView(ErrorCodeName(ran.Error())));
    return StrataCommandFailed;
}

// 등록기를 떼고 등록부를 닫는다. 닫지 못하면(명령이 남긴 type lease — 명령의 계약 위반)
// TypeRegistry 소멸자가 어차피 Fatal이므로 이유를 담아 여기서 Fatal이다.
void CloseStrataCommandTypes(ModuleLoader& modules, ModuleTypeRegistrations& registrations,
                             TypeRegistry& types) noexcept {
    modules.DetachTypeRegistrar(registrations);
    if (auto closed = types.Shutdown(); !closed) {
        Log::Error(LogRocksStrata,
                   "The type registry of the command mode could not close ({Error}); a command "
                   "kept a type lease",
                   StringView(ErrorCodeName(closed.Error())));
        platform::Fatal("The Strata command left type leases alive");
    }
}

// 호스트에 든 명령을 돌린다(40.14절 4). 셸은 싣지 않는다.
int RunHostCommand(launch::ApplicationContext& context, const StrataCommandRow& command,
                   Array<StringView>& args) noexcept {
    Allocator& allocator = context.DefaultAllocator();
    String projectArgument(allocator);
    if (!AddStrataProjectArgument(context.Project().directory, projectArgument, args)) {
        return StrataCommandFailed;
    }

    ModuleLoader& modules = context.Modules();
    TypeRegistry types(allocator);
    ModuleTypeRegistrations registrations(types, allocator);
    const ModuleLoadReport attached = modules.AttachTypeRegistrar(registrations);
    if (!attached.IsOk()) {
        Log::Error(LogRocksStrata,
                   "The type registrar could not be attached: {Failed} at {Stage}: {Message}",
                   StringView(attached.failed), StringView(attached.stage),
                   StringView(attached.message));
        (void)types.Shutdown();
        return StrataCommandFailed;
    }

    int exitCode = StrataCommandFailed;
    if (StartStrataReflectionModules(modules)) {
        CommandletOutput output{&WriteStrataCommandOutput, nullptr};
        exitCode = StrataCommandExitCode(command.name, command.run(&types, args.View(), output));
    }

    CloseStrataCommandTypes(modules, registrations, types);
    return exitCode;
}

// 셸, 런타임, 기능 모듈을 싣고 셸을 찾는다(엔진 모듈 묶음은 셰이더 호스트가 시작했다). 싣지 못하면
// null이다(까닭은 Error 로그).
EditorShell* LoadCommandShell(ModuleLoader& modules, Allocator& allocator) noexcept {
    if (LoadStrataEditorModules(modules, allocator) != 0) {
        return nullptr;
    }

    auto* shell = modules.Find<EditorShell>(EditorShell::ModuleName);
    if (shell == nullptr) {
        Log::Error(LogRocksStrata, "The shell module loaded but has no shell");
    }

    return shell;
}

// 장면을 그리는 명령의 그래픽 backend를 싣고 셰이더 타입 등록을 닫는다(55.3절 6). 까닭은 Error
// 로그에 있다.
bool PrepareCommandGraphics(ModuleLoader& modules, graphics::Backend backend,
                            StrataGraphicsBackends& backends,
                            ui::StandaloneShaderHost& shaderHost) noexcept {
    return backends.IsRegistered() &&
           LoadStrataGraphicsBackend(modules, backend, backends.Registry()) == 0 &&
           static_cast<bool>(shaderHost.Freeze());
}

// 기능 모듈이 등록한 명령을 셸로 돌린다(55.3절).
int RunShellCommand(launch::ApplicationContext& context, StringView name,
                    Array<StringView>& args) noexcept {
    Allocator& allocator = context.DefaultAllocator();
    const launch::ProjectInfo& project = context.Project();
    // 모듈이 내려간 뒤에 부순다.
    HostSettings settings(allocator);
    if (!BootStrataSettings(settings, {.unattended = true,
                                       .projectDirectory = project.directory,
                                       .projectName = project.name,
                                       .arguments = context.Arguments(),
                                       .allocator = &allocator,
                                       .modules = &context.Modules()})) {
        return StrataCommandFailed;
    }

    for (usize index = args.Size(); index > 0; --index) {
        const StringView argument = args[index - 1];
        if (argument.StartsWith(StrataCommandSetArgument, StringComparison::CaseSensitive) ||
            argument.StartsWith(StrataGraphicsArgument, StringComparison::CaseSensitive)) {
            (void)args.TryRemoveAt(index - 1);
        }
    }

    // 명령의 진단은 실행 메시지라 원문(영어)이다.
    SourceTextContextProvider texts;
    const TextContextProviderScope textScope(&texts);
    ModuleLoader& modules = context.Modules();
    StrataGraphicsBackends graphicsBackends(modules);
    // 셰이더 호스트가 엔진 모듈 묶음을 시작한다. 장면을 그리지 않는 명령에서는 셰이더 타입이 등록될
    // 자리일 뿐이다(컴파일은 장치를 연 뒤에 한다).
    ui::StandaloneShaderHost shaderHost(modules);
    if (!shaderHost.IsStarted()) {
        return StrataCommandFailed;
    }

    EditorShell* shell = LoadCommandShell(modules, allocator);
    if (shell == nullptr) {
        return StrataCommandFailed;
    }

    Array<StringView> registered(allocator);
    if (auto collected = shell->CollectCommandlets(registered); !collected) {
        Log::Error(LogRocksStrata, "The commands could not be listed ({Error})",
                   StringView(ErrorCodeName(collected.Error())));
        return StrataCommandFailed;
    }

    if (!registered.Contains(name)) {
        LogUnknownStrataCommand(allocator, name, registered.View());
        return StrataCommandUsage;
    }

    graphics::Backend backend{};
    if (shell->CommandletNeedsScene(name)) {
        const auto selected = SelectStrataGraphicsBackend(context.Arguments());
        if (!selected ||
            !PrepareCommandGraphics(modules, selected.Value(), graphicsBackends, shaderHost)) {
            return StrataCommandFailed;
        }

        backend = selected.Value();
    }

    CommandletOutput output{&WriteStrataCommandOutput, nullptr};
    const bool stopsOnRequest = shell->CommandletStopsOnRequest(name);
    const StrataStopRequestScope stopRequests(stopsOnRequest);
    const auto ran =
        shell->RunCommandlet({.allocator = &allocator,
                              .modules = &modules,
                              .settings = &settings.Context(),
                              .name = name,
                              .arguments = args.View(),
                              .projectDirectory = project.directory,
                              .projectName = project.name,
                              .buildConfiguration = StrataBuildConfiguration(),
                              .graphicsBackend = backend,
                              .isStopRequested = stopsOnRequest ? &IsStrataStopRequested : nullptr},
                             output);
    return StrataCommandExitCode(name, ran);
}

} // namespace

bool IsStrataCommandRun(Span<const StringView> arguments) noexcept {
    for (const StringView argument : arguments) {
        if (argument.StartsWith(StrataRunArgument, StringComparison::CaseSensitive)) {
            return true;
        }
    }

    return false;
}

int RunStrataCommand(launch::ApplicationContext& context) noexcept {
    const Span<const StringView> arguments = context.Arguments();
    const StringView name = StrataCommandName(arguments);
    if (name.IsEmpty()) {
        return StrataCommandUsage;
    }

    Array<StringView> args(context.DefaultAllocator());
    if (auto collected = CollectStrataCommandArguments(arguments, args); !collected) {
        return collected.Error() == ErrorCode::InvalidArgument ? StrataCommandUsage
                                                               : StrataCommandFailed;
    }

    // 붙이지 못한 프로젝트 게임 모듈의 타입은 등록되지 않는다(40.14절 3).
    if (context.Project().modules == launch::ProjectModulesState::Failed) {
        LogStrataCommandProjectFailed(context.Project(), name);
        return StrataCommandFailed;
    }

    for (const StrataCommandRow& row : StrataCommandRows) {
        if (row.name == name) {
            return RunHostCommand(context, row, args);
        }
    }

    return RunShellCommand(context, name, args);
}

} // namespace rocks::editor
