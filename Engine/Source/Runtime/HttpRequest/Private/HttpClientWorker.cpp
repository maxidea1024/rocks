#include <HttpRequest/HttpClient.h>

#include "HttpRequestLog.h"
#include "HttpTransferBackend.h"

#include <Core/Diagnostics/Log.h>
#include <Platform/Clock.h>
#include <Platform/Thread.h>

namespace rocks::http {

namespace {

// 할 일이 없을 때 작업 스레드가 백엔드 Wait로 기다리는 최대 시간이다(깨우기 실패에도 이 간격으로
// 다시 본다).
constexpr uint32 MaxPollWaitMs = 1000;

uint64 ElapsedMs(uint64 sinceNs, uint64 nowNs) noexcept {
    return (nowNs - sinceNs) / platform::NanosecondsPerMillisecond;
}

enum class RequestState : uint8 {
    Pending,
    Processing,
    Running,
    Completed
};

struct RequestNode {
    RequestNode(Allocator& allocator, HttpRequest&& value, uint64 requestId, uint64 submitted,
                usize bytes) noexcept
        : request(Move(value)), completion(allocator), submittedNs(submitted), requestBytes(bytes) {
        completion.id = requestId;
    }

    detail::HttpTransfer* Transfer() noexcept {
        return reinterpret_cast<detail::HttpTransfer*>(transferStorage);
    }

    RequestNode* next = nullptr;
    HttpRequest request;
    HttpCompletion completion;
    uint64 submittedNs = 0;
    usize requestBytes = 0;
    RequestState state = RequestState::Pending;
    bool cancelled = false;
    bool hasTransfer = false;
    alignas(detail::HttpTransfer) unsigned char transferStorage[sizeof(detail::HttpTransfer)]{};
};

struct ClientState {
    ClientState(Allocator& memory, HttpClientOptions settings, Delegate<void()>&& notify) noexcept
        : allocator(memory), options(settings), onCompletion(Move(notify)) {
    }

    Allocator& allocator;
    HttpClientOptions options;
    // 완료를 꺼낼 수 있게 되면 작업 스레드가 부른다(잠금 밖 — HttpClient::Initialize).
    Delegate<void()> onCompletion;
    platform::Mutex gate;
    platform::Mutex shutdownGate;
    platform::ManualResetEvent ready;
    platform::Thread worker;
    detail::HttpTransferBackend* backend = nullptr;
    RequestNode* requests = nullptr;
    RequestNode* tail = nullptr;
    usize requestCount = 0;
    usize requestBytes = 0;
    uint64 nextId = 1;
    ErrorCode startError = ErrorCode::None;
    bool stopping = false;
    bool failed = false;
};

void WakeLocked(ClientState& state) noexcept {
    if (state.backend != nullptr) {
        // 실패해도 worker가 유한한 poll timeout으로 다시 확인한다.
        (void)state.backend->Wakeup();
    }
}

void DestroyNode(ClientState& state, RequestNode* node) noexcept {
    DestroyAt(node);
    if (!state.allocator.Deallocate(node)) {
        platform::Fatal("HTTP request allocation deallocation was refused");
    }
}

void Finish(ClientState& state, RequestNode& node, ErrorCode error,
            bool timedOut = false) noexcept {
    {
        platform::LockGuard lock(state.gate);
        if (node.cancelled || state.stopping) {
            node.completion.error = ErrorCode::Cancelled;
            node.completion.outcome = HttpOutcome::Cancelled;
        } else {
            node.completion.error = error;
            node.completion.outcome = timedOut                   ? HttpOutcome::TimedOut
                                      : error == ErrorCode::None ? HttpOutcome::Succeeded
                                                                 : HttpOutcome::Failed;
        }

        node.completion.completedNs = platform::MonotonicNanoseconds();
        node.state = RequestState::Completed;
    }

    // 잠금 밖에서 알린다(알림이 TryTakeCompletion을 불러도 된다).
    state.onCompletion.ExecuteIfBound();
}

// 백엔드가 영구히 실패했다 — 이후 Submit은 DependencyFailed다. 원인을 한 번 남긴다(URL은 넣지
// 않는다).
void MarkBackendFailed(ClientState& state, StringView step) noexcept {
    Log::Error(LogHttpRequest,
               "The HTTP transfer backend failed during {Step}; pending requests fail and new "
               "requests are rejected",
               step);
    platform::LockGuard lock(state.gate);
    state.failed = true;
}

void DeallocateState(Allocator& allocator, void* state) noexcept {
    if (!allocator.Deallocate(state)) {
        platform::Fatal("HTTP client allocation deallocation was refused");
    }
}

void DestroyTransfer(RequestNode& node) noexcept {
    if (node.hasTransfer) {
        DestroyAt(node.Transfer());
        node.hasTransfer = false;
    }
}

void RemoveTransfer(detail::HttpTransferBackend& backend, RequestNode& node) noexcept {
    if (!backend.Remove(*node.Transfer())) {
        platform::Fatal("HTTP multi handle could not remove an attached request");
    }
}

void WorkerMain(void* context) noexcept {
    auto& state = *static_cast<ClientState*>(context);
    detail::HttpTransferBackend backend;
    auto initialized = backend.Initialize();
    {
        platform::LockGuard lock(state.gate);
        if (initialized) {
            state.backend = &backend;
        } else {
            state.startError = initialized.Error();
        }
    }

    state.ready.Signal();
    if (!initialized) {
        return;
    }

    usize active = 0;
    bool backendFailed = false;
    bool preferPending = false;
    for (;;) {
        RequestNode* action = nullptr;
        RequestNode* pending = nullptr;
        RequestNode* urgent = nullptr;
        bool wasRunning = false;
        bool actionExpired = false;
        bool shouldExit = false;
        uint32 waitMs = MaxPollWaitMs;
        {
            platform::LockGuard lock(state.gate);
            const uint64 now = platform::MonotonicNanoseconds();
            for (RequestNode* node = state.requests; node != nullptr; node = node->next) {
                if (node->state == RequestState::Completed) {
                    continue;
                }

                if (state.stopping) {
                    node->cancelled = true;
                }

                if (node->state == RequestState::Pending || node->state == RequestState::Running) {
                    const uint64 elapsedMs = ElapsedMs(node->submittedNs, now);
                    const bool expired = elapsedMs >= state.options.timeoutMs;
                    if (node->cancelled || backendFailed || expired) {
                        if (node->state == RequestState::Running) {
                            action = node;
                            wasRunning = true;
                            actionExpired = expired;
                            break;
                        }

                        if (urgent == nullptr) {
                            urgent = node;
                        }

                        continue;
                    }

                    if (pending == nullptr && node->state == RequestState::Pending &&
                        active < state.options.maxConcurrent) {
                        pending = node;
                    }

                    const uint32 remaining =
                        state.options.timeoutMs - static_cast<uint32>(elapsedMs);
                    if (remaining < waitMs) {
                        waitMs = remaining;
                    }
                }
            }

            if (action == nullptr) {
                action =
                    pending != nullptr && (urgent == nullptr || preferPending) ? pending : urgent;
                if (pending != nullptr && urgent != nullptr) {
                    preferPending = !preferPending;
                }
            }

            if (action != nullptr) {
                action->state = RequestState::Processing;
            } else if ((state.stopping || backendFailed) && active == 0) {
                state.backend = nullptr;
                shouldExit = true;
            }
        }

        if (shouldExit) {
            break;
        }

        auto processAction = [&]() noexcept {
            if (action == nullptr) {
                return;
            }

            if (wasRunning) {
                RemoveTransfer(backend, *action);
                --active;
                DestroyTransfer(*action);
                Finish(state, *action,
                       backendFailed ? ErrorCode::DependencyFailed : ErrorCode::IoError,
                       actionExpired && !backendFailed);
                return;
            }

            bool cancelled = false;
            {
                platform::LockGuard lock(state.gate);
                cancelled = action->cancelled;
            }

            if (cancelled || backendFailed) {
                Finish(state, *action,
                       backendFailed ? ErrorCode::DependencyFailed : ErrorCode::Cancelled);
                return;
            }

            const uint64 elapsedMs =
                ElapsedMs(action->submittedNs, platform::MonotonicNanoseconds());
            if (elapsedMs >= state.options.timeoutMs) {
                Finish(state, *action, ErrorCode::IoError, true);
                return;
            }

            const uint32 remainingMs = state.options.timeoutMs - static_cast<uint32>(elapsedMs);
            auto* transfer = InitializeAt<detail::HttpTransfer>(
                action->transferStorage, state.allocator, action->request,
                state.options.maxResponseBodyBytes, state.options.maxResponseHeaderBytes);
            action->hasTransfer = true;
            auto created =
                transfer->Initialize(backend, state.options.connectTimeoutMs, remainingMs);
            if (created) {
                const uint64 afterInitMs =
                    ElapsedMs(action->submittedNs, platform::MonotonicNanoseconds());
                if (afterInitMs >= state.options.timeoutMs) {
                    DestroyTransfer(*action);
                    Finish(state, *action, ErrorCode::IoError, true);
                    return;
                }

                created = transfer->SetTimeout(state.options.timeoutMs -
                                               static_cast<uint32>(afterInitMs));
                if (created) {
                    created = backend.Add(*transfer);
                }
            }

            if (!created) {
                const ErrorCode error = created.Error();
                DestroyTransfer(*action);
                Finish(state, *action, error);
                return;
            }

            ++active;
            {
                platform::LockGuard lock(state.gate);
                action->state = RequestState::Running;
            }
        };
        processAction();

        if (backendFailed) {
            continue;
        }

        bool expiredRunning = false;
        {
            platform::LockGuard lock(state.gate);
            const uint64 now = platform::MonotonicNanoseconds();
            for (RequestNode* node = state.requests; node != nullptr; node = node->next) {
                if (node->state == RequestState::Running &&
                    ElapsedMs(node->submittedNs, now) >= state.options.timeoutMs) {
                    expiredRunning = true;
                    break;
                }
            }
        }

        if (expiredRunning) {
            continue;
        }

        if (!backend.Perform()) {
            backendFailed = true;
            MarkBackendFailed(state, "perform");
            continue;
        }

        bool completedAny = false;
        while (detail::HttpTransfer* completed = backend.TakeCompleted()) {
            completedAny = true;
            RequestNode* owner = nullptr;
            {
                platform::LockGuard lock(state.gate);
                for (RequestNode* node = state.requests; node != nullptr; node = node->next) {
                    if (node->state == RequestState::Running && node->Transfer() == completed) {
                        owner = node;
                        node->state = RequestState::Processing;
                        break;
                    }
                }
            }

            if (owner == nullptr) {
                platform::Fatal("HTTP completion has no owning request");
            }

            RemoveTransfer(backend, *owner);
            --active;
            owner->completion.statusCode = completed->StatusCode();
            owner->completion.backendCode = completed->BackendCode();
            const ErrorCode error = completed->Error();
            const bool timedOut =
                completed->TimedOut() ||
                (error == ErrorCode::None &&
                 ElapsedMs(owner->submittedNs, platform::MonotonicNanoseconds()) >=
                     state.options.timeoutMs);
            owner->completion.body = completed->TakeBody();
            owner->completion.rawHeaders = completed->TakeRawHeaders();
            DestroyTransfer(*owner);
            Finish(state, *owner, timedOut ? ErrorCode::IoError : error, timedOut);
        }

        if (action == nullptr && !completedAny && !backend.Wait(waitMs)) {
            backendFailed = true;
            MarkBackendFailed(state, "wait");
        }
    }
}

bool ValidOptions(const HttpClientOptions& options) noexcept {
    return options.maxRequests != 0 && options.maxConcurrent != 0 &&
           options.maxConcurrent <= options.maxRequests && options.connectTimeoutMs != 0 &&
           options.timeoutMs != 0 &&
           options.connectTimeoutMs <= static_cast<uint32>(NumericLimits<long>::Max()) &&
           options.timeoutMs <= static_cast<uint32>(NumericLimits<long>::Max());
}

} // namespace

HttpClient::HttpClient(Allocator& allocator) noexcept : allocator_(allocator) {
}

HttpClient::~HttpClient() noexcept {
    Shutdown();
    auto* state = static_cast<ClientState*>(state_);
    if (state == nullptr) {
        return;
    }

    while (state->requests != nullptr) {
        RequestNode* node = state->requests;
        state->requests = node->next;
        DestroyNode(*state, node);
    }

    DestroyAt(state);
    DeallocateState(allocator_, state);
}

Result<void> HttpClient::Initialize(HttpClientOptions options,
                                    Delegate<void()> onCompletion) noexcept {
    if (state_ != nullptr || !ValidOptions(options)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto memory = allocator_.Allocate(sizeof(ClientState), alignof(ClientState));
    if (!memory) {
        return Result<void>::Failure(memory.Error());
    }

    auto* state =
        InitializeAt<ClientState>(memory.Value(), allocator_, options, Move(onCompletion));
    if (state->worker.Start(&WorkerMain, state, {.name = "HttpRequest"}) !=
        platform::ThreadStatus::Success) {
        DestroyAt(state);
        DeallocateState(allocator_, state);
        Log::Error(LogHttpRequest, "The HTTP worker thread could not start");
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    if (state->ready.Wait() != platform::WaitResult::Signaled) {
        {
            platform::LockGuard lock(state->gate);
            state->stopping = true;
            WakeLocked(*state);
        }

        if (state->worker.Join() != platform::ThreadStatus::Success) {
            platform::Fatal("HTTP worker thread could not be joined after startup failure");
        }

        DestroyAt(state);
        DeallocateState(allocator_, state);
        Log::Error(LogHttpRequest, "Waiting for the HTTP worker thread to start failed");
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    if (state->startError != ErrorCode::None) {
        const ErrorCode error = state->startError;
        if (state->worker.Join() != platform::ThreadStatus::Success) {
            platform::Fatal("HTTP worker thread could not be joined after startup failure");
        }

        DestroyAt(state);
        DeallocateState(allocator_, state);
        Log::Error(LogHttpRequest, "The HTTP transfer backend could not start ({Error})",
                   ErrorCodeName(error));
        return Result<void>::Failure(error);
    }

    state_ = state;
    return Result<void>::Success();
}

Result<uint64> HttpClient::Submit(HttpRequest&& request) noexcept {
    auto* state = static_cast<ClientState*>(state_);
    if (state == nullptr) {
        return Result<uint64>::Failure(ErrorCode::NotReady);
    }

    usize bytes = request.Body().Size();
    const usize sizes[] = {request.Url().ByteCount(), request.Method().ByteCount(),
                           request.Headers().TotalBytes()};
    for (usize size : sizes) {
        if (size > MaxSize - bytes) {
            return Result<uint64>::Failure(ErrorCode::Overflow);
        }

        bytes += size;
    }

    auto memory = allocator_.Allocate(sizeof(RequestNode), alignof(RequestNode));
    if (!memory) {
        return Result<uint64>::Failure(memory.Error());
    }

    uint64 id = 0;
    ErrorCode error = ErrorCode::None;
    {
        platform::LockGuard lock(state->gate);
        if (state->stopping) {
            error = ErrorCode::ShuttingDown;
        } else if (state->failed) {
            error = ErrorCode::DependencyFailed;
        } else if (state->backend == nullptr) {
            error = ErrorCode::ShuttingDown;
        } else if (state->requestCount >= state->options.maxRequests ||
                   state->requestBytes > state->options.maxRequestBytes ||
                   bytes > state->options.maxRequestBytes - state->requestBytes) {
            error = ErrorCode::CapacityExceeded;
        } else if (state->nextId == 0) {
            error = ErrorCode::Overflow;
        } else {
            id = state->nextId++;
            auto* node = InitializeAt<RequestNode>(memory.Value(), allocator_, Move(request), id,
                                                   platform::MonotonicNanoseconds(), bytes);
            if (state->tail != nullptr) {
                state->tail->next = node;
            } else {
                state->requests = node;
            }

            state->tail = node;
            ++state->requestCount;
            state->requestBytes += bytes;
            WakeLocked(*state);
        }
    }

    if (error != ErrorCode::None) {
        if (!allocator_.Deallocate(memory.Value())) {
            platform::Fatal("HTTP request allocation deallocation was refused");
        }

        return Result<uint64>::Failure(error);
    }

    return Result<uint64>::Success(id);
}

Result<void> HttpClient::Cancel(uint64 id) noexcept {
    auto* state = static_cast<ClientState*>(state_);
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    platform::LockGuard lock(state->gate);
    for (RequestNode* node = state->requests; node != nullptr; node = node->next) {
        if (node->completion.id == id && node->state != RequestState::Completed) {
            node->cancelled = true;
            WakeLocked(*state);
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<HttpCompletion> HttpClient::TryTakeCompletion() noexcept {
    auto* state = static_cast<ClientState*>(state_);
    if (state == nullptr) {
        return Result<HttpCompletion>::Failure(ErrorCode::NotReady);
    }

    RequestNode* node = nullptr;
    {
        platform::LockGuard lock(state->gate);
        RequestNode** cursor = &state->requests;
        RequestNode* previous = nullptr;
        while (*cursor != nullptr && (*cursor)->state != RequestState::Completed) {
            previous = *cursor;
            cursor = &(*cursor)->next;
        }

        if (*cursor == nullptr) {
            return Result<HttpCompletion>::Failure(ErrorCode::NotReady);
        }

        node = *cursor;
        *cursor = node->next;
        if (state->tail == node) {
            state->tail = previous;
        }

        --state->requestCount;
        state->requestBytes -= node->requestBytes;
    }

    HttpCompletion completion(Move(node->completion));
    DestroyNode(*state, node);
    return Result<HttpCompletion>::Success(Move(completion));
}

void HttpClient::Shutdown() noexcept {
    auto* state = static_cast<ClientState*>(state_);
    if (state == nullptr) {
        return;
    }

    platform::LockGuard shutdownLock(state->shutdownGate);
    {
        platform::LockGuard lock(state->gate);
        state->stopping = true;
        WakeLocked(*state);
    }

    if (state->worker.IsJoinable() && state->worker.Join() != platform::ThreadStatus::Success) {
        platform::Fatal("HTTP worker thread could not be joined");
    }
}

} // namespace rocks::http
