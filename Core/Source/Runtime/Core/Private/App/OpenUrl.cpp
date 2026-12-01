#include <Core/App/OpenUrl.h>

#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Platform/LaunchUrl.h>

namespace rocks {

namespace {

constexpr LogCategory LogOpenUrl{"Core.OpenUrl"};

const char* BrowserStepName(platform::UrlLaunchReport::BrowserStep step) noexcept {
    using Step = platform::UrlLaunchReport::BrowserStep;
    switch (step) {
    case Step::None:
        return "None";
    case Step::QueryCommand:
        return "QueryCommand";
    case Step::CommandShape:
        return "CommandShape";
    case Step::BuildCommandLine:
        return "BuildCommandLine";
    case Step::StartProcess:
        return "StartProcess";
    }

    return "Unknown";
}

} // namespace

Result<void> OpenUrl(const UrlPolicy& policy, StringView url) noexcept {
    if (const UrlVerdict verdict = policy.Check(url); verdict != UrlVerdict::Allowed) {
        Log::Warning(LogOpenUrl, "The URL {Url} was refused by the URL policy: {Verdict}", url,
                     UrlVerdictName(verdict));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    platform::UrlLaunchReport report;
    const platform::FileStatus status = platform::LaunchUrl(url.Data(), url.ByteCount(), report);
    // 브라우저 직접 실행이 안 돼 셸로 넘어갔으면 그 원인을 남긴다(성공이어도).
    if (report.browserStep != platform::UrlLaunchReport::BrowserStep::None) {
        Log::Warning(LogOpenUrl,
                     "The default browser could not be started directly ({Step}, OS error "
                     "{Error}); the URL was handed to the shell",
                     BrowserStepName(report.browserStep), report.browserError);
    }

    if (!status) {
        const ErrorCode error = FileErrorCode(status);
        Log::Warning(LogOpenUrl, "The URL {Url} could not be opened: {Error} (OS error {Native})",
                     url, ErrorCodeName(error), status.nativeError);
        return Result<void>::Failure(error);
    }

    return Result<void>::Success();
}

} // namespace rocks
