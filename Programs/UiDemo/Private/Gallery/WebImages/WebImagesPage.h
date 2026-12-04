#pragma once

#include "../GalleryParts.h"
#include "WebImageCatalog.h"

namespace rocks::ui {

class RemoteImageView;
}

namespace rocks::ui::gallery {

class WebImageRows;

struct WebImageCounts {
    usize queued = 0;
    usize active = 0;
    usize ready = 0;
    usize failed = 0;
};

// 페이지를 만드는 것만으로는 요청하지 않는다. catalog와 context는 페이지보다 오래 살아야 한다.
class WebImagesPage {
public:
    static Result<SharedPtr<WebImagesPage>> Create(GalleryContext& context,
                                                   Span<const WebImageSample> catalog,
                                                   Delegate<void()> onClearCache) noexcept;

    explicit WebImagesPage(GalleryContext& context) noexcept;
    SharedPtr<Element> Root() const noexcept;
    void Start() noexcept;
    void Stop() noexcept;
    // 공유 presenter의 Pump 뒤 한 번 호출한다. 계속 실행할 작업이 있으면 true다.
    bool Pump() noexcept;
    void Reset() noexcept;
    void SetCacheStatus(bool clearing, StringView message) noexcept;
    WebImageCounts Counts() const noexcept;
    bool IsRunning() const noexcept;
    const RemoteImageView* Image(usize index) const noexcept;

private:
    Result<void> Initialize(const WeakPtr<WebImagesPage>& self, Span<const WebImageSample> catalog,
                            Delegate<void()> onClearCache) noexcept;
    void UpdateControls() noexcept;
    void Submit(usize index) noexcept;
    void Finish(usize index, ErrorCode error) noexcept;
    usize NextQueued() const noexcept;
    void Suspend(usize slot) noexcept;

    static constexpr usize MaxActive = 4;
    GalleryContext& context_;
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
