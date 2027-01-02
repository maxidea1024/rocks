#include "FoliageSpawnWorker.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Platform/Thread.h>

namespace rocks {

WorkerScheduler* FoliageSpawnWorker::Start() noexcept {
    if (!isStarted_) {
        const uint32 half = static_cast<uint32>(platform::LogicalProcessorCount() / 2);
        const uint32 count = half < 1 ? 1 : (half > MaxWorkers ? MaxWorkers : half);
        if (auto started = scheduler_.Start({.workerCount = count}); !started) {
            Log::Warning(LogFoliageEditor,
                         "The foliage workers could not start, so the editor thread does their "
                         "work: {Error}",
                         ErrorCodeName(started.Error()));
            return nullptr;
        }

        isStarted_ = true;
    }

    return &scheduler_;
}

void FoliageSpawnWorker::Stop() noexcept {
    if (isStarted_) {
        (void)scheduler_.Shutdown(WorkerShutdownMode::Cancel);
        isStarted_ = false;
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
