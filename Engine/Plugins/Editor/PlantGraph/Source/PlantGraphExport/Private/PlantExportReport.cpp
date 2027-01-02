#include "PlantExportReport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>

namespace rocks::plant {

Result<void> PlantExportReport::StopAt(StringView what, StringView path, ErrorCode error,
                                       const AssetDiagnostic* diagnostic) noexcept {
    if (StopsRun(error)) {
        return Result<void>::Failure(error);
    }

    return diagnostic != nullptr && diagnostic->code != AssetDiagnosticCode::None
               ? Stop("{} {} ({}, {})", what, path, ErrorCodeName(error),
                      AssetDiagnosticName(diagnostic->code))
               : Stop("{} {} ({})", what, path, ErrorCodeName(error));
}

Result<void> PlantExportReport::StopAt(const PlantPlaceProblem& problem) noexcept {
    item_.issue = problem.issue;
    return problem.diagnostic.code != AssetDiagnosticCode::None
               ? Stop("{}: {} ({})", problem.path, PlantExportIssueMessage(problem.issue),
                      AssetDiagnosticName(problem.diagnostic.code))
               : Stop("{}: {}", problem.path, PlantExportIssueMessage(problem.issue));
}

Result<void> PlantExportReport::Settle(Result<void>&& done, StringView what,
                                       StringView path) noexcept {
    if (done) {
        return Move(done);
    }

    item_.state = PlantExportState::Failed;
    if (StopsRun(done.Error())) {
        return Move(done);
    }

    if (!item_.problem.IsEmpty()) {
        return Result<void>::Success();
    }

    auto stopped = StopAt(what, path, done.Error());
    return StopsRun(stopped.Error()) ? Move(stopped) : Result<void>::Success();
}

} // namespace rocks::plant
