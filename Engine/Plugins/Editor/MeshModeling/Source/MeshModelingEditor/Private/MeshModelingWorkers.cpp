#include "MeshModelingWorkers.h"

#include "MeshModelingEditorLog.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

MeshModelingWorkers::~MeshModelingWorkers() noexcept {
    if (!started_) {
        return;
    }

    // 도구가 버린 계산이 남아 있을 수 있다. 시작한 것은 취소를 보고 멈춘다.
    if (auto stopped = workers_.Shutdown(WorkerShutdownMode::Cancel); !stopped) {
        Log::Error(LogMeshModelingEditor,
                   "The mesh tool workers did not shut down cleanly ({Error})",
                   ErrorCodeName(stopped.Error()));
    }
}

Result<WorkerScheduler*> MeshModelingWorkers::Get() noexcept {
    if (!started_) {
        // 창마다 켜진 도구는 하나이고, 설정이 바뀌면 앞의 계산을 버린다. 둘이면 버린 계산이 멈추는
        // 동안 새 계산을 시작할 수 있다.
        if (auto started = workers_.Start(WorkerSchedulerConfig{.workerCount = 2}); !started) {
            return Result<WorkerScheduler*>::Failure(started.Error());
        }

        started_ = true;
    }

    return Result<WorkerScheduler*>::Success(&workers_);
}

} // namespace rocks::editor
