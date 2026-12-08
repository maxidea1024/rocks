#include "WebImagesPage.h"

#include "WebImageGrid.h"
#include "WebImageLoader.h"
#include "WebImageRows.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogWebImages{"UiDemo.WebImages"};
// 탭 여백·간격이다(UE 갤러리 탭 여백 8과 같은 견본 값).
constexpr float PageMargin = 8.0f;
constexpr float ToolbarSpacing = 6.0f;
constexpr float ToolbarBottomGap = 5.0f;
constexpr float StatusBottomGap = 3.0f;
constexpr float GridSideMargin = 4.0f;

// 실패를 남긴다(이 탭의 일은 계속한다 — 그 칸만 그 상태로 남는다).
void Report(StringView action, const Result<void>& done) noexcept {
    if (!done) {
        Log::Warning(LogWebImages, "Web images could not {Action}: {Error}", action,
                     ErrorCodeName(done.Error()));
    }
}

} // namespace

WebImagesPage::WebImagesPage(GalleryContext& context, WebImageLoader* loader) noexcept
    : context_(context), loader_(loader) {
}

ErrorCode WebImagesPage::CompletionError(const RemoteImageView& view) const noexcept {
    if (loader_->State(view) == image::RemoteImageState::Ready) {
        return ErrorCode::None;
    }

    const auto error = loader_->Error(view);
    return error != ErrorCode::None ? error : ErrorCode::InvalidArgument;
}

bool WebImagesPage::IsState(const SharedPtr<RemoteImageView>& view,
                            image::RemoteImageState state) const noexcept {
    return view && loader_ != nullptr && loader_->State(*view) == state;
}

Result<SharedPtr<WebImagesPage>> WebImagesPage::Create(GalleryContext& context,
                                                       Span<const WebImageSample> catalog,
                                                       WebImageLoader* loader,
                                                       Delegate<void()> onClearCache) noexcept {
    if (catalog.Size() > NumericLimits<uint32>::Max()) {
        return Result<SharedPtr<WebImagesPage>>::Failure(ErrorCode::CapacityExceeded);
    }

    auto page = SharedPtr<WebImagesPage>::TryMake(context.allocator, context, loader);
    if (!page) {
        return page;
    }

    auto built =
        page.Value()->Initialize(WeakPtr<WebImagesPage>(page.Value()), catalog, Move(onClearCache));
    return built ? Move(page) : Result<SharedPtr<WebImagesPage>>::Failure(built.Error());
}

Result<void> WebImagesPage::Initialize(const WeakPtr<WebImagesPage>& self,
                                       Span<const WebImageSample> catalog,
                                       Delegate<void()> onClearCache) noexcept {
    auto& allocator = context_.allocator;
    auto rows = SharedPtr<WebImageRows>::TryMake(allocator, context_, catalog);
    if (!rows) {
        return Result<void>::Failure(rows.Error());
    }

    rows_ = rows.Value();
    if (auto sized = rows_->items.TryResize(catalog.Size()); !sized) {
        return sized;
    }

    auto load = MakeTextButton(context_, "Load All", PrimaryButtonStyle());
    auto stop = MakeTextButton(context_, "Stop", DefaultButtonStyle());
    auto clear = MakeTextButton(context_, "Clear Cache", DefaultButtonStyle());
    auto progress = MakeText(context_, "");
    auto cache = MakeText(context_, "");
    auto toolbar = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto stack = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto grid = MakeWebImageGrid(context_, rows_);
    const auto error = FirstError(load, stop, clear, progress, cache, toolbar, stack, grid);
    if (error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    load_ = load.Value();
    stop_ = stop.Value();
    clear_ = clear.Value();
    progress_ = progress.Value();
    cacheStatus_ = cache.Value();
    load_->SetOnClicked(Delegate<void()>::CreateLambda([self]() noexcept {
        if (auto page = self.Lock()) {
            page->Start();
        }
    }));
    stop_->SetOnClicked(Delegate<void()>::CreateLambda([self]() noexcept {
        if (auto page = self.Lock()) {
            page->Stop();
        }
    }));
    clear_->SetOnClicked(Move(onClearCache));
    auto built = toolbar.Value()->SetSpacing(ToolbarSpacing);
    const SharedPtr<Element> controls[] = {load_, stop_, clear_};
    for (const auto& button : controls) {
        if (built) {
            built = toolbar.Value()->TryAddChild(button);
        }
    }

    if (built) {
        built = toolbar.Value()->TryAddSlot(
            progress_, {.before = ToolbarSpacing, .alignment = StackAlignment::Center});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(toolbar.Value(), {.before = PageMargin,
                                                            .after = ToolbarBottomGap,
                                                            .crossBefore = PageMargin,
                                                            .crossAfter = PageMargin});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(cacheStatus_,
                                          {.after = StatusBottomGap, .crossBefore = PageMargin});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(grid.Value(), {.rule = StackSizeRule::Fill,
                                                         .crossBefore = GridSideMargin,
                                                         .crossAfter = GridSideMargin});
    }

    if (built) {
        root_ = stack.Value();
        cacheStatus_->SetVisibility(Visibility::Collapsed);
        counts_.queued = catalog.Size();
        UpdateControls();
    }

    return built;
}

SharedPtr<Element> WebImagesPage::Root() const noexcept {
    return root_;
}

WebImageCounts WebImagesPage::Counts() const noexcept {
    return counts_;
}

WebImageControls WebImagesPage::Controls() const noexcept {
    return {.load = load_->IsEnabled(), .stop = stop_->IsEnabled(), .clear = clear_->IsEnabled()};
}

bool WebImagesPage::IsRunning() const noexcept {
    return running_;
}

const RemoteImageView* WebImagesPage::Image(usize index) const noexcept {
    return index < rows_->items.Size() ? rows_->items[index].image.Get() : nullptr;
}

const RemoteImageView* WebImagesPage::Request(usize index) const noexcept {
    return index < rows_->items.Size() ? rows_->items[index].request.Get() : nullptr;
}

WebImageItemState WebImagesPage::ItemState(usize index) const noexcept {
    return index < rows_->items.Size() ? rows_->items[index].state : WebImageItemState::Queued;
}

ErrorCode WebImagesPage::ItemError(usize index) const noexcept {
    return index < rows_->items.Size() ? rows_->items[index].error : ErrorCode::None;
}

void WebImagesPage::SetCacheStatus(bool clearing, StringView message) noexcept {
    if (clearing && running_) {
        Stop();
    }

    clearing_ = clearing;
    cacheStatus_->SetVisibility(message.IsEmpty() ? Visibility::Collapsed : Visibility::Visible);
    Report("show the cache status", context_.text.SetText(*cacheStatus_, message, NormalFont));
    UpdateControls();
}

void WebImagesPage::UpdateControls() noexcept {
    const bool available = loader_ != nullptr && !clearing_;
    load_->SetEnabled(available && !running_ && !rows_->items.IsEmpty());
    stop_->SetEnabled(available && running_);
    clear_->SetEnabled(available);
    StringBuilder<> line(context_.allocator);
    if (line.TryAppendFormat("Queued {}    Active {}    Ready {}    Failed {}", counts_.queued,
                             counts_.active, counts_.ready, counts_.failed)) {
        Report("show the progress", context_.text.SetText(*progress_, line.View(), NormalFont));
    }
}

void WebImagesPage::Start() noexcept {
    if (running_ || clearing_ || loader_ == nullptr || rows_->items.IsEmpty()) {
        return;
    }

    counts_ = {.queued = rows_->items.Size()};
    for (usize i = 0; i < rows_->items.Size(); ++i) {
        rows_->SetState(i, WebImageItemState::Queued);
    }

    running_ = true;
    UpdateControls();
}

void WebImagesPage::Stop() noexcept {
    if (!running_) {
        return;
    }

    for (usize i = 0; i < counts_.active; ++i) {
        const auto index = active_[i];
        auto& item = rows_->items[index];
        if (!IsState(item.request, image::RemoteImageState::Loading)) {
            Finish(index, CompletionError(*item.request));
            continue;
        }

        Report("release a request", loader_->SetUrl(item.request, {}));
        if (item.request == item.image) {
            Report("clear a tile", rows_->Show(index, {}));
        }

        item.request.Reset();
    }

    running_ = false;
    counts_ = {};
    for (usize i = 0; i < rows_->items.Size(); ++i) {
        const auto& item = rows_->items[i];
        if (IsState(item.image, image::RemoteImageState::Ready)) {
            ++counts_.ready;
            rows_->SetState(i, WebImageItemState::Ready);
        } else if (item.state == WebImageItemState::Failed ||
                   IsState(item.image, image::RemoteImageState::Failed)) {
            ++counts_.failed;
            rows_->SetState(i, WebImageItemState::Failed,
                            item.image ? loader_->Error(*item.image) : item.error);
        } else {
            ++counts_.queued;
            rows_->SetState(i, WebImageItemState::Queued);
        }
    }

    UpdateControls();
}

void WebImagesPage::Reset() noexcept {
    running_ = false;
    for (usize i = 0; i < rows_->items.Size(); ++i) {
        auto& item = rows_->items[i];
        if (item.request && loader_ != nullptr) {
            Report("release a request", loader_->SetUrl(item.request, {}));
        }

        if (item.image && item.image != item.request && loader_ != nullptr) {
            Report("release an image", loader_->SetUrl(item.image, {}));
        }

        item.request.Reset();
        Report("clear a tile", rows_->Show(i, {}));
        rows_->SetState(i, WebImageItemState::Queued);
    }

    counts_ = {.queued = rows_->items.Size()};
    UpdateControls();
}

void WebImagesPage::Finish(usize index, ErrorCode error) noexcept {
    auto& item = rows_->items[index];
    if (auto shown = rows_->Show(index, item.request); !shown) {
        error = shown.Error();
        Report("clear a tile", rows_->Show(index, {}));
    }

    item.request.Reset();
    if (error == ErrorCode::None) {
        ++counts_.ready;
        rows_->SetState(index, WebImageItemState::Ready);
    } else {
        ++counts_.failed;
        rows_->SetState(index, WebImageItemState::Failed, error);
    }
}

void WebImagesPage::Submit(usize index) noexcept {
    --counts_.queued;
    auto& item = rows_->items[index];
    auto view = SharedPtr<RemoteImageView>::TryMake(context_.allocator, context_.allocator);
    if (!view) {
        Finish(index, view.Error());
        return;
    }

    item.request = view.Value();
    if (IsState(item.image, image::RemoteImageState::Ready)) {
        Report("skip the fade", item.request->SetFadeInDuration(0));
    }

    if (auto requested = loader_->SetUrl(item.request, rows_->catalog[index].url); !requested) {
        Finish(index, requested.Error());
        return;
    }

    if (!IsState(item.request, image::RemoteImageState::Loading)) {
        Finish(index, CompletionError(*item.request));
        return;
    }

    if (!IsState(item.image, image::RemoteImageState::Ready)) {
        if (auto shown = rows_->Show(index, item.request); !shown) {
            Finish(index, shown.Error());
            return;
        }
    }

    rows_->SetState(index, WebImageItemState::Loading);
    active_[counts_.active++] = index;
}

bool WebImagesPage::Pump() noexcept {
    if (!running_) {
        return false;
    }

    bool changed = false;
    for (usize slot = 0; slot < counts_.active;) {
        const auto index = active_[slot];
        const auto& request = rows_->items[index].request;
        if (IsState(request, image::RemoteImageState::Loading)) {
            ++slot;
            continue;
        }

        Finish(index, CompletionError(*request));
        active_[slot] = active_[--counts_.active];
        changed = true;
    }

    rows_->UpdateVisibleRange();
    usize visibleQueued = 0;
    for (usize index = rows_->visibleFirst; index < rows_->visibleEnd; ++index) {
        visibleQueued += rows_->items[index].state == WebImageItemState::Queued;
    }

    usize available = MaxActive - counts_.active;
    // 화면 밖의 느린 요청이 슬롯을 전부 막으면 이 탭의 구독을 내려놓고 다시 대기시킨다.
    // 다른 뷰가 같은 URL을 구독하고 있으면 그 요청까지 취소하지 않는다.
    for (usize slot = counts_.active; slot > 0 && visibleQueued > available; --slot) {
        if (!rows_->IsVisible(active_[slot - 1])) {
            Suspend(slot - 1);
            ++available;
            changed = true;
        }
    }

    for (usize started = 0; started < MaxActive && counts_.active < MaxActive && counts_.queued;
         ++started) {
        const usize next = NextQueued();
        if (next == IndexNone) {
            // 대기 수와 칸 상태가 어긋났다(계약 위반) — 크게 알리고 대기를 비운다.
            Log::Error(LogWebImages, "{Queued} web images were counted as queued but none were",
                       counts_.queued);
            counts_.queued = 0;
            break;
        }

        Submit(next);
        changed = true;
    }

    running_ = counts_.active || counts_.queued;
    if (changed) {
        UpdateControls();
    }

    return running_;
}

usize WebImagesPage::NextQueued() const noexcept {
    for (usize index = rows_->visibleFirst; index < rows_->visibleEnd; ++index) {
        if (rows_->items[index].state == WebImageItemState::Queued) {
            return index;
        }
    }

    for (usize index = 0; index < rows_->items.Size(); ++index) {
        if (rows_->items[index].state == WebImageItemState::Queued) {
            return index;
        }
    }

    return IndexNone;
}

void WebImagesPage::Suspend(usize slot) noexcept {
    const usize index = active_[slot];
    auto& item = rows_->items[index];
    Report("release a request", loader_->SetUrl(item.request, {}));
    if (item.request == item.image) {
        Report("clear a tile", rows_->Show(index, {}));
    }

    item.request.Reset();
    rows_->SetState(index, WebImageItemState::Queued);
    active_[slot] = active_[--counts_.active];
    ++counts_.queued;
}

} // namespace rocks::ui::gallery
