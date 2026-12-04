#include <RemoteImage/RemoteImageService.h>

#include "RemoteImageDecode.h"

#include <Core/Text/String.h>
#include <HttpCache/CachedHttpClient.h>
#include <Platform/Clock.h>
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
    RemoteImageServiceState(Allocator& allocator, RemoteImageOptions settings) noexcept
        : options(settings), workers(allocator), http(allocator), requests(allocator) {
    }

    RemoteImageOptions options;
    SharedPtr<BudgetAllocator> budget;
    WorkerScheduler workers;
    http::CachedHttpClient http;
    Array<ImageRequest> requests;
    bool clearing = false;
};

} // namespace rocks::image::detail

namespace rocks::image {

namespace {

using detail::ImageRequest;
using detail::RemoteImageServiceState;

uint64 NowMs() noexcept {
    return platform::MonotonicNanoseconds() / 1'000'000;
}

void Fail(ImageRequest& request, ErrorCode error) noexcept {
    request.entry->state = RemoteImageState::Failed;
    request.entry->error = error;
}

bool Fresh(const ImageRequest& request, uint64 now) noexcept {
    return now - request.receivedMs < request.freshMs;
}

void Cancel(RemoteImageServiceState& state, ImageRequest& request) noexcept {
    request.cancelled = true;
    if (request.httpId) {
        (void)state.http.Cancel(request.httpId);
    }

    if (request.task.IsValid()) {
        (void)request.task.RequestCancel();
    }
}

void DiscardClearedRequests(RemoteImageServiceState& state) noexcept {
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

void QueueDecode(RemoteImageServiceState& state, ImageRequest& request) noexcept {
    auto body = Function<void(WorkerTaskContext&)>::TryCreate(
        state.requests.GetAllocator(),
        [pixels = request.decoding, options = state.options](WorkerTaskContext& task) noexcept {
            if (!task.IsCancellationRequested()) {
                auto result = detail::DecodeRemoteImage(options, *pixels);
                if (!result) {
                    task.Fail(result.Error());
                }
            }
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

void StartDecode(RemoteImageServiceState& state, ImageRequest& request,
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

    if (completion.statusCode != 200) {
        Fail(request, completion.statusCode == 404 ? ErrorCode::NotFound : ErrorCode::IoError);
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
bool ReleaseIdlePixels(RemoteImageServiceState& state) noexcept {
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

void PollDecode(RemoteImageServiceState& state, ImageRequest& request) noexcept {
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

Result<void> RemoteImageService::Initialize(RemoteImageOptions options) noexcept {
    if (state_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!options.maxEntries || !options.maxTransfers || !options.decodeWorkers ||
        options.maxTransfers > options.maxEntries || !options.maxDimension ||
        !options.maxPixelBytes || !options.maxEncodedBytes || !options.decodeBudgetBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto created = SharedPtr<RemoteImageServiceState>::TryMake(allocator_, allocator_, options);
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

    auto http = state.http.Initialize(httpOptions, state.workers, options.cacheDirectory,
                                      options.maxDiskBytes);
    if (!http) {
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
    // 마지막 구독자가 닫힌 뒤 다음 프레임 전에 취소가 끝났을 수 있다.
    if (items.Size() == state_->options.maxEntries) {
        (void)Pump();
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

    ImageRequest item;
    auto entry = SharedPtr<detail::RemoteImageEntry>::TryMake(allocator_, allocator_);
    if (!entry) {
        return Return::Failure(entry.Error());
    }

    if (auto saved = entry.Value()->url.TryAssign(wireUrl); !saved) {
        return Return::Failure(saved.Error());
    }

    item.entry = entry.Value();
    item.lastUseMs = now;
    ImageRequest* record = &item;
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

        if (request.task.IsValid()) {
            (void)request.task.RequestCancel();
            (void)request.task.TryRevoke();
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
    (void)state_->workers.Shutdown(WorkerShutdownMode::Cancel);
    state_.Reset();
}

} // namespace rocks::image
