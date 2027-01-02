#include <Base/Compiler.h>
#include <NetBots/NetBotCrowd.h>

#include "NetBotGroup.h"

#include <Core/Move.h>
#include <NetSocket/NetConditionSimulator.h>
#include <Platform/Clock.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>

namespace rocks::net {
namespace {

constexpr uint64 PublishNs = 100'000'000;
// 이름 뒤에 붙는 번호의 자릿수다(NetBotMaxCount).
constexpr usize MaxNumberBytes = 5;

ErrorCode CheckCrowd(const NetBotCrowdDesc& desc, const NetBotTarget& target) noexcept {
    const bool isInRange = desc.count != 0 && desc.count <= NetBotMaxCount && desc.tickRate != 0 &&
                           desc.tickRate <= NetBotMaxPerSecond && desc.joinRate != 0 &&
                           desc.joinRate <= NetBotMaxPerSecond && desc.threads <= NetBotMaxThreads;
    const bool hasTokens = !desc.tokens.IsEmpty();
    if (!isInRange || (hasTokens && (target.secret || desc.tokens.Size() < desc.count)) ||
        !IsNetBotNamePrefix(desc.namePrefix.View()) ||
        !IsNetSessionText(desc.buildId.View(), NetMaxBuildIdBytes)) {
        return ErrorCode::InvalidArgument;
    }

#if !ROCKS_WITH_NET_SIMULATION
    if (desc.conditions != NetSimulationConditions{}) {
        return ErrorCode::Unsupported;
    }
#endif

    return ErrorCode::None;
}

uint32 ThreadsFor(const NetBotCrowdDesc& desc) noexcept {
    uint32 threads = desc.threads;
    if (threads == 0) {
        threads = (desc.count + NetBotsPerThread - 1) / NetBotsPerThread;
        threads = threads < NetBotMaxThreads ? threads : NetBotMaxThreads;
    }

    return threads < desc.count ? threads : desc.count;
}

} // namespace

bool IsNetBotNamePrefix(StringView text) noexcept {
    return IsNetSessionText(text, NetMaxPlayerNameBytes - MaxNumberBytes);
}

NetBotCrowdStatus::NetBotCrowdStatus() noexcept {
    rttMs.firstBound = NetHistogramFirstBound(NetStatUnit::Milliseconds);
}

void NetBotCrowdStatus::Merge(const NetBotCrowdStatus& other) noexcept {
    waiting += other.waiting;
    joining += other.joining;
    playing += other.playing;
    left += other.left;
    failed += other.failed;
    returning += other.returning;
    neverPlayed += other.neverPlayed;
    waitingForLevels += other.waitingForLevels;
    travels += other.travels;
    retries += other.retries;
    for (uint32 reason = 0; reason < NetCloseReasonCount; ++reason) {
        reasons[reason] += other.reasons[reason];
    }

    errors += other.errors;
    lastError = other.lastError != ErrorCode::None ? other.lastError : lastError;
    playingNs += other.playingNs;
    receivedBytes += other.receivedBytes;
    stateFrames += other.stateFrames;
    rpcFrames += other.rpcFrames;
    stateGapMs.Merge(other.stateGapMs);
    rttMs.Merge(other.rttMs);
    probes += other.probes;
    lostProbes += other.lostProbes;
    loadedLevels += other.loadedLevels;
    skippedLevels += other.skippedLevels;
    steps += other.steps;
    lateSteps += other.lateSteps;
    stalledSteps += other.stalledSteps;
    longestLateMs = other.longestLateMs > longestLateMs ? other.longestLateMs : longestLateMs;
}

// 부르는 쪽이 봇의 스레드에 넘기는 것이다.
struct NetBotCrowd::Shared {
    NetBotCrowdDesc desc; // 시작한 뒤에는 바뀌지 않는다
    platform::Mutex mutex;
    NetBotTarget target ROCKS_GUARDED_BY(mutex);
    SharedPtr<const NetLevelRoster> roster ROCKS_GUARDED_BY(mutex);
    bool isLeaving ROCKS_GUARDED_BY(mutex) = false;
    bool isStopping ROCKS_GUARDED_BY(mutex) = false;
    // 위의 것이 바뀔 때마다 는다. 봇의 스레드는 차례마다 이것만 본다.
    platform::Atomic<uint64> revision{1};
};

struct NetBotCrowd::Worker {
    Worker(Shared& owner, UniquePtr<NetBotGroup> bots, uint64 startNs) noexcept
        : shared(owner), group(Move(bots)), pacer(startNs, owner.desc.tickRate) {
    }

    static void Run(void* context) noexcept {
        static_cast<Worker*>(context)->RunUntilStopped();
    }

    void RunUntilStopped() noexcept {
        platform::PreciseSleeper sleeper;
        (void)sleeper.Initialize(); // 못 만들면 거칠게 잔다. 늦음으로 드러난다
        for (uint64 seen = 0;;) {
            const uint64 nowNs = platform::MonotonicNanoseconds();
            if (nowNs < pacer.NextNs()) {
                sleeper.SleepNanoseconds(pacer.NextNs() - nowNs);
                continue;
            }

            if (!Follow(seen)) {
                break;
            }

            group->Step(pacer.Take(nowNs), nowNs);
            if (nowNs - publishedNs >= PublishNs) {
                publishedNs = nowNs;
                Publish();
            }
        }

        Publish();
        group.Reset(); // 봇은 만든 스레드에서 없앤다
    }

    // 부르는 쪽이 넘긴 것을 옮긴다. 끝내라고 했으면 거짓이다.
    bool Follow(uint64& seen) noexcept {
        const uint64 revision = shared.revision.Load<platform::MemoryOrder::Acquire>();
        if (revision == seen) {
            return true;
        }

        seen = revision;
        NetBotTarget target;
        SharedPtr<const NetLevelRoster> roster;
        bool isLeaving = false;
        {
            platform::LockGuard guard(shared.mutex);
            if (shared.isStopping) {
                return false;
            }

            target = shared.target;
            roster = shared.roster;
            isLeaving = shared.isLeaving;
        }

        group->Retarget(target);
        group->FollowLevels(roster);
        if (isLeaving) {
            group->Leave();
        }

        return true;
    }

    void Publish() noexcept {
        const NetBotCrowdStatus made = group->Status();
        platform::LockGuard guard(mutex);
        status = made;
    }

    Shared& shared;
    UniquePtr<NetBotGroup> group; // 돌기 시작하면 봇의 스레드만 만진다
    NetBotPacer pacer;
    uint64 publishedNs = 0;
    platform::Mutex mutex;
    NetBotCrowdStatus status ROCKS_GUARDED_BY(mutex);
    platform::Thread thread;
};

NetBotCrowd::NetBotCrowd() noexcept = default;

NetBotCrowd::~NetBotCrowd() noexcept {
    Stop();
}

Result<void> NetBotCrowd::TryStart(NetBotCrowdDesc desc, const NetBotTarget& target) noexcept {
    if (shared_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (const ErrorCode wrong = CheckCrowd(desc, target); wrong != ErrorCode::None) {
        return Result<void>::Failure(wrong);
    }

    auto shared = UniquePtr<Shared>::TryMake(NetAllocator());
    if (!shared) {
        return Result<void>::Failure(shared.Error());
    }

    shared_ = Move(shared.Value());
    shared_->desc = Move(desc);
    if (auto started = TryStartWorkers(target); !started) {
        Stop();
        workers_.Clear();
        shared_.Reset();
        return started;
    }

    return Result<void>::Success();
}

Result<void> NetBotCrowd::TryStartWorkers(const NetBotTarget& target) noexcept {
    {
        platform::LockGuard guard(shared_->mutex);
        shared_->target = target;
    }

    const uint32 threads = ThreadsFor(shared_->desc);
    if (auto reserved = workers_.TryReserve(threads); !reserved) {
        return reserved;
    }

    const uint64 startNs = platform::MonotonicNanoseconds();
    const uint64 turnNs = 1'000'000'000 / shared_->desc.tickRate / NetBotPhases;
    for (uint32 index = 0; index < threads; ++index) {
        auto group = UniquePtr<NetBotGroup>::TryMake(
            NetAllocator(),
            NetBotGroupDesc{
                .crowd = &shared_->desc, .first = index, .stride = threads, .startNs = startNs});
        if (!group) {
            return Result<void>::Failure(group.Error());
        }

        if (auto ready = group.Value()->TryInitialize(); !ready) {
            return ready;
        }

        // 스레드끼리도 어긋나게 깨운다.
        auto worker = UniquePtr<Worker>::TryMake(NetAllocator(), *shared_, Move(group.Value()),
                                                 startNs + turnNs * index / threads);
        if (!worker) {
            return Result<void>::Failure(worker.Error());
        }

        worker.Value()->Publish(); // 돌기 전에 읽어도 모두 기다리는 것으로 보인다
        (void)workers_.TryPushBack(Move(worker.Value())); // 자리는 앞에서 잡았다
    }

    platform::ThreadOptions options;
    options.name = "NetBots";
    for (UniquePtr<Worker>& worker : workers_) {
        if (worker->thread.Start(&Worker::Run, worker.Get(), options) !=
            platform::ThreadStatus::Success) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }
    }

    return Result<void>::Success();
}

void NetBotCrowd::Retarget(const NetBotTarget& target) noexcept {
    if (shared_) {
        platform::LockGuard guard(shared_->mutex);
        shared_->target = target;
        (void)shared_->revision.FetchAdd<platform::MemoryOrder::Release>(1);
    }
}

void NetBotCrowd::FollowLevels(SharedPtr<const NetLevelRoster> roster) noexcept {
    // 온전하지 않은 것을 담으면 뒤에 붙는 봇이 앞의 온전한 것을 받지 못한다.
    if (shared_ && roster && roster->isComplete) {
        SharedPtr<const NetLevelRoster> replaced; // 잠금 밖에서 없앤다
        platform::LockGuard guard(shared_->mutex);
        replaced = Move(shared_->roster);
        shared_->roster = Move(roster);
        (void)shared_->revision.FetchAdd<platform::MemoryOrder::Release>(1);
    }
}

void NetBotCrowd::Leave() noexcept {
    if (shared_) {
        platform::LockGuard guard(shared_->mutex);
        shared_->isLeaving = true;
        (void)shared_->revision.FetchAdd<platform::MemoryOrder::Release>(1);
    }
}

NetBotCrowdStatus NetBotCrowd::Status() const noexcept {
    NetBotCrowdStatus sum;
    for (const UniquePtr<Worker>& worker : workers_) {
        platform::LockGuard guard(worker->mutex);
        sum.Merge(worker->status);
    }

    return sum;
}

uint32 NetBotCrowd::ThreadCount() const noexcept {
    return static_cast<uint32>(workers_.Size());
}

void NetBotCrowd::Stop() noexcept {
    if (!shared_) {
        return;
    }

    {
        platform::LockGuard guard(shared_->mutex);
        shared_->isStopping = true;
        (void)shared_->revision.FetchAdd<platform::MemoryOrder::Release>(1);
    }

    for (UniquePtr<Worker>& worker : workers_) {
        if (worker->thread.IsJoinable()) {
            (void)worker->thread.Join();
        }
    }
}

} // namespace rocks::net
