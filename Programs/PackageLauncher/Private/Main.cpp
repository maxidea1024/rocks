#include "LaunchFile.h"
#include "LauncherPlatform.h"

#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <Launch/EntryPoint.h>
#include <Platform/Process.h>
#include <stdio.h>

// 압축본의 실행 파일이다(Docs/Design/PackageLauncher.ko.md). 자기 이름의 설정 파일대로 게임을
// 띄우고 끝날 때까지 기다린다.
namespace rocks::launcher {
namespace {

// 이 인자는 게임에 넘기지 않는다. 알림을 상자 대신 표준 오류에 쓴다(시험용).
constexpr StringView QuietArgument = "--launcher-quiet";

constexpr int FailedToStart = 1;

// 로그오프나 시스템 종료로 끝난 프로세스의 코드다(DBG_TERMINATE_PROCESS).
constexpr uint32 EndedByLogoff = 0x40010004;

// CreateProcessW가 받는 실행 파일 경로의 상한이다(MAX_PATH, NUL 포함).
constexpr usize MaxPathUnits = 260;

using TextBuilder = StringBuilder<512>;

struct Launcher {
    explicit Launcher(Allocator& allocator) noexcept
        : memory(allocator), base(allocator), name(allocator) {
    }

    // 문장을 보여 주고 code를 돌려준다.
    int Notice(StringView text, int code) const noexcept {
        if (quiet) {
            fprintf(stderr, "%.*s\n", static_cast<int>(text.ByteCount()), text.Data());
            fflush(stderr);
        } else {
            ShowNotice(name.View(), text);
        }

        return code;
    }

    Allocator& memory;
    // 이 실행 파일의 경로에서 확장자를 뺀 것이다. 설정과 로그의 이름을 여기에 붙인다.
    String base;
    String name;
    usize folderBytes = 0;
    bool quiet = false;
};

StringView Explain(LaunchFileError error) noexcept {
    switch (error) {
    case LaunchFileError::BadText:
        return "it is not UTF-8 text";
    case LaunchFileError::TooManyLines:
        return "it has too many lines";
    case LaunchFileError::NoExecutable:
        return "it names no program";
    case LaunchFileError::BadExecutable:
        return "the program must be inside this folder";
    case LaunchFileError::OutOfMemory:
        return "there is not enough memory";
    case LaunchFileError::None:
        break;
    }

    return "unknown";
}

bool FindNames(StringView executable, Launcher& launcher) noexcept {
    usize nameStart = 0;
    for (usize i = 0; i < executable.ByteCount(); ++i) {
        if (executable.Data()[i] == '\\' || executable.Data()[i] == '/') {
            nameStart = i + 1;
        }
    }

    StringView base = executable;
    if (base.EndsWith(".exe", StringComparison::IgnoreAsciiCase)) {
        base = base.SliceBytes(0, base.ByteCount() - 4);
    }

    launcher.folderBytes = nameStart;
    return nameStart > 0 && base.ByteCount() > nameStart && launcher.base.TryAssign(base) &&
           launcher.name.TryAssign(base.SliceBytes(nameStart, base.ByteCount() - nameStart));
}

// 설정을 읽는다. 실패하면 까닭을 알린다.
bool ReadLaunchFile(const Launcher& launcher, LaunchFile& out) noexcept {
    TextBuilder path(launcher.memory);
    TextBuilder text(launcher.memory);
    Array<uint8> bytes(launcher.memory);
    bool existed = false;
    if (!path.TryAppendFormat("{}.launch.txt", launcher.base) ||
        !ReadWholeFile(platform::PhysicalFileSystem(), path.View(), LaunchFile::MaxBytes, bytes,
                       existed)) {
        text.AppendFormat("{}.launch.txt cannot be read.", launcher.name);
        launcher.Notice(text.View(), FailedToStart);
        return false;
    }

    if (!existed) {
        text.AppendFormat("{}.launch.txt was not found. Extract the whole zip file first.",
                          launcher.name);
        launcher.Notice(text.View(), FailedToStart);
        return false;
    }

    const LaunchFileError error =
        out.Parse(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
    if (error != LaunchFileError::None) {
        text.AppendFormat("{}.launch.txt cannot be used: {}.", launcher.name, Explain(error));
        launcher.Notice(text.View(), FailedToStart);
        return false;
    }

    return true;
}

int Play(const Launcher& launcher, const LaunchFile& file, Span<const StringView> passed) noexcept {
    const StringView folder = launcher.base.View().SliceBytes(0, launcher.folderBytes);
    TextBuilder program(launcher.memory);
    TextBuilder text(launcher.memory);
    Array<platform::ProcessArgument> arguments(launcher.memory);
    bool ready = static_cast<bool>(program.TryAppendFormat("{}{}", folder, file.Executable()));
    for (const String& argument : file.Arguments()) {
        ready = ready && arguments.TryPushBack({argument.Data(), argument.ByteCount()});
    }

    for (const StringView argument : passed) {
        if (argument != QuietArgument) {
            ready = ready && arguments.TryPushBack({argument.Data(), argument.ByteCount()});
        }
    }

    TextBuilder log(launcher.memory);
    TextBuilder previous(launcher.memory);
    ready = ready && log.TryAppendFormat("{}.log", launcher.base) &&
            previous.TryAppendFormat("{}.previous.log", launcher.base);
    if (!ready) {
        return launcher.Notice("There is not enough memory to start the demo.", FailedToStart);
    }

    if (WidePathUnits(program.View()) + 1 > MaxPathUnits) {
        return launcher.Notice(
            "The path of this folder is too long. Extract the zip file to a shorter path.",
            FailedToStart);
    }

    const bool logging = RedirectOutput(log.View(), previous.View());

    platform::ProcessStartInfo info;
    info.executable = program.View().Data();
    info.executableBytes = program.View().ByteCount();
    info.arguments = arguments.Data();
    info.argumentCount = arguments.Size();
    info.workingDirectory = folder.Data();
    info.workingDirectoryBytes = folder.ByteCount();
    info.output =
        logging ? platform::ProcessStreamMode::Inherit : platform::ProcessStreamMode::Null;
    info.mergeErrorIntoOutput = true;

    platform::Process game;
    if (const platform::FileStatus started = game.Start(info); !started) {
        if (started.code == platform::FileCode::NotFound) {
            text.AppendFormat("{} was not found. Extract the whole zip file first.",
                              file.Executable());
        } else {
            text.AppendFormat("{} could not be started (error {}).", file.Executable(),
                              started.nativeError);
        }

        return launcher.Notice(text.View(), FailedToStart);
    }

    AnnounceGame(game.Id());
    platform::ProcessExit exit;
    if (game.Wait() != platform::WaitResult::Signaled || !game.GetExit(exit)) {
        return launcher.Notice("The demo could not be watched and was closed.", FailedToStart);
    }

    if (exit.code != 0 && exit.code != EndedByLogoff) {
        text.AppendFormat("The demo ended unexpectedly (code 0x{:08X}). ", exit.code);
        if (logging) {
            text.AppendFormat("See {}.log and Saved\\Crashes in this folder.", launcher.name);
        } else {
            text.AppendFormat("{}.log could not be written in this folder.", launcher.name);
        }

        launcher.Notice(text.View(), FailedToStart);
    }

    return static_cast<int>(exit.code);
}

int Run(launch::ApplicationContext& context) noexcept {
    Launcher launcher(context.DefaultAllocator());
    for (const StringView argument : context.Arguments()) {
        launcher.quiet = launcher.quiet || argument == QuietArgument;
    }

    if (!FindNames(context.ExecutablePath(), launcher)) {
        return launcher.Notice("The name of this program cannot be read.", FailedToStart);
    }

    if (IsAlreadyRunning(context.ExecutablePath())) {
        return ShowRunningGame() ? 0 : launcher.Notice("The demo is already starting.", 0);
    }

    LaunchFile file(launcher.memory);
    return ReadLaunchFile(launcher, file) ? Play(launcher, file, context.Arguments())
                                          : FailedToStart;
}

// 크래시 수집을 끈다: 켜 두면 이 실행 파일의 덤프 도우미가 게임이 도는 내내 하나 더 뜬다.
const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "PackageLauncher",
        .kind = launch::ApplicationKind::Tool,
        .settings = {.crashReporting = launch::CrashReportingMode::Off},
        .run = &Run};
    return Description;
}

} // namespace
} // namespace rocks::launcher

ROCKS_IMPLEMENT_WINDOWED_APPLICATION(rocks::launcher::Describe)
