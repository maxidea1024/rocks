#include <IgnisCore/Worker/BakeWorkerExit.h>
#include <IgnisRunner/PrintBakeWorkerVersion.h>
#include <IgnisRunner/RunBakeWorkerProcess.h>
#include <Launch/EntryPoint.h>
#include <Platform/CrashReporting.h>
#include <stdio.h>

// IgnisWorker 진입점이다(Docs/Design/Ignis 14.10.12절). 본체는 IgnisRunner다. 오류 대화상자를
// 끄고(worker는 대화상자에 막히면 안 된다), 크래시는 결과 폴더의 Crashes 아래에 프로세스 안 덤프로
// 남긴다. 종료 코드는 BakeWorkerExit다.
namespace {

// 크래시 폴더 경로(<out>/Crashes)다. Launch가 설정 적용 단계까지 읽는다.
char crashDirectory[rocks::platform::CrashReportingOptions::MaxOutputDirectoryBytes + 1];

void Configure(rocks::Span<const rocks::StringView> arguments,
               rocks::launch::ApplicationSettings& settings) noexcept {
    rocks::ignis::BakeWorkerArguments parsed;
    if (!rocks::ignis::ParseBakeWorkerArguments(arguments, parsed) ||
        parsed.outDirectory.IsEmpty()) {
        return;
    }

    const int written =
        snprintf(crashDirectory, sizeof(crashDirectory), "%.*s/Crashes",
                 static_cast<int>(parsed.outDirectory.ByteCount()), parsed.outDirectory.Data());
    if (written > 0 && static_cast<rocks::usize>(written) < sizeof(crashDirectory)) {
        settings.crashDirectory = crashDirectory;
    }
}

int Run(rocks::launch::ApplicationContext& context) noexcept {
    rocks::ignis::BakeWorkerArguments arguments;
    if (!rocks::ignis::ParseBakeWorkerArguments(context.Arguments(), arguments)) {
        fprintf(stderr, "usage: IgnisWorker --scene=<file> --out=<folder> [--backend=Cpu] "
                        "[--threads=<n>] [--memory-budget-mib=<n>] [--progress=console|jsonl] "
                        "[--no-progress] [--parent-control]\n"
                        "       IgnisWorker --print-version "
                        "[--denoiser=None|FireflyRemover|Oidn]\n");
        return static_cast<int>(rocks::ignis::BakeWorkerExit::BadInput);
    }

    if (arguments.printsVersion) {
        return static_cast<int>(
            rocks::ignis::PrintBakeWorkerVersion(arguments, context.DefaultAllocator()));
    }

    return static_cast<int>(
        rocks::ignis::RunBakeWorkerProcess(arguments, context.DefaultAllocator()));
}

const rocks::launch::ApplicationDescription& Describe() noexcept {
    static constexpr rocks::launch::ApplicationDescription Description{
        .name = "IgnisWorker",
        .kind = rocks::launch::ApplicationKind::Tool,
        .settings = {.crashReporting = rocks::launch::CrashReportingMode::InProcess,
                     .suppressSystemErrorDialogs = true},
        .configure = &Configure,
        .run = &Run,
        .commandLineFailureExitCode = static_cast<int>(rocks::ignis::BakeWorkerExit::BadInput)};
    return Description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
