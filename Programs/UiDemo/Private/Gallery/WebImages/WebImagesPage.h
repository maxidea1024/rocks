#pragma once

#include "../GalleryParts.h"
#include "WebImageCatalog.h"
#include "WebImageItem.h"

namespace rocks::ui {

class RemoteImageView;
}

namespace rocks::ui::gallery {

class WebImageLoader;
class WebImageRows;

// 동시에 내려받는 이미지 수 상한이다(화면 안 칸 먼저 — RemoteImage.ko.md "UiDemo 일괄 로드").
inline constexpr usize WebImagesMaxActive = 4;

// 일괄 로드 진행 수다(대기·진행·완료·실패 — 합이 칸 수다).
struct WebImageCounts {
    usize queued = 0;
    usize active = 0;
    usize ready = 0;
    usize failed = 0;
};

// 도구 막대 버튼이 켜졌는지다(self-test 접근자).
struct WebImageControls {
    bool load = false;
    bool stop = false;
    bool clear = false;
};

// Web Images 탭이다(Docs/Design/Networking/RemoteImage.ko.md "UiDemo 단일·일괄 로드와 캐시 삭제" —
// Docs/Design/UiToolkit 16장). 견본 URL 격자와 Load All·Stop·Clear Cache 버튼이고, 일괄 로드는 화면
// 안 칸부터 WebImagesMaxActive개씩 내려받는다(화면 밖 느린 요청이 슬롯을 막으면 내려놓고 다시
// 대기시킨다). 페이지를 만드는 것만으로는 요청하지 않는다. 요청과 상태는 loader로 한다(16.12절
// 이미지 경계 — null이면 버튼이 꺼진 빈 탭). catalog·context·loader는 페이지보다 오래 살아야 한다.
//
// 사용 예:
//   PresenterWebImageLoader loader(presenter);
//   auto page = WebImagesPage::Create(context, catalog, &loader, onClearCache);
//   page.Value()->Start();
//   // 프레임마다 presenter.Pump() 뒤:
//   const bool more = page.Value()->Pump();
class WebImagesPage {
public:
    static Result<SharedPtr<WebImagesPage>> Create(GalleryContext& context,
                                                   Span<const WebImageSample> catalog,
                                                   WebImageLoader* loader,
                                                   Delegate<void()> onClearCache) noexcept;

    WebImagesPage(GalleryContext& context, WebImageLoader* loader) noexcept;
    SharedPtr<Element> Root() const noexcept;
    // 일괄 로드를 시작한다(모든 칸을 대기로 — 진행 중·캐시 삭제 중·loader 없음이면 아무것도 하지
    // 않는다).
    void Start() noexcept;
    // 진행 중인 요청을 내려놓고 멈춘다(받은 이미지는 남긴다).
    void Stop() noexcept;
    // 공유 presenter의 Pump 뒤 한 번 호출한다(loader가 상태를 바꾼 뒤). 계속 실행할 작업이 있으면
    // true다.
    bool Pump() noexcept;
    // 모든 칸을 비우고 대기로 되돌린다(캐시 삭제 뒤).
    void Reset() noexcept;
    // 캐시 삭제 중인지와 알림 글자다(삭제 중이면 진행을 멈추고 버튼을 끈다).
    void SetCacheStatus(bool clearing, StringView message) noexcept;
    WebImageCounts Counts() const noexcept;
    WebImageControls Controls() const noexcept;
    bool IsRunning() const noexcept;
    // index 칸이 보이는 이미지와 진행 중인 요청이다(없으면 null — 시험 접근자).
    const RemoteImageView* Image(usize index) const noexcept;
    const RemoteImageView* Request(usize index) const noexcept;
    // index 칸의 진행 상태와 실패 원인이다(범위 밖이면 Queued·None — 시험 접근자).
    WebImageItemState ItemState(usize index) const noexcept;
    ErrorCode ItemError(usize index) const noexcept;

private:
    Result<void> Initialize(const WeakPtr<WebImagesPage>& self, Span<const WebImageSample> catalog,
                            Delegate<void()> onClearCache) noexcept;
    void UpdateControls() noexcept;
    void Submit(usize index) noexcept;
    void Finish(usize index, ErrorCode error) noexcept;
    usize NextQueued() const noexcept;
    void Suspend(usize slot) noexcept;
    ErrorCode CompletionError(const RemoteImageView& view) const noexcept;
    bool IsState(const SharedPtr<RemoteImageView>& view,
                 image::RemoteImageState state) const noexcept;

    static constexpr usize MaxActive = WebImagesMaxActive;
    GalleryContext& context_;
    WebImageLoader* loader_ = nullptr;
    SharedPtr<WebImageRows> rows_;
    SharedPtr<Element> root_;
    SharedPtr<Button> load_;
    SharedPtr<Button> stop_;
    SharedPtr<Button> clear_;
    SharedPtr<TextLabel> progress_;
    SharedPtr<TextLabel> cacheStatus_;
    WebImageCounts counts_;
    usize active_[MaxActive]{};
    bool running_ = false;
    bool clearing_ = false;
};

} // namespace rocks::ui::gallery
