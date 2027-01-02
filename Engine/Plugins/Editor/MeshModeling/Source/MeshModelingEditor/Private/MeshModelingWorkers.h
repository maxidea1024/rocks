#pragma once

#include <Core/Result.h>
#include <Task/WorkerScheduler.h>

namespace rocks::editor {

// 도구의 계산이 도는 worker다(Docs/Design/MeshModeling 2.4절). 모듈이 하나를 갖고 모든 창이 나눠
// 쓴다. 처음 쓸 때 띄운다. 셸 UI 스레드 전용이다.
//
// 수명: 도구 세션보다 오래 산다.
class MeshModelingWorkers {
public:
    explicit MeshModelingWorkers(Allocator& allocator) noexcept : workers_(allocator) {
    }
    ~MeshModelingWorkers() noexcept;

    MeshModelingWorkers(const MeshModelingWorkers&) = delete;
    MeshModelingWorkers& operator=(const MeshModelingWorkers&) = delete;

    // 오류: 처음 띄울 때 worker 시작의 오류(다음에 다시 해 본다).
    Result<WorkerScheduler*> Get() noexcept;

private:
    WorkerScheduler workers_;
    bool started_ = false;
};

} // namespace rocks::editor
