#include "FindBakeWorker.h"

#include <Core/CompanionProgram.h>
#include <string.h>

namespace rocks::bake_worker {

StringView FindBakeWorker(StringView given, BakeWorkerPath& path) noexcept {
    constexpr StringView WorkerName = "IgnisWorker";
    if (!given.IsEmpty()) {
        return given;
    }

    return FindCompanionProgram(WorkerName, path.text, sizeof(path.text))
               ? StringView(path.text, strlen(path.text))
               : StringView();
}

} // namespace rocks::bake_worker
