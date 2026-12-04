#include <RemoteImage/RemoteImageService.h>

#include "RemoteImageDecode.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <HttpCache/CachedHttpClient.h>
#include <HttpRequest/HttpSyntax.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Task/WorkerScheduler.h>

namespace rocks::image::detail {

struct RemoteImageEntry {
    explicit RemoteImageEntry(Allocator& allocator) noexcept : url(allocator) {
    }

    String url;
    RemoteImageState state = RemoteImageState::Loading;
    ErrorCode error = ErrorCode::None;
    SharedPtr<RemoteImagePixels> pixels;
};

// 작업은 소유 스레드의 레코드에 접근하지 않는다. 워커의 terminal 상태를 확인한 뒤에만
// 픽셀을 entry에 게시하므로 핸들은 불완전한 이미지나 이동 중인 배열을 볼 수 없다.
struct ImageRequest {
    SharedPtr<RemoteImageEntry> entry;
    SharedPtr<RemoteImagePixels> decoding;
    WorkerTaskHandle task;
    uint64 httpId = 0;
    uint64 receivedMs = 0;
    uint64 freshMs = 0;
    uint64 lastUseMs = 0;
    bool cancelled = false;
    bool retriedDecode = false;
};

struct RemoteImageServiceState {
    RemoteImageServiceState(Allocator& allocator, RemoteImageOptions settings,
                            Delegate<void()>&& notify) noexcept
        : options(settings), onProgress(Move(notify)), workers(allocator), ioWorkers(allocator),
          http(allocator), requests(allocator) {
    }

    RemoteImageOptions options;
    // Pump할 일이 생기면 작업 스레드에서 부른다. 작업 스레드보다 먼저 선언해 더 오래 산다.
    Delegate<void()> onProgress;
    SharedPtr<BudgetAllocator> budget;
    // 디코드 작업이다. 디스크 캐시 IO(정책·파일)는 ioWorkers로 따로 둔다 — 큰 디코드가 쌓여도
    // 캐시 정책 작업이 시간 제한 안에 시작되어 세션의 디스크 캐시가 꺼지지 않게 한다.
    WorkerScheduler workers;
    WorkerScheduler ioWorkers;
    http::CachedHttpClient http;
    Array<ImageRequest> requests;
    bool clearing = false;
};

} // namespace rocks::image::detail

namespace rocks::image {

namespace {

constexpr LogCategory LogRemoteImage{"RemoteImage"};
// 디스크 캐시 IO 스레드 수다(파일 작업은 순서대로 — 디코드와 분리).
constexpr uint32 IoWorkerCount = 1;

uint64 NowMs() noexcept {
    return platform::MonotonicMilliseconds();
}

void Fail(detail::ImageRequest& request, ErrorCode error) noexcept {
    request.entry->state = RemoteImageState::Failed;
    request.entry->error = error;
}

bool Fresh(const detail::ImageRequest& request, uint64 now) noexcept {
    return now - request.receivedMs < request.freshMs;
}

// 작업 스레드를 멈춘다(대기 중 작업은 취소, 실행 중은 끝날 때까지). 실패하면 작업이 상태를 쥔 채
// 남아 해제 후 사용이 되므로 Fatal이다.
void StopScheduler(WorkerScheduler& scheduler) noexcept {
    if (auto stopped = scheduler.Shutdown(WorkerShutdownMode::Cancel); !stopped) {
        platform::Fatal("A remote image worker scheduler could not be shut down");
    }
}

// 유효한 handle의 취소 요청은 실패하지 않는다(실패는 scheduler 계약 위반이다).
void RequestTaskCancel(const WorkerTaskHandle& task) noexcept {
    if (!task.RequestCancel()) {
        platform::Fatal("Cancelling a remote image decode task failed");
    }
}

// 디코드 작업을 멈춘다. 아직 시작하지 않았으면 소유 스레드가 회수하고(scheduler는 취소된 대기
// 작업을 본문 없이 끝내므로 끝 알림이 오지 않는다 — 회수해야 깨어남을 놓치지 않는다) 거짓을
// 돌려준다. 이미 실행 중이면 취소를 요청하고 참이다(본문 끝에서 알린다).
bool RevokeOrCancel(detail::ImageRequest& request) noexcept {
    if (auto revoked = request.task.TryRevoke(); revoked && revoked.Value()) {
        request.task.Reset();
        return false;
    }

    RequestTaskCancel(request.task);
    return true;
}

void Cancel(detail::RemoteImageServiceState& state, detail::ImageRequest& request) noexcept {
    request.cancelled = true;
    // 이미 끝난 전송은 NotFound다(완료가 곧 Pump로 온다).
    if (request.httpId) {
        if (auto cancelled = state.http.Cancel(request.httpId);
            !cancelled && cancelled.Error() != ErrorCode::NotFound) {
            Log::Warning(LogRemoteImage, "A remote image transfer could not be cancelled ({Error})",
                         ErrorCodeName(cancelled.Error()));
        }
    }

    if (request.task.IsValid() && !RevokeOrCancel(request)) {
        Fail(request, ErrorCode::Cancelled);
    }
}

// 디코드 본문이 끝났다고 알렸으면 terminal을 확정한다(본문 끝 → terminal 사이는 짧다).
void SettleDecode(const detail::ImageRequest& request) noexcept {
    if (!request.decoding || !request.decoding->finished.Load<platform::MemoryOrder::Acquire>()) {
        return;
    }

    auto waited = request.task.Wait();
    if (!waited || waited.Value() != platform::WaitResult::Signaled) {
        platform::Fatal("A remote image decode task could not be awaited after it finished");
    }
}

void DiscardClearedRequests(detail::RemoteImageServiceState& state) noexcept {
    for (usize i = state.requests.Size(); i > 0; --i) {
        const auto& task = state.requests[i - 1].task;
        if (task.IsValid()) {
            const auto status = task.Status();
            if (!status || (status.Value().state != WorkerTaskState::Succeeded &&
                            status.Value().state != WorkerTaskState::Failed &&
                            status.Value().state != WorkerTaskState::Cancelled)) {
                continue;
            }
        }

        (void)state.requests.TryRemoveAtSwap(i - 1);
    }
}

void QueueDecode(detail::RemoteImageServiceState& state, detail::ImageRequest& request) noexcept {
    request.decoding->finished.Store<platform::MemoryOrder::Relaxed>(false);
    auto body = Function<void(WorkerTaskContext&)>::TryCreate(
        state.requests.GetAllocator(),
        [pixels = request.decoding, options = state.options,
         notify = &state.onProgress](WorkerTaskContext& task) noexcept {
            if (!task.IsCancellationRequested()) {
                auto result = detail::DecodeRemoteImage(options, *pixels);
                if (!result) {
                    task.Fail(result.Error());
                }
            }

            pixels->finished.Store<platform::MemoryOrder::Release>(true);
            notify->ExecuteIfBound();
        });
    if (!body) {
        Fail(request, body.Error());
        return;
    }

    auto task = state.workers.Submit(Move(body.Value()));
    if (!task) {
        Fail(request, task.Error());
        return;
    }

    request.task = Move(task.Value());
}

void StartDecode(detail::RemoteImageServiceState& state, detail::ImageRequest& request,
                 http::CachedHttpCompletion&& cached) noexcept {
    auto& completion = cached.response;
    request.httpId = 0;
    if (request.cancelled || request.entry.UseCount() == 1) {
        Fail(request, ErrorCode::Cancelled);
        return;
    }

    if (completion.outcome != http::HttpOutcome::Succeeded) {
        Fail(request, completion.error);
        return;
    }

    if (completion.statusCode != http::HttpStatusOk) {
        Fail(request, completion.statusCode == http::HttpStatusNotFound ? ErrorCode::NotFound
                                                                        : ErrorCode::IoError);
        return;
    }

    request.receivedMs = cached.receivedMs;
    request.freshMs = cached.freshMs;

    Allocator& allocator = state.requests.GetAllocator();
    auto output = SharedPtr<detail::RemoteImagePixels>::TryMake(allocator, state.budget,
                                                                Move(completion.body));
    if (!output) {
        Fail(request, output.Error());
        return;
    }

    request.decoding = Move(output.Value());
    QueueDecode(state, request);
}

// 코덱은 다음 단계에서 필요한 임시 메모리의 총량을 제공하지 않는다. 예산 거부 시에만
// 외부 핸들이 사라진 캐시를 회수해, 원본 응답으로 한 번만 다시 시도한다.
bool ReleaseIdlePixels(detail::RemoteImageServiceState& state) noexcept {
    bool released = false;
    for (auto& item : state.requests) {
        if (item.entry->state == RemoteImageState::Ready && item.entry.UseCount() == 1 &&
            item.entry->pixels) {
            item.entry->pixels.Reset();
            item.freshMs = 0;
            released = true;
        }
    }

    return released;
}

void PollDecode(detail::RemoteImageServiceState& state, detail::ImageRequest& request) noexcept {
    SettleDecode(request);
    auto status = request.task.Status();
    if (!status) {
        Fail(request, status.Error());
        return;
    }

    switch (status.Value().state) {
    case WorkerTaskState::Succeeded:
        request.entry->pixels = Move(request.decoding);
        request.entry->state = RemoteImageState::Ready;
        break;
    case WorkerTaskState::Failed:
        if (!request.cancelled && !request.retriedDecode && request.entry.UseCount() > 1 &&
            request.decoding->budgetDenied && ReleaseIdlePixels(state)) {
            request.retriedDecode = true;
            request.task.Reset();
            QueueDecode(state, request);
            return;
        }

        Fail(request, status.Value().error);
        break;
    case WorkerTaskState::Cancelled:
        Fail(request, ErrorCode::Cancelled);
        break;
    default:
        return;
    }

    request.task.Reset();
}

} // namespace

RemoteImageState RemoteImageHandle::State() const noexcept {
    return entry_ ? entry_->state : RemoteImageState::Empty;
}

ErrorCode RemoteImageHandle::Error() const noexcept {
    return entry_ ? entry_->error : ErrorCode::None;
}

StringView RemoteImageHandle::Url() const noexcept {
    return entry_ ? entry_->url.View() : StringView{};
}

uint32 RemoteImageHandle::Width() const noexcept {
    return entry_ && entry_->pixels ? entry_->pixels->width : 0;
}

uint32 RemoteImageHandle::Height() const noexcept {
    return entry_ && entry_->pixels ? entry_->pixels->height : 0;
}

Span<const uint8> RemoteImageHandle::Pixels() const noexcept {
    return entry_ && entry_->pixels ? entry_->pixels->rgba.View() : Span<const uint8>{};
}

RemoteImageService::RemoteImageService(Allocator& allocator) noexcept : allocator_(allocator) {
}

RemoteImageService::~RemoteImageService() noexcept {
    Shutdown();
}

Result<void> RemoteImageService::Initialize(RemoteImageOptions options,
                                            Delegate<void()> onProgress) noexcept {
    if (state_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!options.maxEntries || !options.maxTransfers || !options.decodeWorkers ||
        options.maxTransfers > options.maxEntries || !options.maxDimension ||
        !options.maxPixelBytes || !options.maxEncodedBytes || !options.decodeBudgetBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto created = SharedPtr<detail::RemoteImageServiceState>::TryMake(allocator_, allocator_,
                                                                       options, Move(onProgress));
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    auto& state = *created.Value();
    auto budget =
        SharedPtr<BudgetAllocator>::TryMake(allocator_, allocator_, options.decodeBudgetBytes);
    if (!budget) {
        return Result<void>::Failure(budget.Error());
    }

    state.budget = Move(budget.Value());
    http::HttpClientOptions httpOptions;
    httpOptions.maxRequests = options.maxEntries;
    httpOptions.maxConcurrent = options.maxTransfers;
    httpOptions.maxResponseBodyBytes = options.maxEncodedBytes;
    auto workers = state.workers.Start(
        {.workerCount = options.decodeWorkers, .maxInFlight = options.maxEntries});
    if (!workers) {
        return workers;
    }

    // 캐시는 요청마다 한 번에 파일 작업 하나와 삭제 작업 하나를 낸다.
    auto ioWorkers = state.ioWorkers.Start(
        {.workerCount = IoWorkerCount, .maxInFlight = options.maxEntries + 1});
    if (!ioWorkers) {
        StopScheduler(state.workers);
        return ioWorkers;
    }

    auto http = state.http.Initialize(
        httpOptions, state.ioWorkers, options.cacheDirectory, options.maxDiskBytes,
        Delegate<void()>::CreateLambda([&state]() noexcept { state.onProgress.ExecuteIfBound(); }));
    if (!http) {
        StopScheduler(state.ioWorkers);
        StopScheduler(state.workers);
        return http;
    }

    state.options.cacheDirectory = {};
    state_ = Move(created.Value());
    return Result<void>::Success();
}

Result<RemoteImageHandle> RemoteImageService::Request(StringView url) noexcept {
    using Return = Result<RemoteImageHandle>;
    if (!state_) {
        return Return::Failure(ErrorCode::NotReady);
    }

    if (state_->clearing) {
        return Return::Failure(ErrorCode::Busy);
    }

    http::HttpRequest httpRequest(allocator_);
    if (auto valid = httpRequest.TrySetUrl(url); !valid) {
        return Return::Failure(valid.Error());
    }

    const auto wireUrl = httpRequest.Url();
    auto& items = state_->requests;
    // 마지막 구독자가 닫힌 뒤 다음 프레임 전에 취소가 끝났을 수 있다(진행 여부는 여기서 필요 없다).
    if (items.Size() == state_->options.maxEntries) {
        Pump();
    }

    const uint64 now = NowMs();
    usize oldest = items.Size();
    for (usize i = 0; i < items.Size(); ++i) {
        auto& item = items[i];
        const bool loading = item.entry->state == RemoteImageState::Loading;
        const bool reusable =
            item.httpId != 0 || (item.entry->state != RemoteImageState::Failed && Fresh(item, now));
        if (!item.cancelled && reusable && item.entry->url.View() == wireUrl) {
            item.lastUseMs = now;
            return Return::Success(RemoteImageHandle(item.entry));
        }

        if (!loading && (oldest == items.Size() || item.lastUseMs < items[oldest].lastUseMs)) {
            oldest = i;
        }
    }

    const bool replace = items.Size() == state_->options.maxEntries;
    if (replace && oldest == items.Size()) {
        return Return::Failure(ErrorCode::CapacityExceeded);
    }

    detail::ImageRequest item;
    auto entry = SharedPtr<detail::RemoteImageEntry>::TryMake(allocator_, allocator_);
    if (!entry) {
        return Return::Failure(entry.Error());
    }

    if (auto saved = entry.Value()->url.TryAssign(wireUrl); !saved) {
        return Return::Failure(saved.Error());
    }

    item.entry = entry.Value();
    item.lastUseMs = now;
    detail::ImageRequest* record = &item;
    if (!replace) {
        auto added = items.TryEmplaceBack(Move(item));
        if (!added) {
            return Return::Failure(added.Error());
        }

        record = added.Value();
    }

    auto submitted = state_->http.Submit(Move(httpRequest));
    if (!submitted) {
        if (!replace) {
            (void)items.TryRemoveAt(items.Size() - 1);
        }

        return Return::Failure(submitted.Error());
    }

    record->httpId = submitted.Value();
    if (replace) {
        items[oldest] = Move(item);
    }

    return Return::Success(RemoteImageHandle(Move(entry.Value())));
}

Result<void> RemoteImageService::BeginClearCache() noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto& state = *state_;
    if (state.clearing) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto started = state.http.BeginClearCache(); !started) {
        return started;
    }

    state.clearing = true;
    for (auto& request : state.requests) {
        if (request.entry->state == RemoteImageState::Loading) {
            Fail(request, ErrorCode::Cancelled);
        }

        // 아직 시작하지 않은 디코드는 회수하고(그 결과는 버린다), 실행 중이면 취소를 요청한다 —
        // DiscardClearedRequests가 terminal이 된 것만 지운다(실행 중인 것은 본문 끝 알림 뒤).
        if (request.task.IsValid()) {
            RevokeOrCancel(request);
        }
    }

    DiscardClearedRequests(state);
    return Result<void>::Success();
}

Result<bool> RemoteImageService::PollClearCache() const noexcept {
    if (!state_) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    return state_->clearing ? Result<bool>::Success(false) : state_->http.PollClearCache();
}

bool RemoteImageService::Pump() noexcept {
    if (!state_) {
        return false;
    }

    auto& state = *state_;
    bool pending = state.http.Pump();
    for (auto result = state.http.TryTakeCompletion(); result;
         result = state.http.TryTakeCompletion()) {
        if (state.clearing) {
            continue;
        }

        for (auto& item : state.requests) {
            if (item.httpId == result.Value().response.id) {
                StartDecode(state, item, Move(result.Value()));
                break;
            }
        }
    }

    if (state.clearing) {
        // 이전 디코딩의 결과는 게시하지 않는다. 워커가 예산과 캡처를 반환한 뒤
        // 새 요청이 같은 메모리 예산을 사용할 수 있다.
        DiscardClearedRequests(state);
        const auto cleared = state.http.PollClearCache();
        state.clearing = !state.requests.IsEmpty() || (cleared && !cleared.Value());
        return pending || state.clearing;
    }

    const uint64 now = NowMs();
    for (usize i = state.requests.Size(); i > 0; --i) {
        auto& item = state.requests[i - 1];
        if (item.task.IsValid()) {
            PollDecode(state, item);
        }

        if (item.entry->state == RemoteImageState::Loading) {
            pending = true;
            if (!item.cancelled && item.entry.UseCount() == 1) {
                Cancel(state, item);
            }
        } else if (item.entry->state == RemoteImageState::Failed || item.cancelled ||
                   !Fresh(item, now)) {
            (void)state.requests.TryRemoveAtSwap(i - 1);
        }
    }

    return pending;
}

void RemoteImageService::Shutdown() noexcept {
    if (!state_) {
        return;
    }

    for (auto& item : state_->requests) {
        if (item.entry->state == RemoteImageState::Loading) {
            Fail(item, ErrorCode::Cancelled);
        }
    }

    state_->http.Shutdown();
    StopScheduler(state_->ioWorkers);
    StopScheduler(state_->workers);
    state_.Reset();
}

} // namespace rocks::image
