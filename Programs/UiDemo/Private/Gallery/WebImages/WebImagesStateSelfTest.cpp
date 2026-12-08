#include "WebImagesStateSelfTest.h"

#include "WebImageLoader.h"
#include "WebImagesPage.h"

#include <Core/Diagnostics/Log.h>
#include <UiRemoteImage/RemoteImageView.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogWebImagesState{"UiDemo.SelfTest.WebImages"};
using image::RemoteImageState;

// 견본 6칸이다(동시 상한 4보다 많아 대기가 남는다). 주소는 가짜 loader 안에서만 쓴다.
constexpr WebImageSample Samples[] = {
    {.title = "Fake 0", .url = "https://fake.invalid/0.png"},
    {.title = "Fake 1", .url = "https://fake.invalid/1.png"},
    {.title = "Fake 2", .url = "https://fake.invalid/2.png"},
    {.title = "Fake 3", .url = "https://fake.invalid/3.png"},
    {.title = "Fake 4", .url = "https://fake.invalid/4.png"},
    {.title = "Fake 5", .url = "https://fake.invalid/5.png"},
};
constexpr usize SampleCount = sizeof(Samples) / sizeof(Samples[0]);
static_assert(SampleCount > WebImagesMaxActive, "the fixture must leave queued tiles");
// 5항의 기대 수(대기 2·진행 2, 진행 칸 0·1·4·5)는 상한 4와 6칸을 전제한다.
static_assert(WebImagesMaxActive == 4 && SampleCount == 6,
              "the restart step expectations assume four slots and six tiles");

// 네트워크 없는 loader다. 요청은 Loading으로 남고 Complete가 끝낸다. instantUrl은 SetUrl 안에서
// Ready(캐시 적중), refuseUrl은 SetUrl이 Busy로 거절한다. 뷰는 주소로 찾는다 — 페이지는 새 뷰에
// 상태를 묻기 전에 늘 SetUrl을 먼저 부르므로, 해제된 뷰의 주소를 새 뷰가 다시 써도 그 SetUrl이
// 항목을 덮는다.
class FakeWebImageLoader final : public WebImageLoader {
public:
    explicit FakeWebImageLoader(Allocator& allocator) noexcept : entries_(allocator) {
    }

    Result<void> SetUrl(const SharedPtr<RemoteImageView>& view, StringView url) noexcept override {
        if (!view) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Entry* entry = Find(view.Get());
        if (url.IsEmpty()) {
            ++releases;
            if (entry != nullptr) {
                *entry = Entry{view.Get(), {}, RemoteImageState::Empty, ErrorCode::None};
            }

            return Result<void>::Success();
        }

        ++requests;
        if (entry == nullptr) {
            if (auto added = entries_.TryPushBack(
                    Entry{view.Get(), {}, RemoteImageState::Empty, ErrorCode::None});
                !added) {
                return added;
            }

            entry = &entries_[entries_.Size() - 1];
        }

        entry->url = url;
        if (url == refuseUrl) {
            entry->state = RemoteImageState::Failed;
            entry->error = ErrorCode::Busy;
            return Result<void>::Failure(ErrorCode::Busy);
        }

        entry->state = url == instantUrl ? RemoteImageState::Ready : RemoteImageState::Loading;
        entry->error = ErrorCode::None;
        return Result<void>::Success();
    }

    RemoteImageState State(const RemoteImageView& view) const noexcept override {
        const Entry* entry = Find(&view);
        return entry != nullptr ? entry->state : RemoteImageState::Empty;
    }

    ErrorCode Error(const RemoteImageView& view) const noexcept override {
        const Entry* entry = Find(&view);
        return entry != nullptr ? entry->error : ErrorCode::None;
    }

    // url의 진행 중인 요청을 끝낸다(None이면 Ready, 아니면 Failed와 그 오류). 없으면 거짓이다.
    bool Complete(StringView url, ErrorCode error) noexcept {
        for (Entry& entry : entries_) {
            if (entry.state == RemoteImageState::Loading && entry.url == url) {
                entry.state =
                    error == ErrorCode::None ? RemoteImageState::Ready : RemoteImageState::Failed;
                entry.error = error;
                return true;
            }
        }

        return false;
    }

    usize Loading() const noexcept {
        usize loading = 0;
        for (const Entry& entry : entries_) {
            loading += entry.state == RemoteImageState::Loading;
        }

        return loading;
    }

    usize requests = 0;
    usize releases = 0;
    StringView instantUrl;
    StringView refuseUrl;

private:
    struct Entry {
        const RemoteImageView* view = nullptr;
        StringView url;
        RemoteImageState state = RemoteImageState::Empty;
        ErrorCode error = ErrorCode::None;
    };

    // view 항목의 위치다(없으면 IndexNone).
    usize IndexOf(const RemoteImageView* view) const noexcept {
        for (usize index = 0; index < entries_.Size(); ++index) {
            if (entries_[index].view == view) {
                return index;
            }
        }

        return IndexNone;
    }

    Entry* Find(const RemoteImageView* view) noexcept {
        const usize index = IndexOf(view);
        return index != IndexNone ? &entries_[index] : nullptr;
    }

    const Entry* Find(const RemoteImageView* view) const noexcept {
        const usize index = IndexOf(view);
        return index != IndexNone ? &entries_[index] : nullptr;
    }

    Array<Entry> entries_;
};

bool Expect(bool condition, StringView step) noexcept {
    if (!condition) {
        Log::Error(LogWebImagesState, "Web images state step failed: {Step}", step);
    }

    return condition;
}

bool HasCounts(const WebImagesPage& page, WebImageCounts expected) noexcept {
    const WebImageCounts counts = page.Counts();
    const bool same = counts.queued == expected.queued && counts.active == expected.active &&
                      counts.ready == expected.ready && counts.failed == expected.failed;
    if (!same) {
        Log::Error(LogWebImagesState,
                   "Web images counts were queued {Queued} active {Active} ready {Ready} failed "
                   "{Failed}",
                   counts.queued, counts.active, counts.ready, counts.failed);
    }

    return same;
}

bool HasControls(const WebImagesPage& page, WebImageControls expected) noexcept {
    const WebImageControls controls = page.Controls();
    return controls.load == expected.load && controls.stop == expected.stop &&
           controls.clear == expected.clear;
}

bool AllItems(const WebImagesPage& page, WebImageItemState state) noexcept {
    for (usize index = 0; index < SampleCount; ++index) {
        if (page.ItemState(index) != state) {
            return false;
        }
    }

    return true;
}

// 1–2항: 처음 버튼, Start·Pump의 동시 상한, 진행 중 Start 무시.
bool VerifyFirstBatch(WebImagesPage& page, FakeWebImageLoader& loader) noexcept {
    if (!Expect(HasCounts(page, {.queued = SampleCount}) && !page.IsRunning(), "initial counts") ||
        !Expect(HasControls(page, {.load = true, .stop = false, .clear = true}),
                "initial controls")) {
        return false;
    }

    page.Start();
    if (!Expect(page.IsRunning() && HasControls(page, {.load = false, .stop = true, .clear = true}),
                "start controls") ||
        !Expect(page.Pump(), "first pump keeps running") ||
        !Expect(HasCounts(page, {.queued = SampleCount - WebImagesMaxActive,
                                 .active = WebImagesMaxActive}),
                "first pump counts") ||
        !Expect(loader.requests == WebImagesMaxActive && loader.Loading() == WebImagesMaxActive,
                "first pump requests")) {
        return false;
    }

    for (usize index = 0; index < SampleCount; ++index) {
        const auto expected =
            index < WebImagesMaxActive ? WebImageItemState::Loading : WebImageItemState::Queued;
        if (!Expect(page.ItemState(index) == expected, "first pump tile states")) {
            return false;
        }
    }

    page.Start();
    return Expect(loader.requests == WebImagesMaxActive &&
                      HasCounts(page, {.queued = SampleCount - WebImagesMaxActive,
                                       .active = WebImagesMaxActive}),
                  "start while running is ignored");
}

// 3–4항: 완료·실패 반영과 남은 칸 요청, Stop의 요청 놓기.
bool VerifyCompleteAndStop(WebImagesPage& page, FakeWebImageLoader& loader) noexcept {
    if (!Expect(loader.Complete(Samples[0].url, ErrorCode::None) &&
                    loader.Complete(Samples[1].url, ErrorCode::NotFound),
                "complete the first requests")) {
        return false;
    }

    (void)page.Pump();
    if (!Expect(HasCounts(page, {.active = WebImagesMaxActive, .ready = 1, .failed = 1}),
                "completion counts") ||
        !Expect(page.ItemState(0) == WebImageItemState::Ready && page.Image(0) != nullptr,
                "ready tile") ||
        !Expect(page.ItemState(1) == WebImageItemState::Failed &&
                    page.ItemError(1) == ErrorCode::NotFound,
                "failed tile") ||
        !Expect(loader.requests == SampleCount, "remaining tiles requested")) {
        return false;
    }

    const usize releases = loader.releases;
    page.Stop();
    return Expect(loader.releases == releases + WebImagesMaxActive && loader.Loading() == 0,
                  "stop releases active requests") &&
           Expect(HasCounts(page, {.queued = SampleCount - 2, .ready = 1, .failed = 1}) &&
                      !page.IsRunning(),
                  "stop counts") &&
           Expect(page.Request(2) == nullptr && page.ItemState(2) == WebImageItemState::Queued,
                  "stopped tile queued") &&
           Expect(!page.Pump(), "pump after stop") &&
           Expect(HasControls(page, {.load = true, .stop = false, .clear = true}), "stop controls");
}

// 5항: 다시 Start — 받은 칸도 다시 요청, 즉시 완료·거절, 끝까지.
bool VerifyRestart(WebImagesPage& page, FakeWebImageLoader& loader) noexcept {
    loader.instantUrl = Samples[2].url;
    loader.refuseUrl = Samples[3].url;
    page.Start();
    if (!Expect(HasCounts(page, {.queued = SampleCount}) &&
                    AllItems(page, WebImageItemState::Queued),
                "restart queues every tile")) {
        return false;
    }

    // 한 Pump는 많아야 WebImagesMaxActive번 제출한다 — 0·1은 진행, 2는 즉시 완료, 3은 거절.
    (void)page.Pump();
    if (!Expect(page.ItemState(2) == WebImageItemState::Ready, "instant tile ready") ||
        !Expect(page.ItemState(3) == WebImageItemState::Failed &&
                    page.ItemError(3) == ErrorCode::Busy,
                "refused tile failed") ||
        !Expect(HasCounts(page, {.queued = 2, .active = 2, .ready = 1, .failed = 1}),
                "restart pump counts")) {
        return false;
    }

    (void)page.Pump();
    if (!Expect(HasCounts(page, {.active = WebImagesMaxActive, .ready = 1, .failed = 1}),
                "restart fills slots")) {
        return false;
    }

    const usize loading[] = {0, 1, 4, 5};
    for (const usize index : loading) {
        if (!Expect(loader.Complete(Samples[index].url, ErrorCode::None), "complete restart")) {
            return false;
        }
    }

    return Expect(!page.Pump() && !page.IsRunning(), "restart finishes") &&
           Expect(HasCounts(page, {.ready = SampleCount - 1, .failed = 1}), "restart counts") &&
           Expect(HasControls(page, {.load = true, .stop = false, .clear = true}),
                  "finished controls");
}

// 6항: 캐시 삭제 중 버튼·Start 무시, Reset, 삭제 끝.
bool VerifyCacheClear(WebImagesPage& page, FakeWebImageLoader& loader) noexcept {
    page.SetCacheStatus(true, "Clearing the image cache...");
    if (!Expect(HasControls(page, {}), "clearing disables controls")) {
        return false;
    }

    const usize requests = loader.requests;
    page.Start();
    if (!Expect(!page.IsRunning() && loader.requests == requests, "start while clearing")) {
        return false;
    }

    const usize releases = loader.releases;
    page.Reset();
    if (!Expect(loader.releases == releases + SampleCount, "reset releases every image") ||
        !Expect(HasCounts(page, {.queued = SampleCount}) &&
                    AllItems(page, WebImageItemState::Queued),
                "reset counts")) {
        return false;
    }

    for (usize index = 0; index < SampleCount; ++index) {
        if (!Expect(page.Image(index) == nullptr && page.Request(index) == nullptr,
                    "reset clears tiles")) {
            return false;
        }
    }

    page.SetCacheStatus(false, {});
    return Expect(HasControls(page, {.load = true, .stop = false, .clear = true}),
                  "cleared controls");
}

} // namespace

bool VerifyWebImagesState(GalleryContext& context) noexcept {
    FakeWebImageLoader loader(context.allocator);
    auto made = WebImagesPage::Create(context, Samples, &loader, {});
    if (!made) {
        Log::Error(LogWebImagesState, "The web images state page could not be made: {Error}",
                   ErrorCodeName(made.Error()));
        return false;
    }

    WebImagesPage& page = *made.Value();
    return VerifyFirstBatch(page, loader) && VerifyCompleteAndStop(page, loader) &&
           VerifyRestart(page, loader) && VerifyCacheClear(page, loader);
}

} // namespace rocks::ui::gallery
