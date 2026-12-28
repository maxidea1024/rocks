#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshBatchSummary.h"

#include <LevelMeshBatching/MeshBatchReport.h>

namespace rocks::editor {

void MeshBatchSummary::Add(const MeshBatchReport& report) noexcept {
    if (report.isUpToDate) {
        ++upToDate;
    } else {
        ++updated;
    }

    leftOut += static_cast<uint32>(report.skipped.Size());
}

void MeshBatchSummary::AddFailure(StringView name, ErrorCode error, AssetDiagnosticCode diagnostic,
                                  bool nothingToBatch) noexcept {
    ++failed;
    if (failed > 1) {
        return;
    }

    // 이름을 담지 못해도 오류는 알린다.
    (void)firstFailure.TryAssign(name);
    firstError = error;
    firstDiagnostic = diagnostic;
    firstHasNothingToBatch = nothingToBatch;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
