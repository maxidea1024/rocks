#include <RenderBase/PipelineCompiler.h>

#include "PipelineCacheEntry.h"
#include "PipelineMake.h"
#include "RemovedPipelines.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/Thread.h>
#include <RenderBase/PipelineCache.h>

namespace rocks::render {

namespace pipeline_compiler_detail {

constexpr LogCategory LogPipelineCompiler{"Pipeline"};

// 내린 우선순위를 다시 올릴 수 있는 OS인가다. 올리지 못하는 곳(Linux에서 nice를 낮출 권한이 없을
// 때)에서 내리면, 낮은 채로 장치 잠금을 쥐어 렌더 lane까지 멈춘다.
struct PriorityProbe {
    static void Run(void* context) noexcept {
        static_cast<PriorityProbe*>(context)->restores =
            platform::TrySetCurrentThreadPriority(platform::ThreadPriority::BelowNormal) &&
            platform::TrySetCurrentThreadPriority(platform::ThreadPriority::Normal);
    }

    bool restores = false;
};

// 올리지 못하면 내린 채로 남으므로, 곧 끝날 스레드에서 해 본다.
bool CanRestorePriority() noexcept {
    PriorityProbe probe;
    platform::Thread thread;
    platform::ThreadOptions options;
    options.name = "Pipeline priority probe";
    return thread.Start(&PriorityProbe::Run, &probe, options) == platform::ThreadStatus::Success &&
           thread.Join() == platform::ThreadStatus::Success && probe.restores;
}

// 하드웨어 스레드의 75%(올림), 적어도 둘이다(UE PipelineStateCache.cpp의 기본값과 같다).
uint32 ThreadCountFor(uint32 requested, uint32 hardware) noexcept {
    const uint32 automatic = (hardware * 3 + 3) / 4;
    const uint32 wanted = requested != 0 ? requested : automatic < 2 ? 2u : automatic;
    return wanted < PipelineCompiler::MaxThreads ? wanted : PipelineCompiler::MaxThreads;
}

} // namespace pipeline_compiler_detail

struct PipelineCompiler::Worker {
    static void Entry(void* context) noexcept {
        Worker& self = *static_cast<Worker*>(context);
        self.owner->Run(self);
    }

    PipelineCompiler* owner = nullptr;
    platform::Thread thread;
};

PipelineCompiler::PipelineCompiler(Allocator& allocator, graphics::Device& device) noexcept
    : allocator_(allocator), device_(device),
      supported_(device.Info().pipelineCompile == graphics::PipelineCompileMode::Concurrent),
      workers_(allocator) {
}

PipelineCompiler::~PipelineCompiler() noexcept {
    Close();
    ROCKS_ASSERT(caches_ == nullptr);
}

void PipelineCompiler::ApplySettings(const PipelinePrewarmSettings& settings) noexcept {
    RemovedPipelines removed(device_);
    platform::LockGuard lock(gate_);
    const bool forgets = settings.retryFailed && !settings_.retryFailed;
    settings_ = settings;
    for (PipelineCache* cache = forgets ? caches_ : nullptr; cache != nullptr;
         cache = cache->nextAttached_) {
        cache->ForgetFailuresLocked(removed);
    }
}

Result<void> PipelineCompiler::Prepare() noexcept {
    if (!supported_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    platform::LockGuard start(startGate_);
    uint32 threads = 0;
    {
        platform::LockGuard lock(gate_);
        if (closed_) {
            return Result<void>::Failure(ErrorCode::Destroyed);
        }

        if (!settings_.enabled) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        threads = settings_.threads;
    }

    if (!started_) {
        started_ = true;
        StartThreads(
            pipeline_compiler_detail::ThreadCountFor(threads, platform::LogicalProcessorCount()));
    }

    if (!workers_.IsEmpty()) {
        return Result<void>::Success();
    }

    platform::LockGuard lock(gate_);
    closed_ = true;
    return Result<void>::Failure(ErrorCode::Destroyed);
}

void PipelineCompiler::StartThreads(uint32 wanted) noexcept {
    lowersPriority_ = pipeline_compiler_detail::CanRestorePriority();
    platform::ThreadOptions options;
    options.name = "Pipeline compiler";
    for (uint32 index = 0; index < wanted; ++index) {
        auto worker = UniquePtr<Worker>::TryMake(allocator_);
        if (!worker || !workers_.TryEnsureCapacity(workers_.Size() + 1)) {
            break;
        }

        worker.Value()->owner = this;
        if (worker.Value()->thread.Start(&Worker::Entry, worker.Value().Get(), options) !=
            platform::ThreadStatus::Success) {
            break;
        }

        (void)workers_.TryPushBack(Move(worker.Value()));
    }

    threadCount_.Store<platform::MemoryOrder::Release>(static_cast<uint32>(workers_.Size()));
    if (workers_.IsEmpty()) {
        Log::Error(pipeline_compiler_detail::LogPipelineCompiler,
                   "No pipeline compile thread could be started; pipelines are created when they "
                   "are first drawn");
    }
}

void PipelineCompiler::Run(Worker& worker) noexcept {
    while (true) {
        // 로그는 잠금을 놓은 뒤에 적는다.
        PipelineMakeResult made;
        platform::LockGuard lock(gate_);
        // 여기서 지우는 항목에는 파이프라인이 없으므로 잠금 안에서 해제한다. 잠금을 놓은 뒤에는
        // 캐시도, 캐시가 쓰던 allocator도 사라졌을 수 있다.
        RemovedPipelines removed(device_);
        PipelineCacheEntry* entry = NextReadyLocked();
        while (!closed_ && entry == nullptr) {
            (void)available_.Wait(gate_);
            entry = NextReadyLocked();
        }

        if (closed_) {
            return;
        }

        // 만드는 동안에는 잠금을 놓는다.
        ++compiling_;
        entry->cache->CompileQueued(*entry, worker.thread, lowersPriority_, made, removed);
        --compiling_;
        // 장치를 잃으면 나머지도 모두 실패한다. 기다리는 쪽이 멈추지 않게 지운다.
        if (!closed_ && device_.IsLost()) {
            StopLocked(removed);
        }
    }
}

void PipelineCompiler::StopLocked(RemovedPipelines& removed) noexcept {
    closed_ = true;
    while (queued_ != 0) {
        PipelineCacheEntry& entry = *NextLocked();
        entry.cache->RemoveLocked(entry, removed);
    }

    available_.NotifyAll();
}

void PipelineCompiler::Close() noexcept {
    platform::LockGuard start(startGate_);
    {
        RemovedPipelines removed(device_);
        platform::LockGuard lock(gate_);
        StopLocked(removed);
    }

    for (UniquePtr<Worker>& worker : workers_) {
        (void)worker->thread.Join();
    }

    workers_.Clear();
    threadCount_.Store<platform::MemoryOrder::Release>(0);
}

uint32 PipelineCompiler::PendingRequired() const noexcept {
    return pendingRequired_.Load<platform::MemoryOrder::Acquire>();
}

usize PipelineCompiler::QueuedCount() const noexcept {
    platform::LockGuard lock(gate_);
    return queued_;
}

usize PipelineCompiler::UnfinishedCount() const noexcept {
    platform::LockGuard lock(gate_);
    return queued_ + compiling_;
}

uint32 PipelineCompiler::ThreadCount() const noexcept {
    return threadCount_.Load<platform::MemoryOrder::Acquire>();
}

void PipelineCompiler::AttachLocked(PipelineCache& cache) noexcept {
    cache.nextAttached_ = caches_;
    if (caches_ != nullptr) {
        caches_->previousAttached_ = &cache;
    }

    caches_ = &cache;
}

void PipelineCompiler::DetachLocked(PipelineCache& cache) noexcept {
    (cache.previousAttached_ != nullptr ? cache.previousAttached_->nextAttached_ : caches_) =
        cache.nextAttached_;
    if (cache.nextAttached_ != nullptr) {
        cache.nextAttached_->previousAttached_ = cache.previousAttached_;
    }
}

void PipelineCompiler::EnqueueLocked(PipelineCacheEntry& entry,
                                     PipelinePriority priority) noexcept {
    Queue& queue = queues_[static_cast<usize>(priority)];
    entry.priority = priority;
    entry.previous = queue.last;
    entry.next = nullptr;
    (queue.last != nullptr ? queue.last->next : queue.first) = &entry;
    queue.last = &entry;
    ++queued_;
    MarkRequiredLocked(entry, priority == PipelinePriority::Required);
    available_.NotifyOne();
}

void PipelineCompiler::UnlinkLocked(PipelineCacheEntry& entry) noexcept {
    Queue& queue = queues_[static_cast<usize>(entry.priority)];
    (entry.previous != nullptr ? entry.previous->next : queue.first) = entry.next;
    (entry.next != nullptr ? entry.next->previous : queue.last) = entry.previous;
    entry.previous = nullptr;
    entry.next = nullptr;
    --queued_;
}

void PipelineCompiler::RaiseLocked(PipelineCacheEntry& entry, PipelinePriority priority) noexcept {
    if (priority < entry.priority) {
        UnlinkLocked(entry);
        EnqueueLocked(entry, priority);
    }
}

void PipelineCompiler::MarkRequiredLocked(PipelineCacheEntry& entry, bool required) noexcept {
    if (entry.countsRequired == required) {
        return;
    }

    entry.countsRequired = required;
    if (required) {
        (void)pendingRequired_.FetchAdd<platform::MemoryOrder::Relaxed>(1);
    } else {
        // 0을 본 쪽이 끝난 결과까지 보게 한다.
        (void)pendingRequired_.FetchSub<platform::MemoryOrder::Release>(1);
    }
}

PipelineCacheEntry* PipelineCompiler::NextLocked() const noexcept {
    for (const Queue& queue : queues_) {
        if (queue.first != nullptr) {
            return queue.first;
        }
    }

    return nullptr;
}

PipelineCacheEntry* PipelineCompiler::NextReadyLocked() const noexcept {
    for (const Queue& queue : queues_) {
        for (PipelineCacheEntry* entry = queue.first; entry != nullptr; entry = entry->next) {
            if (!entry->queued->UsesRetired()) {
                return entry;
            }
        }
    }

    return nullptr;
}

} // namespace rocks::render
