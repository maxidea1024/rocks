#pragma once

#include "WebImageLoader.h"

namespace rocks::ui {

class RemoteImagePresenter;

} // namespace rocks::ui

namespace rocks::ui::gallery {

// 공유 RemoteImagePresenter로 요청하는 WebImageLoader다(Docs/Design/UiToolkit 16.12절). 상태는 뷰가
// 보이는 그대로다. presenter는 이 객체보다 오래 살아야 한다.
//
// 사용 예:
//   PresenterWebImageLoader loader(presenter);
//   (void)loader.SetUrl(view, "https://example.com/a.png");
class PresenterWebImageLoader final : public WebImageLoader {
public:
    explicit PresenterWebImageLoader(RemoteImagePresenter& presenter) noexcept;

    Result<void> SetUrl(const SharedPtr<RemoteImageView>& view, StringView url) noexcept override;
    image::RemoteImageState State(const RemoteImageView& view) const noexcept override;
    ErrorCode Error(const RemoteImageView& view) const noexcept override;

private:
    RemoteImagePresenter& presenter_;
};

} // namespace rocks::ui::gallery
