#include "StrataCommand.h"

#include "StrataLog.h"

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Launch/Application.h>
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

// 호스트가 연 프로젝트를 명령에 넘기는 인자 접두다(40.14절 3).
constexpr StringView StrataCommandProjectArgument = "--project=";
// 옵션 인자 접두다. 이것으로 시작하지 않는 인자는 Launch가 푼 프로젝트 위치 인자다(Launch
// StartProject와 같은 규칙).
constexpr StringView StrataCommandOptionPrefix = "--";
// 모르는 명령 오류에 싣는 명령 이름 목록의 byte 상한이다.
constexpr usize StrataCommandNamesBytes = 256;

// 명령 표의 한 행이다. 명령은 리플렉션 모듈을 모두 시작하고 등록기를 붙인 등록부를 받는다.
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

// 모르는 명령 Error다. 아는 명령 이름은 명령 표에서 짓는다.
void LogUnknownStrataCommand(StringView name) noexcept {
    char namesBytes[StrataCommandNamesBytes];
    FixedStringBuilder names{Span<char>(namesBytes)};
    for (const StrataCommandRow& row : StrataCommandRows) {
        if (!names.TryAppendFormat("{}{}", names.View().IsEmpty() ? "" : ", ", row.name)) {
            platform::Fatal("The Strata command names do not fit their buffer");
        }
    }

    Log::Error(LogRocksStrata, "Unknown command '{Name}' for --run=; the commands are: {Names}",
               name, names.View());
}

// `--run=` 값으로 명령 행을 고른다. 둘 이상·빈 값·모르는 이름은 Error 뒤 nullptr다.
const StrataCommandRow* FindStrataCommand(Span<const StringView> arguments) noexcept {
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
        return nullptr;
    }

    for (const StrataCommandRow& row : StrataCommandRows) {
        if (row.name == name) {
            return &row;
        }
    }

    LogUnknownStrataCommand(name);
    return nullptr;
}

// 명령 인자다: `--run=`과 위치 인자(Launch가 푼 프로젝트)를 뺀 나머지를 그 순서로 담고, 프로젝트를
// 열었으면 `--project=<폴더>`를 끝에 붙인다. 사용자가 `--project=`를 주면 Error 뒤
// InvalidArgument, 할당 실패는 Error 뒤 OutOfMemory다.
Result<void> CollectStrataCommandArguments(Span<const StringView> arguments,
                                           StringView projectDirectory, String& projectArgument,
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
    const StrataCommandRow* command = FindStrataCommand(arguments);
    if (command == nullptr) {
        return StrataCommandUsage;
    }

    Allocator& allocator = context.DefaultAllocator();
    const launch::ProjectInfo& project = context.Project();
    String projectArgument(allocator);
    Array<StringView> args(allocator);
    if (auto collected =
            CollectStrataCommandArguments(arguments, project.directory, projectArgument, args);
        !collected) {
        return collected.Error() == ErrorCode::InvalidArgument ? StrataCommandUsage
                                                               : StrataCommandFailed;
    }

    // 붙이지 못한 프로젝트 게임 모듈의 타입은 등록되지 않는다(40.14절 3).
    if (project.modules == launch::ProjectModulesState::Failed) {
        LogStrataCommandProjectFailed(project, command->name);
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
        const Result<int32> ran =
            command->run(&types, Span<const StringView>(args.Data(), args.Size()), output);
        if (ran) {
            exitCode = ran.Value();
        } else {
            Log::Error(LogRocksStrata, "The command {Command} failed ({Error})", command->name,
                       StringView(ErrorCodeName(ran.Error())));
        }
    }

    CloseStrataCommandTypes(modules, registrations, types);
    return exitCode;
}

} // namespace rocks::editor
