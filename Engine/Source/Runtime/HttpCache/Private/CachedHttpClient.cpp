#include <HttpCache/CachedHttpClient.h>

#include <Base/Checked.h>
#include <Core/Optional.h>
#include <Core/Text/Uri.h>
#include <Core/Time/DateTime.h>
#include <HttpCache/HttpCachePolicy.h>
#include <HttpCache/HttpDiskCache.h>
#include <Platform/Clock.h>
#include <Task/WorkerScheduler.h>

namespace rocks::http::detail {

namespace {

uint64 MonotonicMs() noexcept {
    return platform::MonotonicNanoseconds() / 1'000'000;
}

bool UtcMs(uint64& result) noexcept {
    int64 ticks = 0;
    if (!platform::TryUtcTicks(ticks) || ticks < DateTime::UnixEpochTicks) {
        return false;
    }

    result = static_cast<uint64>(ticks - DateTime::UnixEpochTicks) / TimeSpan::TicksPerMillisecond;
    return true;
}

enum class CacheStage : uint8 {
    Reading,
    Sending,
    Processing,
    Complete
};

enum class ClearState : uint8 {
    Idle,
    Draining,
    Deleting,
    Finished
};

enum class IoResult : uint8 {
    Send,
    Deliver
};

struct CachedRequest {
    explicit CachedRequest(Allocator& allocator) noexcept
        : key(allocator), validator(allocator), result(allocator) {
    }

    uint64 id = 0;
    uint64 transportId = 0;
    uint64 submittedMs = 0;
    uint64 sentMs = 0;
    uint64 receivedUtcMs = 0;
    uint64 usableMs = 0;
    uint64 processQueuedMs = 0;
    usize requestBytes = 0;
    bool eligible = false;
    bool persistent = false;
    bool validClock = false;
    bool conditional = false;
    bool useEtag = false;
    bool cancelled = false;
    bool timedOut = false;
    bool retriedIoAllocation = false;
    CacheStage stage = CacheStage::Reading;
    IoResult ioResult = IoResult::Send;
    String key;
    Array<uint8> validator;
    Optional<ContentHash> revision;
    Optional<HttpRequest> original;
    CachedHttpCompletion result;
    WorkerTaskHandle task;
};

} // namespace

struct CachedHttpState {
    CachedHttpState(Allocator& allocator, WorkerScheduler& scheduler,
                    HttpClientOptions config) noexcept
        : transport(allocator), disk(allocator), workers(scheduler), options(config),
          jobs(allocator) {
    }

    HttpClient transport;
    HttpDiskCache disk;
    WorkerScheduler& workers;
    HttpClientOptions options;
    Array<SharedPtr<CachedRequest>> jobs;
    uint64 nextId = 1;
    usize requestBytes = 0;
    bool persistent = false;
    bool stopping = false;
    bool diskConfigured = false;
    ClearState clear = ClearState::Idle;
    ErrorCode clearError = ErrorCode::None;
    uint64 clearQueuedMs = 0;
    WorkerTaskHandle clearTask;
};

namespace {

bool IsClearing(const CachedHttpState& state) noexcept {
    return state.clear == ClearState::Draining || state.clear == ClearState::Deleting;
}

void FinishClear(CachedHttpState& state, ErrorCode error) noexcept {
    state.clear = ClearState::Finished;
    state.clearError = error;
    state.persistent = error == ErrorCode::None && state.diskConfigured;
}

void PumpClear(CachedHttpState& state, bool requestsPending, uint64 now) noexcept {
    if (state.clear == ClearState::Draining) {
        if (requestsPending) {
            return;
        }

        if (!state.diskConfigured) {
            FinishClear(state, ErrorCode::None);
            return;
        }

        state.clear = ClearState::Deleting;
        state.clearQueuedMs = now;
    }

    if (state.clear != ClearState::Deleting) {
        return;
    }

    const bool expired = now - state.clearQueuedMs >= state.options.timeoutMs;
    if (!state.clearTask.IsValid()) {
        if (expired) {
            FinishClear(state, ErrorCode::Busy);
            return;
        }

        auto body = Function<void(WorkerTaskContext&)>::TryCreate(
            state.jobs.GetAllocator(), [&disk = state.disk](WorkerTaskContext& context) noexcept {
                if (context.IsCancellationRequested()) {
                    return;
                }

                if (auto cleared = disk.Clear(); !cleared) {
                    context.Fail(cleared.Error());
                }
            });
        if (!body) {
            FinishClear(state, body.Error());
            return;
        }

        auto submitted = state.workers.Submit(Move(body.Value()));
        if (!submitted) {
            if (submitted.Error() != ErrorCode::Busy &&
                submitted.Error() != ErrorCode::CapacityExceeded) {
                FinishClear(state, submitted.Error());
            }

            return;
        }

        state.clearTask = Move(submitted.Value());
    }

    if (expired) {
        // 아직 실행하지 않은 삭제만 회수한다. 진행 중인 삭제는 결과 확인 전에 새 GET과 겹치지
        // 않는다.
        auto revoked = state.clearTask.TryRevoke();
        if (revoked && revoked.Value()) {
            state.clearTask.Reset();
            FinishClear(state, ErrorCode::Busy);
            return;
        }
    }

    auto status = state.clearTask.Status();
    if (!status) {
        // 유효한 핸들은 외부 스케줄러 종료 후에도 terminal을 조회할 수 있다.
        // Status 실패가 작업 회수를 확인한 것은 아니므로 장벽을 유지한다.
        return;
    }

    const auto phase = status.Value().state;
    if (phase == WorkerTaskState::Succeeded || phase == WorkerTaskState::Failed ||
        phase == WorkerTaskState::Cancelled) {
        const ErrorCode error =
            phase == WorkerTaskState::Cancelled ? ErrorCode::Cancelled : status.Value().error;
        state.clearTask.Reset();
        FinishClear(state, error);
    }
}

bool Eligible(const HttpRequest& request) noexcept {
    if (request.Method() != "GET" || !request.Body().IsEmpty() || request.Headers().Count() > 2) {
        return false;
    }

    auto uri = TryParseUri(request.Url());
    if (!uri || !uri.Value().hasAuthority || uri.Value().hasUserInfo ||
        uri.Value().host.IsEmpty()) {
        return false;
    }

    bool accept = false;
    bool language = false;
    for (usize i = 0; i < request.Headers().Count(); ++i) {
        const auto& field = *request.Headers().At(i);
        const bool isAccept = EqualsIgnoringAsciiCase(field.name.View(), "Accept");
        if ((!isAccept && !EqualsIgnoringAsciiCase(field.name.View(), "Accept-Language")) ||
            field.value.Size() > 4096) {
            return false;
        }

        for (uint8 byte : field.value) {
            if (byte > 0x7e) {
                return false;
            }
        }

        bool& seen = isAccept ? accept : language;
        if (seen) {
            return false;
        }

        seen = true;
    }

    return true;
}

// URL 및 헤더 값은 CR/LF를 포함할 수 없다. 필드가 있는 경우에만 이름을 기록하므로
// 없음과 빈 값도 서로 다른 키다. 경로에는 저장소가 만든 해시만 사용된다.
Result<void> MakeKey(const HttpRequest& request, String& key) noexcept {
    auto result = key.TryAssign("rocks-http-v1\n");
    if (result) {
        result = key.TryAppend(request.Url());
    }

    const StringView names[] = {"Accept", "Accept-Language"};
    for (StringView name : names) {
        if (!result) {
            return result;
        }

        if (const auto* field = request.Headers().FindFirst(name)) {
            result = key.TryAppend("\n");
            if (result) {
                result = key.TryAppend(name);
            }

            if (result) {
                result = key.TryAppend(":");
            }

            if (result) {
                const StringView value(reinterpret_cast<const char*>(field->value.Data()),
                                       field->value.Size());
                result = key.TryAppend(value);
            }
        }
    }

    return result;
}

void Fail(CachedRequest& job, ErrorCode error) noexcept {
    auto& response = job.result.response;
    response.body.Empty();
    response.rawHeaders.Empty();
    response.statusCode = 0;
    response.backendCode = 0;
    response.outcome = error == ErrorCode::Cancelled ? HttpOutcome::Cancelled : HttpOutcome::Failed;
    response.error = error;
    if (job.timedOut) {
        response.outcome = HttpOutcome::TimedOut;
        response.error = ErrorCode::IoError;
    }

    response.id = job.id;
    job.result.freshMs = 0;
    job.stage = CacheStage::Complete;
}

void DeliverRecord(CachedRequest& job, HttpCacheRecord& record, HttpCacheSource source) noexcept {
    auto& response = job.result.response;
    response.body = Move(record.body);
    response.rawHeaders = Move(record.headers);
    response.id = job.id;
    response.outcome = HttpOutcome::Succeeded;
    response.error = ErrorCode::None;
    response.statusCode = 200;
    job.usableMs = MonotonicMs();
    if (source == HttpCacheSource::DiskCache) {
        response.completedNs = platform::MonotonicNanoseconds();
    }

    job.result.source = source;
    job.ioResult = IoResult::Deliver;
}

void ReadStored(CachedHttpState& state, CachedRequest& job) noexcept {
    auto stored = state.disk.Read(job.key.View());
    if (!stored) {
        if (stored.Error() != ErrorCode::NotFound) {
            job.result.cacheError = stored.Error();
        }

        return;
    }

    auto& record = stored.Value();
    job.revision.Emplace(record.revision);
    uint64 now = 0;
    if (!UtcMs(now)) {
        return;
    }

    auto policy = InspectCacheResponse(record.headers.View(), record.storedUtcMs, 0);
    if (!policy.storable) {
        (void)state.disk.Remove(job.key.View(), &record.revision);
        job.revision.Reset();
        return;
    }

    const uint64 lifetime = policy.freshMs < record.freshMs ? policy.freshMs : record.freshMs;
    if (now >= record.storedUtcMs && now - record.storedUtcMs < lifetime) {
        job.result.freshMs = lifetime - (now - record.storedUtcMs);
        job.result.receivedMs = MonotonicMs();
        DeliverRecord(job, record, HttpCacheSource::DiskCache);
        return;
    }

    job.useEtag = !policy.etag.IsEmpty();
    const auto validator = job.useEtag ? policy.etag : policy.lastModified;
    if (!validator.IsEmpty()) {
        auto copied = job.validator.TryAppend(
            {reinterpret_cast<const uint8*>(validator.Data()), validator.ByteCount()});
        if (!copied) {
            job.result.cacheError = copied.Error();
        }
    }
}

void RemoveObserved(CachedHttpState& state, CachedRequest& job) noexcept {
    if (job.persistent && job.revision) {
        auto removed = state.disk.Remove(job.key.View(), &*job.revision);
        if (!removed && removed.Error() != ErrorCode::StaleHandle &&
            removed.Error() != ErrorCode::NotFound) {
            job.result.cacheError = removed.Error();
        }

        job.revision.Reset();
    }
}

void ProcessResponse(CachedHttpState& state, CachedRequest& job) noexcept {
    auto& result = job.result;
    auto& response = result.response;
    job.ioResult = IoResult::Deliver;
    if (job.conditional && response.statusCode == 304) {
        // 이전 본문은 요청 중 비워 두었다. 다시 읽어서 동일 revision과 validator를 모두 확인한다.
        auto stored = state.disk.Read(job.key.View());
        if (!stored || !job.revision || stored.Value().revision != *job.revision ||
            !MergeValidatedCacheHeaders(stored.Value().headers.View(), response.rawHeaders.View(),
                                        stored.Value().headers) ||
            stored.Value().headers.Size() > state.options.maxResponseHeaderBytes) {
            RemoveObserved(state, job);
            job.validator.Clear();
            job.ioResult = IoResult::Send;
            return;
        }

        DeliverRecord(job, stored.Value(), HttpCacheSource::Revalidated);
    }

    if (response.statusCode != 200 || !job.validClock) {
        if (response.statusCode == 200 || response.statusCode == 404 ||
            response.statusCode == 410) {
            RemoveObserved(state, job);
        }

        return;
    }

    const auto policy = InspectCacheResponse(response.rawHeaders.View(), job.receivedUtcMs,
                                             result.receivedMs - job.sentMs);
    if (!policy.storable) {
        RemoveObserved(state, job);
        return;
    }

    result.freshMs = policy.freshMs;
    if (job.persistent) {
        Array<uint8> headers(state.jobs.GetAllocator());
        auto normalized = MakeStoredCacheHeaders(response.rawHeaders.View(), headers);
        if (!normalized) {
            job.result.cacheError = normalized.Error();
            RemoveObserved(state, job);
            return;
        }

        // cold miss 두 건이 겹쳐도 먼저 게시한 완전한 레코드는 보존한다.
        auto stored =
            job.revision
                ? state.disk.Write(job.key.View(), headers.View(), response.body.View(),
                                   job.receivedUtcMs, policy.freshMs, &*job.revision)
                : state.disk.WriteIfAbsent(job.key.View(), headers.View(), response.body.View(),
                                           job.receivedUtcMs, policy.freshMs);
        if (!stored && stored.Error() != ErrorCode::StaleHandle) {
            job.result.cacheError = stored.Error();
        }
    }
}

using IoFunction = void (*)(CachedHttpState&, CachedRequest&) noexcept;

Result<void> QueueIo(CachedHttpState& state, CachedRequest& job, IoFunction function) noexcept {
    // 작업의 상태는 소유 스레드가 terminal을 확인한 뒤에 읽는다. Shutdown은 모든 작업을
    // 회수한 뒤 상태를 해제한다. 따라서 worker가 본문/헤더/경로를 복제할 필요가 없다.
    auto body = Function<void(WorkerTaskContext&)>::TryCreate(
        state.jobs.GetAllocator(), [&state, &job, function](WorkerTaskContext& context) noexcept {
            if (!context.IsCancellationRequested()) {
                function(state, job);
            }
        });
    if (!body) {
        return Result<void>::Failure(body.Error());
    }

    auto task = state.workers.Submit(Move(body.Value()));
    if (!task) {
        return Result<void>::Failure(task.Error());
    }

    job.task = Move(task.Value());
    return Result<void>::Success();
}

Result<uint64> Send(CachedHttpState& state, CachedRequest& job) noexcept {
    job.stage = CacheStage::Sending;
    job.sentMs = MonotonicMs();
    job.conditional = false;
    auto& original = *job.original;
    if (job.validator.IsEmpty()) {
        auto submitted = state.transport.Submit(Move(original));
        if (submitted) {
            job.original.Reset();
        }

        return submitted;
    }

    // 304를 확인할 수 없으면 원래 요청으로 한 번 다시 보내야 하므로 조건부 요청만 별도로 만든다.
    HttpRequest conditional(state.jobs.GetAllocator(), {.maxUrlBytes = original.Url().ByteCount()});
    auto prepared = conditional.TrySetUrl(original.Url());
    for (usize i = 0; prepared && i < original.Headers().Count(); ++i) {
        const auto& field = *original.Headers().At(i);
        prepared = conditional.Headers().TryAdd(field.name.View(), field.value.View());
    }

    if (prepared) {
        prepared = conditional.Headers().TryAdd(job.useEtag ? "If-None-Match" : "If-Modified-Since",
                                                job.validator.View());
    }

    job.validator.Clear();
    if (prepared) {
        auto submitted = state.transport.Submit(Move(conditional));
        if (submitted) {
            job.conditional = true;
            return submitted;
        }
    }

    auto submitted = state.transport.Submit(Move(original));
    if (submitted) {
        job.original.Reset();
    }

    return submitted;
}

void StartNetwork(CachedHttpState& state, CachedRequest& job) noexcept {
    if (MonotonicMs() - job.submittedMs >= state.options.timeoutMs) {
        job.timedOut = true;
        Fail(job, ErrorCode::IoError);
        return;
    }

    auto submitted = Send(state, job);
    if (submitted) {
        job.transportId = submitted.Value();
    } else {
        Fail(job, submitted.Error());
    }
}

void SkipIo(CachedHttpState& state, CachedRequest& job, ErrorCode error) noexcept {
    job.result.cacheError = error;
    // 영속 저장소를 더 이상 안전하게 조회·정리할 수 없다. 이 세션은 이후 네트워크만 쓴다.
    if (job.persistent) {
        state.persistent = false;
        job.persistent = false;
    }

    if (job.cancelled) {
        Fail(job, ErrorCode::Cancelled);
    } else if (job.stage == CacheStage::Reading ||
               (job.conditional && job.result.response.statusCode == 304)) {
        StartNetwork(state, job);
    } else {
        job.stage = CacheStage::Complete;
    }
}

void ScheduleIo(CachedHttpState& state, CachedRequest& job) noexcept {
    const bool reading = job.stage == CacheStage::Reading;
    auto queued = QueueIo(state, job, reading ? ReadStored : ProcessResponse);
    if (queued) {
        job.retriedIoAllocation = false;
        return;
    }

    const ErrorCode error = queued.Error();
    if (error == ErrorCode::CapacityExceeded || error == ErrorCode::Busy) {
        return;
    }

    if (error == ErrorCode::OutOfMemory && !job.retriedIoAllocation) {
        job.retriedIoAllocation = true;
        return;
    }

    SkipIo(state, job, error);
}

// 게시되지 않았거나 스케줄러 큐에서 아직 실행되지 않은 작업만 소유 스레드가 회수한다.
// 실행 중에는 작업자가 결과를 쓰므로 원래의 terminal 수거 경로를 거친다.
bool RevokeWaitingIo(CachedRequest& job) noexcept {
    if (!job.task.IsValid()) {
        return true;
    }

    auto revoked = job.task.TryRevoke();
    if (revoked && revoked.Value()) {
        job.task.Reset();
        return true;
    }

    return false;
}

void Received(CachedHttpState& state, CachedRequest& job, HttpCompletion&& response) noexcept {
    job.transportId = 0;
    response.id = job.id;
    job.result.response = Move(response);
    const uint64 completionMs = job.result.response.completedNs / 1'000'000;
    if (!job.cancelled && completionMs - job.submittedMs >= state.options.timeoutMs) {
        job.timedOut = true;
    }

    if (job.cancelled || job.timedOut) {
        Fail(job, ErrorCode::Cancelled);
        return;
    }

    job.result.receivedMs = completionMs;
    const uint64 deliveryDelay = MonotonicMs() - completionMs;
    uint64 utcNow = 0;
    job.validClock = UtcMs(utcNow) && utcNow >= deliveryDelay;
    job.receivedUtcMs = job.validClock ? utcNow - deliveryDelay : 0;
    if (!job.eligible || job.result.response.outcome != HttpOutcome::Succeeded) {
        job.stage = CacheStage::Complete;
        return;
    }

    job.stage = CacheStage::Processing;
    job.processQueuedMs = MonotonicMs();
}

void PollIo(CachedHttpState& state, CachedRequest& job) noexcept {
    auto status = job.task.Status();
    if (!status) {
        Fail(job, status.Error());
        return;
    }

    if (status.Value().state != WorkerTaskState::Succeeded &&
        status.Value().state != WorkerTaskState::Failed &&
        status.Value().state != WorkerTaskState::Cancelled) {
        return;
    }

    job.task.Reset();
    if (job.cancelled || job.timedOut) {
        Fail(job, ErrorCode::Cancelled);
        return;
    }

    if (status.Value().state != WorkerTaskState::Succeeded) {
        // 외부 스케줄러가 작업을 취소한 경우에도 네트워크 결과는 살린다.
        if (job.stage == CacheStage::Reading ||
            (job.conditional && job.result.response.statusCode == 304)) {
            StartNetwork(state, job);
        } else {
            job.stage = CacheStage::Complete;
        }
    } else if (job.stage == CacheStage::Reading && !state.persistent && job.persistent) {
        // 다른 요청이 정책을 적용하지 못해 이 세션의 디스크 조회를 중지했다.
        job.result = CachedHttpCompletion(state.jobs.GetAllocator());
        job.persistent = false;
        job.validator.Clear();
        StartNetwork(state, job);
    } else if (job.ioResult == IoResult::Send) {
        StartNetwork(state, job);
    } else {
        if (job.result.source != HttpCacheSource::Network &&
            job.usableMs - job.submittedMs >= state.options.timeoutMs) {
            job.timedOut = true;
            Fail(job, ErrorCode::IoError);
        } else {
            job.stage = CacheStage::Complete;
        }
    }
}

void CancelRequest(CachedHttpState& state, CachedRequest& job) noexcept {
    job.cancelled = true;
    if (job.stage == CacheStage::Processing && RevokeWaitingIo(job)) {
        SkipIo(state, job, ErrorCode::Cancelled);
        return;
    }

    if (job.stage == CacheStage::Reading && RevokeWaitingIo(job)) {
        Fail(job, ErrorCode::Cancelled);
        return;
    }

    if (job.task.IsValid() && job.stage != CacheStage::Processing) {
        (void)job.task.RequestCancel();
    }

    if (job.transportId) {
        (void)state.transport.Cancel(job.transportId);
    }
}

} // namespace
} // namespace rocks::http::detail

namespace rocks::http {

CachedHttpClient::CachedHttpClient(Allocator& allocator) noexcept : allocator_(allocator) {
}

CachedHttpClient::~CachedHttpClient() noexcept {
    Shutdown();
}

Result<void> CachedHttpClient::Initialize(HttpClientOptions options, WorkerScheduler& ioWorkers,
                                          StringView cacheDirectory, uint64 maxDiskBytes) noexcept {
    if (state_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (ioWorkers.IsCurrentWorker()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    auto created =
        SharedPtr<detail::CachedHttpState>::TryMake(allocator_, allocator_, ioWorkers, options);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    auto& state = *created.Value();
    if (!cacheDirectory.IsEmpty()) {
        auto disk =
            state.disk.Initialize(cacheDirectory, maxDiskBytes, options.maxResponseBodyBytes,
                                  options.maxResponseHeaderBytes);
        if (!disk) {
            return disk;
        }

        state.persistent = true;
        state.diskConfigured = true;
    }

    auto transport = state.transport.Initialize(options);
    if (!transport) {
        return transport;
    }

    state_ = Move(created.Value());
    return Result<void>::Success();
}

Result<uint64> CachedHttpClient::Submit(HttpRequest&& request) noexcept {
    if (!state_ || state_->stopping) {
        return Result<uint64>::Failure(state_ ? ErrorCode::ShuttingDown : ErrorCode::NotReady);
    }

    auto& state = *state_;
    if (detail::IsClearing(state)) {
        return Result<uint64>::Failure(ErrorCode::Busy);
    }

    if (request.Method() != "GET") {
        return Result<uint64>::Failure(ErrorCode::Unsupported);
    }

    if (state.jobs.Size() >= state.options.maxRequests || state.nextId == 0) {
        return Result<uint64>::Failure(state.nextId ? ErrorCode::CapacityExceeded
                                                    : ErrorCode::Overflow);
    }

    usize bytes = request.Body().Size();
    if (!TryAdd(bytes, request.Method().ByteCount(), bytes) ||
        !TryAdd(bytes, request.Url().ByteCount(), bytes) ||
        !TryAdd(bytes, request.Headers().TotalBytes(), bytes) ||
        bytes > state.options.maxRequestBytes - state.requestBytes) {
        return Result<uint64>::Failure(ErrorCode::CapacityExceeded);
    }

    auto node = SharedPtr<detail::CachedRequest>::TryMake(allocator_, allocator_);
    if (!node) {
        return Result<uint64>::Failure(node.Error());
    }

    auto& job = *node.Value();
    job.eligible = detail::Eligible(request);
    job.persistent = job.eligible && state.persistent;
    if (job.persistent) {
        auto key = detail::MakeKey(request, job.key);
        if (!key) {
            return Result<uint64>::Failure(key.Error());
        }
    }

    auto added = state.jobs.TryPushBack(Move(node.Value()));
    if (!added) {
        return Result<uint64>::Failure(added.Error());
    }

    job.submittedMs = detail::MonotonicMs();
    if (!job.persistent) {
        job.sentMs = job.submittedMs;
        auto transport = state.transport.Submit(Move(request));
        if (!transport) {
            (void)state.jobs.TryRemoveAt(state.jobs.Size() - 1);
            return Result<uint64>::Failure(transport.Error());
        }

        job.transportId = transport.Value();
        job.stage = detail::CacheStage::Sending;
    } else {
        job.original.Emplace(Move(request));
    }

    job.id = state.nextId++;
    job.requestBytes = bytes;
    state.requestBytes += bytes;
    if (job.persistent) {
        detail::ScheduleIo(state, job);
    }

    return Result<uint64>::Success(job.id);
}

Result<void> CachedHttpClient::Cancel(uint64 id) noexcept {
    if (state_) {
        for (auto& item : state_->jobs) {
            if (item->id == id && item->stage != detail::CacheStage::Complete) {
                detail::CancelRequest(*state_, *item);
                return Result<void>::Success();
            }
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

bool CachedHttpClient::Pump() noexcept {
    if (!state_ || state_->stopping) {
        return false;
    }

    auto& state = *state_;
    for (auto result = state.transport.TryTakeCompletion(); result;
         result = state.transport.TryTakeCompletion()) {
        for (auto& job : state.jobs) {
            if (job->transportId == result.Value().id) {
                detail::Received(state, *job, Move(result.Value()));
                break;
            }
        }
    }

    bool pending = false;
    const uint64 now = detail::MonotonicMs();
    for (auto& job : state.jobs) {
        if (job->task.IsValid()) {
            detail::PollIo(state, *job);
        }

        if (!job->cancelled && !job->timedOut &&
            (job->stage == detail::CacheStage::Reading ||
             job->stage == detail::CacheStage::Sending) &&
            now - job->submittedMs >= state.options.timeoutMs) {
            job->timedOut = true;
            (void)Cancel(job->id);
        }

        if (job->stage == detail::CacheStage::Processing &&
            now - job->processQueuedMs >= state.options.timeoutMs &&
            detail::RevokeWaitingIo(*job)) {
            detail::SkipIo(state, *job, ErrorCode::Busy);
        } else if (!job->task.IsValid() && (job->stage == detail::CacheStage::Reading ||
                                            job->stage == detail::CacheStage::Processing)) {
            if (job->stage == detail::CacheStage::Reading && job->cancelled) {
                detail::Fail(*job, ErrorCode::Cancelled);
            } else {
                detail::ScheduleIo(state, *job);
            }
        }

        pending |= job->stage != detail::CacheStage::Complete;
    }

    detail::PumpClear(state, pending, now);
    return pending || detail::IsClearing(state);
}

Result<void> CachedHttpClient::BeginClearCache() noexcept {
    if (!state_ || state_->stopping) {
        return Result<void>::Failure(state_ ? ErrorCode::ShuttingDown : ErrorCode::NotReady);
    }

    auto& state = *state_;
    if (detail::IsClearing(state)) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    state.clear = detail::ClearState::Draining;
    state.clearError = ErrorCode::None;
    for (auto& job : state.jobs) {
        if (job->stage != detail::CacheStage::Complete && !job->cancelled) {
            detail::CancelRequest(state, *job);
        }
    }

    return Result<void>::Success();
}

Result<bool> CachedHttpClient::PollClearCache() const noexcept {
    if (!state_ || state_->clear == detail::ClearState::Idle) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    if (detail::IsClearing(*state_)) {
        return Result<bool>::Success(false);
    }

    return state_->clearError == ErrorCode::None ? Result<bool>::Success(true)
                                                 : Result<bool>::Failure(state_->clearError);
}

Result<CachedHttpCompletion> CachedHttpClient::TryTakeCompletion() noexcept {
    if (state_) {
        auto& state = *state_;
        for (usize i = 0; i < state.jobs.Size(); ++i) {
            auto& job = *state.jobs[i];
            if (job.stage == detail::CacheStage::Complete) {
                auto result = Move(job.result);
                state.requestBytes -= job.requestBytes;
                (void)state.jobs.TryRemoveAtSwap(i);
                return Result<CachedHttpCompletion>::Success(Move(result));
            }
        }
    }

    return Result<CachedHttpCompletion>::Failure(ErrorCode::NotReady);
}

void CachedHttpClient::Shutdown() noexcept {
    if (!state_ || state_->stopping) {
        return;
    }

    auto& state = *state_;
    state.stopping = true;
    if (detail::IsClearing(state)) {
        if (state.clearTask.IsValid()) {
            auto revoked = state.clearTask.TryRevoke();
            if (!revoked || !revoked.Value()) {
                (void)state.clearTask.RequestCancel();
                (void)state.clearTask.Wait();
            }

            state.clearTask.Reset();
        }

        detail::FinishClear(state, ErrorCode::Cancelled);
    }

    for (auto& job : state.jobs) {
        if (job->task.IsValid()) {
            (void)job->task.RequestCancel();
        }
    }

    state.transport.Shutdown();
    for (auto& job : state.jobs) {
        if (job->task.IsValid()) {
            (void)job->task.Wait();
            job->task.Reset();
        }

        if (job->stage != detail::CacheStage::Complete) {
            detail::Fail(*job, ErrorCode::Cancelled);
        }
    }
    while (state.transport.TryTakeCompletion()) {
    }
}

} // namespace rocks::http
