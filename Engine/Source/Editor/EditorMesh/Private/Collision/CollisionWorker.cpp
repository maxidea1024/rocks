#include "CollisionWorker.h"

namespace rocks::editor {

Result<WorkerScheduler*> CollisionWorker::Start() noexcept {
    if (!started_) {
        if (auto started = scheduler_.Start({.workerCount = 1}); !started) {
            return Result<WorkerScheduler*>::Failure(started.Error());
        }

        started_ = true;
    }

    return Result<WorkerScheduler*>::Success(&scheduler_);
}

void CollisionWorker::Stop() noexcept {
    if (started_) {
        (void)scheduler_.Shutdown(WorkerShutdownMode::Cancel);
        started_ = false;
    }
}

} // namespace rocks::editor
