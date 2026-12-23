#include "StrataCommand.h"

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
#include <Platform/Fatal.h>
#include <Platform/StandardStream.h>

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
// 설정 대입 인자 접두다. 기능 모듈의 명령에서는 호스트가 쓴다(53.3절).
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

// 엔진 모듈 묶음을 시작하고 셸, 런타임, 기능 모듈을 싣는다. 창을 띄우는 실행에서는 셰이더 호스트가
// 묶음을 시작한다. 소멸 때 묶음을 내린다.
class StrataCommandModules {
public:
    explicit StrataCommandModules(ModuleLoader& modules) noexcept : modules_(modules) {
        const ModuleLoadReport started = modules_.StartEngineGroup();
        isStarted_ = started.IsOk();
        if (!isStarted_) {
            Log::Error(LogRocksStrata,
                       "The engine modules could not start: {Failed} at {Stage}: {Message}",
                       StringView(started.failed), StringView(started.stage),
                       StringView(started.message));
        }
    }

    ~StrataCommandModules() noexcept {
        if (isStarted_) {
            modules_.ShutdownEngineGroup();
        }
    }

    StrataCommandModules(const StrataCommandModules&) = delete;
    StrataCommandModules& operator=(const StrataCommandModules&) = delete;

    // 셸이다. 싣지 못하면 null이다(까닭은 Error 로그).
    EditorShell* LoadShell() noexcept {
        if (!isStarted_ || LoadStrataEditorModules(modules_) != 0) {
            return nullptr;
        }

        auto* shell = modules_.Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogRocksStrata, "The shell module loaded but has no shell");
        }

        return shell;
    }

private:
    ModuleLoader& modules_;
    bool isStarted_ = false;
};

// 기능 모듈이 등록한 명령을 셸로 돌린다(53.3절).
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
        if (args[index - 1].StartsWith(StrataCommandSetArgument, StringComparison::CaseSensitive)) {
            (void)args.TryRemoveAt(index - 1);
        }
    }

    // 명령의 진단은 실행 메시지라 원문(영어)이다.
    SourceTextContextProvider texts;
    const TextContextProviderScope textScope(&texts);
    StrataCommandModules modules(context.Modules());
    EditorShell* shell = modules.LoadShell();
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

    CommandletOutput output{&WriteStrataCommandOutput, nullptr};
    const auto ran = shell->RunCommandlet({.allocator = &allocator,
                                           .modules = &context.Modules(),
                                           .settings = &settings.Context(),
                                           .name = name,
                                           .arguments = args.View(),
                                           .projectDirectory = project.directory,
                                           .projectName = project.name,
                                           .buildConfiguration = StrataBuildConfiguration()},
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
