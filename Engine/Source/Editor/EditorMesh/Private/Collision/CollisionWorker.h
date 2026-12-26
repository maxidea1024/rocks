#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Task/WorkerScheduler.h>

namespace rocks::editor {

// 충돌 나누기가 도는 worker 하나다(Docs/Design/MeshEditor 16.4절 12). 모듈의 창들이 함께 쓰고, 처음
// 쓸 때 만든다. 만든 스레드에서만 부른다.
//
// 사용 예:
//   auto scheduler = worker.Start();
//   if (scheduler) { run.Start(*scheduler.Value(), points, triangles, settings); }
//   // 모듈을 내릴 때(창을 모두 놓은 뒤)
//   worker.Stop();
class CollisionWorker final {
public:
    // allocator는 여러 스레드의 동시 호출을 받아야 한다.
    explicit CollisionWorker(Allocator& allocator) noexcept : scheduler_(allocator) {
    }

    ~CollisionWorker() noexcept {
        Stop();
    }

    CollisionWorker(const CollisionWorker&) = delete;
    CollisionWorker& operator=(const CollisionWorker&) = delete;

    // 도는 worker를 준다(없으면 만든다). Stop까지 유효하다. 오류: 스레드 만들기의 오류.
    Result<WorkerScheduler*> Start() noexcept;
    // 도는 일을 취소하고 worker가 끝날 때까지 기다린다. 다시 Start해도 된다.
    void Stop() noexcept;

    bool IsStarted() const noexcept {
        return started_;
    }

private:
    WorkerScheduler scheduler_;
    bool started_ = false;
};

} // namespace rocks::editor
