#pragma once

#include <Core/Containers/Array.h>
#include <Ignis/BakeWorkerRunStatus.h>
#include <IgnisCore/Backend/BakeResultFile.h>
#include <IgnisCore/Worker/BakeRunDiagnostic.h>

namespace rocks {

struct ROCKS_IGNIS_API BakeWorkerRunResult {
    BakeWorkerRunResult() noexcept;

    BakeWorkerRunStatus status = BakeWorkerRunStatus::Failed;
    // worker가 쓴 result.rigr이다. status가 Ok일 때만 채운다.
    ignis::BakeResultFile file;
    // worker의 진단과 부모가 더한 IGN017·IGN018이다. MergeBakeRunDiagnostics로 추출 진단에 합친다.
    Array<ignis::BakeRunDiagnostic> diagnostics;
};

} // namespace rocks
