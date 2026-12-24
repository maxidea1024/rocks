#include "QueryBakeWorkerVersion.h"

#include "../IgnisAllocator.h"
#include "FindBakeWorker.h"

#include <IgnisCore/Worker/BakeWorkerExit.h>
#include <IgnisCore/Worker/BakeWorkerFailure.h>
#include <IgnisCore/Worker/BakeWorkerVersionLine.h>
#include <Platform/Process.h>

namespace rocks::bake_session {

namespace QueryBakeWorkerVersion_cpp {

namespace {

// 프로그램을 띄우고 한 줄을 받는 시간이다. 백신이 처음 실행을 검사하는 시간까지 넉넉히 둔다.
constexpr uint32 QueryTimeoutMilliseconds = 60'000;
constexpr usize OutputBytes = 4096;

StringView DenoiserArgument(const BakeWorkerVersionQuery& query) noexcept {
    if (query.denoise == LightBakeDenoiseMode::None) {
        return "--denoiser=None";
    }

    return query.denoiser == LightBakeDenoiser::Oidn ? "--denoiser=Oidn"
                                                     : "--denoiser=FireflyRemover";
}

// output에서 판을 적은 줄을 찾아 판만 돌려준다. 없으면 빈 글자다.
StringView FindVersion(StringView output) noexcept {
    usize start = 0;
    while (start < output.ByteCount()) {
        usize end = start;
        while (end < output.ByteCount() && output.Data()[end] != '\n' &&
               output.Data()[end] != '\r') {
            ++end;
        }

        const StringView line(output.Data() + start, end - start);
        const usize prefix = ignis::BakeWorkerVersionPrefix.ByteCount();
        if (line.StartsWith(ignis::BakeWorkerVersionPrefix) && line.ByteCount() > prefix) {
            return StringView(line.Data() + prefix, line.ByteCount() - prefix);
        }

        start = end + 1;
    }

    return StringView();
}

Result<void> AddWorkerFailure(ignis::BakeWorkerFailure failure, uint64 value,
                              Array<BakeDiagnostic>& diagnostics) noexcept {
    BakeDiagnostic diagnostic(detail::IgnisAllocator());
    diagnostic.code = IgnisDiagnosticCode::WorkerFailed;
    diagnostic.severity = IgnisDiagnosticSeverity::Error;
    diagnostic.detail = static_cast<uint64>(failure);
    diagnostic.values[0] = value;
    return diagnostics.TryPushBack(Move(diagnostic));
}

} // namespace

} // namespace QueryBakeWorkerVersion_cpp

Result<void> QueryBakeWorkerVersion(const BakeWorkerVersionQuery& query, String& version,
                                    Array<BakeDiagnostic>& diagnostics) noexcept {
    using namespace QueryBakeWorkerVersion_cpp;
    version = String(version.GetAllocator());
    bake_worker::BakeWorkerPath path;
    const StringView worker = bake_worker::FindBakeWorker(query.workerPath, path);
    if (worker.IsEmpty()) {
        return AddWorkerFailure(ignis::BakeWorkerFailure::NotStarted, 0, diagnostics);
    }

    const StringView denoiser = DenoiserArgument(query);
    constexpr StringView PrintVersion = "--print-version";
    const platform::ProcessArgument arguments[] = {{PrintVersion.Data(), PrintVersion.ByteCount()},
                                                   {denoiser.Data(), denoiser.ByteCount()}};
    platform::ProcessStartInfo info;
    info.executable = worker.Data();
    info.executableBytes = worker.ByteCount();
    info.arguments = arguments;
    info.argumentCount = sizeof(arguments) / sizeof(arguments[0]);
    info.output = platform::ProcessStreamMode::Pipe;
    char output[OutputBytes];
    platform::ProcessRunOptions options;
    options.output = output;
    options.outputCapacity = sizeof(output);
    options.timeoutMilliseconds = QueryTimeoutMilliseconds;
    const platform::ProcessRunResult run = platform::RunProcess(info, options);
    if (!run.status) {
        return AddWorkerFailure(ignis::BakeWorkerFailure::NotStarted, run.status.nativeError,
                                diagnostics);
    }

    if (run.timedOut) {
        return AddWorkerFailure(ignis::BakeWorkerFailure::Stalled, QueryTimeoutMilliseconds,
                                diagnostics);
    }

    const bool hasExited = run.exit.kind == platform::ProcessExitKind::Exited;
    if (hasExited && run.exit.code == static_cast<uint32>(ignis::BakeWorkerExit::Unsupported)) {
        BakeDiagnostic diagnostic(detail::IgnisAllocator());
        diagnostic.code = IgnisDiagnosticCode::DenoiserMissing;
        diagnostic.severity = IgnisDiagnosticSeverity::Error;
        return diagnostics.TryPushBack(Move(diagnostic));
    }

    const StringView found = FindVersion(StringView(output, run.outputBytes));
    if (!hasExited || run.exit.code != static_cast<uint32>(ignis::BakeWorkerExit::Success) ||
        found.IsEmpty()) {
        return AddWorkerFailure(ignis::BakeWorkerFailure::Exited, run.exit.code, diagnostics);
    }

    return version.TryAssign(found);
}

} // namespace rocks::bake_session
