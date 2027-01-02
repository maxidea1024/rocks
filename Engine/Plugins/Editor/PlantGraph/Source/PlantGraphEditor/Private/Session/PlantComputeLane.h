#pragma once

#include "../Preview/PlantPreviewDraft.h"

#include <Base/Guid.h>
#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <PlantGraphTools/Graph/PlantGraphPlan.h>
#include <PlantGraphTools/Graph/PlantGraphRunner.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <Task/WorkerScheduler.h>

// 식물 그래프를 계산하는 전용 스레드다(Docs/Design/Foliage 21.4절).
namespace rocks::plant {

// 계산 하나의 결과다.
struct PlantComputeOutcome {
    explicit PlantComputeOutcome(Allocator& allocator) noexcept
        : problems(allocator), draft(allocator) {
    }

    // Submit이 돌려준 번호다.
    uint64 job = 0;
    // 실패하지 않았으면 None이다. 취소면 Cancelled다.
    ErrorCode error = ErrorCode::None;
    PlantValue value;
    // 경고들이고, 노드가 계산할 수 없어 실패했으면 끝에 그 까닭이 있다.
    Array<PlantGraphProblem> problems;
    PlantPreviewDraft draft;
    uint32 computedSteps = 0;
    float seconds = 0.0f;
};

// WorkerScheduler의 일로 계산하지 않는 까닭은, 일 안에서 부른 ParallelFor가 다른 작업자의 도움을
// 받지 못해 성장이 한 스레드로 돌기 때문이다. scheduler는 계산하는 노드에 넘긴다.
//
// 기다리는 계획은 하나다. 도는 동안 Submit을 또 부르면 아직 시작하지 않은 것을 새것으로 바꾼다.
//
// 사용 예:
//   PlantComputeLane lane(allocator, &scheduler);
//   if (auto started = lane.Start(); !started) { ... }
//   const uint64 job = lane.Submit(Move(plan), PlantComputeLane::Running::Cancel).Value();
//   ... 프레임마다 ...
//   if (UniquePtr<PlantComputeOutcome> outcome = lane.Take(); outcome && outcome->job == job) { ...
//   } lane.Stop();
//
// 스레드: 만든 스레드에서만 부른다. 수명: allocator는 받은 결과보다 오래 살고 아무 스레드에서나
// 부를 수 있어야 한다.
class PlantComputeLane {
public:
    // 돌고 있는 계산을 어떻게 할지다.
    enum class Running : uint8 {
        Finish,
        Cancel
    };

    // 계산하는 스레드에서, 일을 꺼낸 뒤 계산하기 전에 부른다. 시험이 여기서 멈춰 세운다.
    using BeforeRun = Delegate<void(uint64 job)>;

    explicit PlantComputeLane(Allocator& allocator, WorkerScheduler* scheduler = nullptr) noexcept;
    ~PlantComputeLane() noexcept;

    PlantComputeLane(const PlantComputeLane&) = delete;
    PlantComputeLane& operator=(const PlantComputeLane&) = delete;

    // 오류: 이미 시작했으면 AlreadyExists, 스레드를 만들 수 없으면 Unsupported.
    Result<void> Start(BeforeRun&& beforeRun = {}) noexcept;

    // 도는 계산을 취소하고 스레드가 끝나기를 기다린다. 받지 않은 결과는 버린다. 두 번 불러도 된다.
    void Stop() noexcept;

    // 계획의 첫 target을 계산한다. 오류: 시작하지 않았으면 NotReady, 할당 실패.
    Result<uint64> Submit(UniquePtr<PlantGraphPlan>&& plan, Running running) noexcept;

    using Task = Delegate<void(PlantGraphRunner& runner)>;

    // 계산하는 스레드에서 task를 한 번 부른다. 미리보기가 기억한 결과를 함께 쓰려고 실행기를
    // 빌린다. 도는 계산이 끝난 뒤, 기다리는 계획보다 먼저 한다. 끝나면 IsLent가 거짓이 된다. Stop은
    // 시작한 task가 끝나기를 기다리고 시작하지 않은 것은 부르지 않는다.
    //
    // 오류: 시작하지 않았으면 NotReady, 앞의 것이 끝나지 않았으면 Busy.
    Result<void> Lend(Task&& task) noexcept;
    bool IsLent() const noexcept;

    // 아직 시작하지 않은 task를 물린다. 물렸으면 참이고 IsLent가 거짓이 된다. 시작했으면 아무 일도
    // 없다.
    bool Recall() noexcept;

    // 기다리는 계획을 버리고 도는 계산을 취소한다.
    void Cancel() noexcept;

    // 다음 계산을 시작하기 전에 기억한 결과를 버린다.
    void ForgetResults() noexcept;

    // 끝난 결과 가운데 가장 새것이다. 없으면 null이다. 취소한 것도 나온다.
    UniquePtr<PlantComputeOutcome> Take() noexcept;

    // 기다리거나 도는 계산이 있는지다.
    bool IsBusy() const noexcept;

private:
    static void Enter(void* self) noexcept;
    void Loop() noexcept;
    void Run(const PlantGraphPlan& plan, const CancelToken& cancel,
             PlantComputeOutcome& out) noexcept;

    Allocator& allocator_;
    WorkerScheduler* scheduler_;
    BeforeRun beforeRun_;
    // 계산하는 스레드만 쓴다.
    PlantGraphRunner runner_;
    platform::Thread thread_;
    bool isStarted_ = false;

    mutable platform::Mutex mutex_;
    platform::ConditionVariable changed_;
    UniquePtr<PlantGraphPlan> waiting_ ROCKS_GUARDED_BY(mutex_);
    CancelSource waitingCancel_ ROCKS_GUARDED_BY(mutex_);
    CancelSource runningCancel_ ROCKS_GUARDED_BY(mutex_);
    Task task_ ROCKS_GUARDED_BY(mutex_);
    bool isLent_ ROCKS_GUARDED_BY(mutex_) = false;
    UniquePtr<PlantComputeOutcome> done_ ROCKS_GUARDED_BY(mutex_);
    uint64 lastJob_ ROCKS_GUARDED_BY(mutex_) = 0;
    bool isRunning_ ROCKS_GUARDED_BY(mutex_) = false;
    bool isStopping_ ROCKS_GUARDED_BY(mutex_) = false;
    bool forgets_ ROCKS_GUARDED_BY(mutex_) = false;
};

} // namespace rocks::plant
