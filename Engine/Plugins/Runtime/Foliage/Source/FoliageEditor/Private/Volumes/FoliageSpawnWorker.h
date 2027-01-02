#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <Task/WorkerScheduler.h>

namespace rocks {

// 숲을 계산하는 worker들이다(Docs/Design/Foliage 13.9절). 처음 쓸 때 스레드를 만든다. 만든
// 스레드에서만 부른다.
//
// 사용 예:
//   if (WorkerScheduler* const scheduler = worker.Start(); scheduler != nullptr) { ... }
//   worker.Stop(); // 쓰는 것을 모두 없앤 뒤에
class FoliageSpawnWorker {
public:
    // 계산이 편집기를 느리게 하지 않게 이보다 많이 쓰지 않는다.
    static constexpr uint32 MaxWorkers = 8;

    FoliageSpawnWorker() noexcept : scheduler_(FoliageAllocator()) {
    }

    ~FoliageSpawnWorker() noexcept {
        Stop();
    }

    FoliageSpawnWorker(const FoliageSpawnWorker&) = delete;
    FoliageSpawnWorker& operator=(const FoliageSpawnWorker&) = delete;

    // 도는 worker다. Stop까지 유효하다. 스레드를 만들지 못하면 Warning을 남기고 null이다. 그때는
    // 게임 스레드가 계산한다.
    WorkerScheduler* Start() noexcept;
    // 도는 일을 취소하고 끝나기를 기다린다. 다시 Start해도 된다.
    void Stop() noexcept;

    bool IsStarted() const noexcept {
        return isStarted_;
    }

private:
    WorkerScheduler scheduler_;
    bool isStarted_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
