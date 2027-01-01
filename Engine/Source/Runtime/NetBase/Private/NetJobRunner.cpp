#include <NetBase/NetJobRunner.h>

#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <NetBase/NetMemory.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Platform/PlatformMath.h>
#include <Platform/Thread.h>
#include <Task/ParallelFor.h>
#include <Task/TaskLane.h>

namespace rocks::net {
namespace {

using JobInvoke = void (*)(void* body, usize index, uint32 worker) noexcept;

// 도는 본문이다. 0이면 본문 밖이다. 아래 JobBits는 본문의 번호 + 1이고 그 위는 Run의 번호다. Run의
// 번호는 40 bit라 초당 천 번을 돌아도 34년 동안 겹치지 않는다.
constexpr uint32 JobBits = 24;
thread_local constinit uint64 netJob = 0;
// 도는 본문이 받은 worker 번호다. 본문 안에서만 뜻이 있다.
thread_local constinit uint32 netJobWorker = 0;

// 프로세스의 Run마다 하나씩 오른다. NetJobClaim이 앞 Run의 것을 알아본다.
constinit uint64 netRunCount = 0;

// 본문 여럿을 잇달아 도는 동안의 문맥이다. 어느 방식이든 같다.
class NetJobScope {
public:
    explicit NetJobScope(Allocator& allocator) noexcept
        : lane_(TaskLane::Worker), allocator_(allocator) {
    }

    ~NetJobScope() noexcept {
        netJob = 0;
    }

    NetJobScope(const NetJobScope&) = delete;
    NetJobScope& operator=(const NetJobScope&) = delete;

private:
    TaskLaneScope lane_;
    ScopedNetAllocatorOverride allocator_;
};

// Run 하나다. 부른 스레드의 스택에 있다.
struct NetJobRun {
    void* body = nullptr;
    JobInvoke invoke = nullptr;
    usize count = 0;
    Allocator* allocator = nullptr;
    uint64 base = 0; // netJob의 Run 번호
    uint32 workers = 1;
    // Parallel에서 지금 쓰이는 worker 번호와 한 번이라도 쓰인 번호다.
    uint64 busy = 0;
    uint64 used = 0;
    uint64 workNs = 0;
    // 부동소수점 환경이 달라 고쳐 돈 횟수다.
    uint32 repaired = 0;

    // 스레드마다 환경이 다르면 같은 값이 다른 byte가 된다. 드라이버나 미들웨어가 바꿔 놓은
    // 스레드에서도 정한 환경으로 돌고, 끝나면 되돌린다.
    template <class Function>
    void RunExactly(Function&& function) noexcept {
        using Stored = RemoveReferenceT<Function>;
        if (platform::RunWithDeterministicFloatingPoint(
                [](void* context) noexcept { (*static_cast<Stored*>(context))(); }, &function)) {
            platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&repaired, uint32{1});
        }
    }

    void Call(usize index, uint32 worker) noexcept {
        netJob = base | (index + 1);
        netJobWorker = worker;
        invoke(body, index, worker);
    }

    // 쓰이지 않는 가장 작은 번호를 얻는다. 함께 도는 스레드는 workers를 넘지 않으므로 언제나 있다.
    // 앞서 이 번호를 쓴 스레드가 worker마다의 것에 쓴 것이 여기서 보인다.
    uint32 TakeWorker() noexcept {
        uint64 taken = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&busy);
        for (;;) {
            ROCKS_ASSERT(taken != NumericLimits<uint64>::Max());
            const uint32 worker = platform::PlatformMath::CountTrailingZeros64(~taken);
            ROCKS_ASSERT(worker < workers);
            if (platform::AtomicCompareExchangeWeak(&busy, taken, taken | uint64{1} << worker)) {
                return worker;
            }
        }
    }

    void RunBatch(usize begin, usize end) noexcept {
        const uint32 worker = TakeWorker();
        const uint64 startNs = platform::MonotonicNanoseconds();
        RunExactly([&]() noexcept {
            const NetJobScope scope(*allocator);
            for (usize index = begin; index < end; ++index) {
                Call(index, worker);
            }
        });

        platform::AtomicFetchAdd(&workNs, platform::MonotonicNanoseconds() - startNs);
        platform::AtomicFetchOr(&used, uint64{1} << worker);
        platform::AtomicFetchAnd(&busy, ~(uint64{1} << worker));
    }
};

void RunInOrder(void* context) noexcept {
    NetJobRun& run = *static_cast<NetJobRun*>(context);
    run.RunExactly([&]() noexcept {
        const NetJobScope scope(*run.allocator);
        for (usize index = 0; index < run.count; ++index) {
            run.Call(index, 0);
        }
    });
}

// ParallelFor가 helper마다 만드는 작은 함수의 자리다. 부른 스레드만 받아 가고, helper가 모두 끝난
// 뒤에 통째로 사라진다. 모자라면 그만큼 helper 없이 돈다.
class HelperMemory final : public Allocator {
public:
    Result<void*> Allocate(usize bytes, usize alignment, uint32 /*tag*/) noexcept override {
        if (used_ == NetJobRunner::MaxWorkers || bytes > SlotBytes || alignment > SlotBytes) {
            return Result<void*>::Failure(ErrorCode::CapacityExceeded);
        }

        return Result<void*>::Success(slots_[used_++].bytes);
    }

    // worker가 부르기도 한다.
    Result<void> Deallocate(void* /*address*/) noexcept override {
        return Result<void>::Success();
    }

private:
    static constexpr usize SlotBytes = 16;

    struct alignas(SlotBytes) Slot {
        unsigned char bytes[SlotBytes];
    };

    Slot slots_[NetJobRunner::MaxWorkers];
    uint32 used_ = 0;
};

usize GreatestCommonDivisor(usize left, usize right) noexcept {
    while (right != 0) {
        const usize rest = left % right;
        left = right;
        right = rest;
    }

    return left;
}

void RunShuffled(NetJobRun& run, RandomStream& random) noexcept {
    // count와 서로소인 걸음은 모든 번호를 한 번씩 지난다. 할당 없이 순서를 섞는다.
    const uint32 bound = static_cast<uint32>(run.count);
    usize step = usize{random.NextUInt32Below(bound)} + 1;
    while (GreatestCommonDivisor(step, run.count) != 1) {
        ++step;
    }

    usize index = random.NextUInt32Below(bound);
    for (usize done = 0; done < run.count; ++done) {
        run.Call(index, random.NextUInt32Below(run.workers));
        index = (index + step) % run.count;
    }
}

} // namespace

void NetJobRunner::SetWorkers(WorkerScheduler* scheduler) noexcept {
    RequireOutsideJob("NetJobRunner::SetWorkers was called from the body of a run");
    scheduler_ = scheduler;
    // 부른 스레드도 함께 돈다.
    parallelWorkers_ =
        scheduler != nullptr ? math::Min(scheduler->Stats().workerCount, MaxWorkers - 1) + 1 : 1;
}

void NetJobRunner::SetParallel() noexcept {
    mode_ = NetJobMode::Parallel;
}

void NetJobRunner::SetSerial() noexcept {
    mode_ = NetJobMode::Serial;
}

void NetJobRunner::SetShuffled(uint64 seed, uint32 workers) noexcept {
    mode_ = NetJobMode::Shuffled;
    seed_ = seed;
    runs_ = 0;
    shuffledWorkers_ = math::Clamp(workers, uint32{1}, MaxWorkers);
}

void NetJobRunner::SetElsewhere() noexcept {
    mode_ = NetJobMode::Elsewhere;
}

uint32 NetJobRunner::WorkerCount() const noexcept {
    switch (mode_) {
    case NetJobMode::Parallel:
        return parallelWorkers_;
    case NetJobMode::Shuffled:
        return shuffledWorkers_;
    case NetJobMode::Serial:
    case NetJobMode::Elsewhere:
        break;
    }

    return 1;
}

bool NetJobRunner::IsInJob() noexcept {
    return netJob != 0;
}

void NetJobRunner::RequireOutsideJob(const char* message) noexcept {
    if (IsInJob()) {
        platform::Fatal(message);
    }
}

void NetJobRunner::RequireWorker(uint32 worker, const char* message) noexcept {
    if (IsInJob() && worker != netJobWorker) {
        platform::Fatal(message);
    }
}

void NetJobRunner::RunErased(usize count, void* body, Invoke invoke) noexcept {
    RequireOutsideJob("NetJobRunner::Run was called from the body of another run");
    times_ = {};
    if (count == 0) {
        return;
    }

    if (count >= uint64{1} << JobBits) {
        platform::Fatal("NetJobRunner::Run was given more jobs than it can number");
    }

    NetJobRun run{.body = body, .invoke = invoke, .count = count, .allocator = &NetAllocator()};
    run.base = (platform::AtomicFetchAdd(&netRunCount, uint64{1}) + 1) << JobBits;
    run.workers = WorkerCount();
    const uint64 startNs = platform::MonotonicNanoseconds();
    switch (mode_) {
    case NetJobMode::Parallel: {
        if (run.workers == 1) {
            RunInOrder(&run);
            break;
        }

        HelperMemory memory;
        // 본문이 오류를 돌려주지 않으므로 실패하지 않는다. helper를 얻지 못하면 이 스레드가 모두
        // 한다.
        (void)ParallelFor(*scheduler_, memory, count,
                          [&run](usize begin, usize end) noexcept { run.RunBatch(begin, end); },
                          {.maxHelpers = run.workers - 1});
        times_ = {.workNs = run.workNs,
                  .elapsedNs = platform::MonotonicNanoseconds() - startNs,
                  .workers = platform::PlatformMath::PopCount64(run.used),
                  .repaired = run.repaired};
        return;
    }
    case NetJobMode::Serial:
        RunInOrder(&run);
        break;
    case NetJobMode::Shuffled: {
        RandomStream random(seed_, ++runs_);
        run.RunExactly([&]() noexcept {
            const NetJobScope scope(*run.allocator);
            RunShuffled(run, random);
        });
        break;
    }
    case NetJobMode::Elsewhere: {
        platform::Thread thread;
        if (thread.Start(&RunInOrder, &run, {.name = "NetJob"}) !=
                platform::ThreadStatus::Success ||
            thread.Join() != platform::ThreadStatus::Success) {
            platform::Fatal("NetJobRunner could not run its jobs on another thread");
        }

        break;
    }
    }

    const uint64 elapsedNs = platform::MonotonicNanoseconds() - startNs;
    times_ = {.workNs = elapsedNs, .elapsedNs = elapsedNs, .workers = 1, .repaired = run.repaired};
}

bool NetJobClaim::IsMine() const noexcept {
    return netJob == 0 || platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&job_) == netJob;
}

void NetJobClaim::Take(const char* message) noexcept {
    if (netJob == 0) {
        return;
    }

    // 둘이 함께 들어와도 하나는 다른 것을 본다.
    const uint64 previous = platform::AtomicExchange(&job_, netJob);
    if (previous != netJob && previous >> JobBits == netJob >> JobBits) {
        platform::Fatal(message);
    }
}

} // namespace rocks::net
