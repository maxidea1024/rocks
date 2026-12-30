#include <NetBase/NetJobRunner.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <NetBase/NetMemory.h>
#include <Platform/Fatal.h>
#include <Platform/Thread.h>
#include <Task/TaskLane.h>

namespace rocks::net {
namespace {

thread_local constinit bool isInNetJob = false;
// 도는 본문이 받은 번호다. 본문 안에서만 뜻이 있다.
thread_local constinit uint32 netJobWorker = 0;

// 본문을 도는 동안의 문맥이다. 어느 방식이든 같다.
class NetJobScope {
public:
    explicit NetJobScope(Allocator& allocator) noexcept
        : lane_(TaskLane::Worker), allocator_(allocator) {
        isInNetJob = true;
    }

    ~NetJobScope() noexcept {
        isInNetJob = false;
    }

    NetJobScope(const NetJobScope&) = delete;
    NetJobScope& operator=(const NetJobScope&) = delete;

private:
    TaskLaneScope lane_;
    ScopedNetAllocatorOverride allocator_;
};

struct ElsewhereRun {
    void* body = nullptr;
    void (*invoke)(void* body, usize index, uint32 worker) noexcept = nullptr;
    usize count = 0;
    Allocator* allocator = nullptr;
};

void RunElsewhere(void* context) noexcept {
    const ElsewhereRun& run = *static_cast<const ElsewhereRun*>(context);
    const NetJobScope scope(*run.allocator);
    for (usize index = 0; index < run.count; ++index) {
        netJobWorker = 0;
        run.invoke(run.body, index, 0);
    }
}

usize GreatestCommonDivisor(usize left, usize right) noexcept {
    while (right != 0) {
        const usize rest = left % right;
        left = right;
        right = rest;
    }

    return left;
}

} // namespace

void NetJobRunner::SetSerial() noexcept {
    mode_ = NetJobMode::Serial;
    workers_ = 1;
}

void NetJobRunner::SetShuffled(uint64 seed, uint32 workers) noexcept {
    mode_ = NetJobMode::Shuffled;
    seed_ = seed;
    runs_ = 0;
    workers_ = math::Clamp(workers, uint32{1}, MaxWorkers);
}

void NetJobRunner::SetElsewhere() noexcept {
    mode_ = NetJobMode::Elsewhere;
    workers_ = 1;
}

bool NetJobRunner::IsInJob() noexcept {
    return isInNetJob;
}

void NetJobRunner::RequireOutsideJob(const char* message) noexcept {
    if (isInNetJob) {
        platform::Fatal(message);
    }
}

void NetJobRunner::RequireWorker(uint32 worker, const char* message) noexcept {
    if (isInNetJob && worker != netJobWorker) {
        platform::Fatal(message);
    }
}

void NetJobRunner::RunErased(usize count, void* body, Invoke invoke) noexcept {
    RequireOutsideJob("NetJobRunner::Run was called from the body of another run");
    if (count == 0) {
        return;
    }

    Allocator& allocator = NetAllocator();
    if (mode_ == NetJobMode::Elsewhere) {
        ElsewhereRun run{.body = body, .invoke = invoke, .count = count, .allocator = &allocator};
        platform::Thread thread;
        if (thread.Start(&RunElsewhere, &run, {.name = "NetJob"}) !=
                platform::ThreadStatus::Success ||
            thread.Join() != platform::ThreadStatus::Success) {
            platform::Fatal("NetJobRunner could not run its jobs on another thread");
        }

        return;
    }

    const NetJobScope scope(allocator);
    if (mode_ == NetJobMode::Serial) {
        for (usize index = 0; index < count; ++index) {
            netJobWorker = 0;
            invoke(body, index, 0);
        }

        return;
    }

    // count와 서로소인 걸음은 모든 번호를 한 번씩 지난다. 할당 없이 순서를 섞는다.
    RandomStream random(seed_, ++runs_);
    const uint32 bound = static_cast<uint32>(math::Min(count, usize{NumericLimits<uint32>::Max()}));
    usize step = usize{random.NextUInt32Below(bound)} + 1;
    while (GreatestCommonDivisor(step, count) != 1) {
        ++step;
    }

    usize index = random.NextUInt32Below(bound);
    for (usize done = 0; done < count; ++done) {
        netJobWorker = random.NextUInt32Below(workers_);
        invoke(body, index, netJobWorker);
        index = (index + step) % count;
    }
}

} // namespace rocks::net
