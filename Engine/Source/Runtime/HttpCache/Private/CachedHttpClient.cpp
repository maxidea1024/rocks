#include <HttpCache/CachedHttpClient.h>

#include "HttpCacheLog.h"

#include <Base/Checked.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Optional.h>
#include <Core/Text/Uri.h>
#include <Core/Time/DateTime.h>
#include <HttpCache/HttpCachePolicy.h>
#include <HttpCache/HttpDiskCache.h>
#include <HttpRequest/HttpSyntax.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Task/WorkerScheduler.h>

namespace rocks::http::detail {

namespace {

// 디스크 키의 형식 표지다(키 형식을 바꾸면 이 표지도 바꾼다 — 옛 키와 섞이지 않는다).
constexpr StringView KeyFormatPrefix = "rocks-http-v1\n";
// 키에 들어가는 협상 헤더(Accept·Accept-Language) 값의 상한과 허용 byte(보이는 ASCII)다.
constexpr usize MaxNegotiationValueBytes = 4096;
constexpr uint8 LastPrintableAscii = 0x7e;
// 키에 넣지 않고 받는 요청 헤더다(응답 표현을 바꾸지 않는다 —
// Docs/Design/Networking/HttpCache.ko.md 식별과 범위). 그 밖의 헤더(인증·쿠키·부분
// 요청·조건부·사용자 정의 헤더)가 하나라도 있으면 캐시를 거치지 않고 원래 요청 그대로 보낸다 —
// 서버가 Vary 없이 그 헤더로 응답을 바꿔도 다른 표현을 섞지 않게 허용 목록으로 둔다.
constexpr StringView UnkeyedHeaders[] = {"User-Agent"};

uint64 MonotonicMs() noexcept {
    return platform::MonotonicMilliseconds();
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
    // IO 작업 본문이 끝났다(본문 끝에서 세우고 알린다 — 소유 스레드는 이것을 보면 task.Wait로
    // terminal을 확정한다. 알림이 terminal보다 먼저 와도 대기를 놓치지 않게).
    platform::Atomic<bool> ioDone{false};
};

} // namespace

struct CachedHttpState {
    CachedHttpState(Allocator& allocator, WorkerScheduler& scheduler, HttpClientOptions config,
                    Delegate<void()>&& notify) noexcept
        : onProgress(Move(notify)), transport(allocator), disk(allocator), workers(scheduler),
          options(config), jobs(allocator) {
    }

    // 소유 스레드가 Pump할 일이 생기면 부른다(전송 완료·IO 작업 끝 — 작업 스레드에서).
    // transport보다 먼저 선언해 transport의 작업 스레드보다 오래 산다.
    Delegate<void()> onProgress;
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
    platform::Atomic<bool> clearDone{false};
};

namespace {

bool IsClearing(const CachedHttpState& state) noexcept {
    return state.clear == ClearState::Draining || state.clear == ClearState::Deleting;
}

void FinishClear(CachedHttpState& state, ErrorCode error) noexcept {
    state.clear = ClearState::Finished;
    state.clearError = error;
    state.persistent = error == ErrorCode::None && state.diskConfigured;
    if (error != ErrorCode::None && state.diskConfigured) {
        // 남은 레코드를 이 세션에서 다시 쓰지 않는다(다음 삭제에서 재시도).
        Log::Warning(LogHttpCache,
                     "Clearing the HTTP cache failed ({Error}); the disk cache stays off for this "
                     "session",
                     ErrorCodeName(error));
    }
}

// task 본문이 끝났다고 알렸으면 terminal을 확정한다(본문 끝 → terminal 사이는 짧다 — 막히는 대기로
// 기다린다). 대기 실패는 계약 위반이다.
void SettleFinishedTask(const WorkerTaskHandle& task, const platform::Atomic<bool>& done) noexcept {
    if (!done.Load<platform::MemoryOrder::Acquire>()) {
        return;
    }

    auto waited = task.Wait();
    if (!waited || waited.Value() != platform::WaitResult::Signaled) {
        platform::Fatal("An HTTP cache task could not be awaited after it finished");
    }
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

        state.clearDone.Store<platform::MemoryOrder::Relaxed>(false);
        auto body = Function<void(WorkerTaskContext&)>::TryCreate(
            state.jobs.GetAllocator(), [&state](WorkerTaskContext& context) noexcept {
                if (!context.IsCancellationRequested()) {
                    if (auto cleared = state.disk.Clear(); !cleared) {
                        context.Fail(cleared.Error());
                    }
                }

                state.clearDone.Store<platform::MemoryOrder::Release>(true);
                state.onProgress.ExecuteIfBound();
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

    SettleFinishedTask(state.clearTask, state.clearDone);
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
    if (request.Method() != "GET" || !request.Body().IsEmpty()) {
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
        bool unkeyed = false;
        for (StringView name : UnkeyedHeaders) {
            unkeyed |= EqualsIgnoringAsciiCase(field.name.View(), name);
        }

        if (unkeyed) {
            continue;
        }

        const bool isAccept = EqualsIgnoringAsciiCase(field.name.View(), "Accept");
        if (!isAccept && !EqualsIgnoringAsciiCase(field.name.View(), "Accept-Language")) {
            return false;
        }

        if (field.value.Size() > MaxNegotiationValueBytes) {
            return false;
        }

        for (uint8 byte : field.value) {
            if (byte > LastPrintableAscii) {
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
    auto result = key.TryAssign(KeyFormatPrefix);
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
    response.statusCode = HttpStatusOk;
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
        // 손상·지금 한도를 넘는 레코드는 miss로 받고 다음 쓰기가 교체한다(WriteIfAbsent).
        if (stored.Error() == ErrorCode::CorruptData ||
            stored.Error() == ErrorCode::CapacityExceeded) {
            Log::Warning(LogHttpCache, "A cached record is unusable ({Error}) and is removed",
                         ErrorCodeName(stored.Error()));
            // 새 응답이 저장되지 않아도(보관 불가·200 아님) 다음 요청이 같은 레코드를 다시 읽지
            // 않게 지운다.
            if (auto removed = state.disk.Remove(job.key.View());
                !removed && removed.Error() != ErrorCode::NotFound) {
                Log::Warning(LogHttpCache,
                             "An unusable cache record could not be removed ({Error})",
                             ErrorCodeName(removed.Error()));
            }
        } else if (stored.Error() != ErrorCode::NotFound) {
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
        if (auto removed = state.disk.Remove(job.key.View(), &record.revision);
            !removed && removed.Error() != ErrorCode::StaleHandle &&
            removed.Error() != ErrorCode::NotFound) {
            Log::Warning(LogHttpCache,
                         "A no longer storable cache record could not be removed ({Error})",
                         ErrorCodeName(removed.Error()));
            job.result.cacheError = removed.Error();
        }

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
    if (job.conditional && response.statusCode == HttpStatusNotModified) {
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

    if (response.statusCode != HttpStatusOk || !job.validClock) {
        if (response.statusCode == HttpStatusOk || response.statusCode == HttpStatusNotFound ||
            response.statusCode == HttpStatusGone) {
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
    job.ioDone.Store<platform::MemoryOrder::Relaxed>(false);
    auto body = Function<void(WorkerTaskContext&)>::TryCreate(
        state.jobs.GetAllocator(), [&state, &job, function](WorkerTaskContext& context) noexcept {
            if (!context.IsCancellationRequested()) {
                function(state, job);
            }

            job.ioDone.Store<platform::MemoryOrder::Release>(true);
            state.onProgress.ExecuteIfBound();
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

        prepared = Result<void>::Failure(submitted.Error());
    }

    // 재검증 요청을 만들거나 보내지 못했다 — 원래 요청으로 본문을 새로 받는다(재검증 없이).
    Log::Warning(LogHttpCache,
                 "A cache revalidation request could not be sent ({Error}); fetching the full "
                 "response instead",
                 ErrorCodeName(prepared.Error()));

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
        if (state.persistent && error != ErrorCode::Cancelled) {
            Log::Warning(LogHttpCache,
                         "A cache task could not run ({Error}); the disk cache is off for the "
                         "rest of this session",
                         ErrorCodeName(error));
        }

        state.persistent = false;
        job.persistent = false;
    }

    if (job.cancelled) {
        Fail(job, ErrorCode::Cancelled);
    } else if (job.stage == CacheStage::Reading ||
               (job.conditional && job.result.response.statusCode == HttpStatusNotModified)) {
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

// 실행 중인 작업이 상태를 raw로 쥐고 있으므로 끝날 때까지 기다린다. 대기 실패(자기 worker ·
// 종료된 scheduler)는 해제 후 사용으로 이어지므로 Fatal이다.
void AwaitTask(const WorkerTaskHandle& task) noexcept {
    auto waited = task.Wait();
    if (!waited || waited.Value() != platform::WaitResult::Signaled) {
        platform::Fatal("Waiting for an HTTP cache task during shutdown failed");
    }
}

// 유효한 handle의 취소 요청은 실패하지 않는다(실패는 scheduler 계약 위반이다).
void RequestTaskCancel(const WorkerTaskHandle& task) noexcept {
    if (!task.RequestCancel()) {
        platform::Fatal("Cancelling an HTTP cache task failed");
    }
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
    const uint64 completionMs =
        job.result.response.completedNs / platform::NanosecondsPerMillisecond;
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
    SettleFinishedTask(job.task, job.ioDone);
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
            (job.conditional && job.result.response.statusCode == HttpStatusNotModified)) {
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
        RequestTaskCancel(job.task);
    }

    // 이미 끝난 전송은 NotFound다(완료가 곧 Pump로 온다).
    if (job.transportId) {
        if (auto cancelled = state.transport.Cancel(job.transportId);
            !cancelled && cancelled.Error() != ErrorCode::NotFound) {
            Log::Warning(LogHttpCache, "An HTTP transfer could not be cancelled ({Error})",
                         ErrorCodeName(cancelled.Error()));
        }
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
                                          StringView cacheDirectory, uint64 maxDiskBytes,
                                          Delegate<void()> onProgress) noexcept {
    if (state_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (ioWorkers.IsCurrentWorker()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    auto created = SharedPtr<detail::CachedHttpState>::TryMake(allocator_, allocator_, ioWorkers,
                                                               options, Move(onProgress));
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

    auto transport = state.transport.Initialize(
        options,
        Delegate<void()>::CreateLambda([&state]() noexcept { state.onProgress.ExecuteIfBound(); }));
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
            detail::CancelRequest(state, *job);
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
    // 자기 scheduler의 작업 안에서 그 작업들을 기다리면 교착이거나(Wait가 WrongThread) 실행 중인
    // 작업이 쓰는 상태를 먼저 놓는다 — 계약 위반이다(Initialize도 같은 검사를 한다).
    if (state.workers.IsCurrentWorker()) {
        platform::Fatal("CachedHttpClient::Shutdown was called from one of its own I/O workers");
    }

    state.stopping = true;
    if (detail::IsClearing(state)) {
        if (state.clearTask.IsValid()) {
            auto revoked = state.clearTask.TryRevoke();
            if (!revoked || !revoked.Value()) {
                detail::RequestTaskCancel(state.clearTask);
                detail::AwaitTask(state.clearTask);
            }

            state.clearTask.Reset();
        }

        state.clear = detail::ClearState::Finished;
        state.clearError = ErrorCode::Cancelled;
    }

    for (auto& job : state.jobs) {
        if (job->task.IsValid()) {
            detail::RequestTaskCancel(job->task);
        }
    }

    state.transport.Shutdown();
    for (auto& job : state.jobs) {
        if (job->task.IsValid()) {
            detail::AwaitTask(job->task);
            job->task.Reset();
        }

        if (job->stage != detail::CacheStage::Complete) {
            detail::Fail(*job, ErrorCode::Cancelled);
        }
    }

    // 전송 계층에 남은 완료는 위에서 Cancelled로 바꾼 요청의 것이다 — 버린다.
    while (state.transport.TryTakeCompletion()) {
    }
}

} // namespace rocks::http
