#pragma once

#include <Core/Text/StringView.h>
#include <RemoteImage/RemoteImageHandle.h>

namespace rocks::ui {

class RemoteImageView;

} // namespace rocks::ui

namespace rocks::ui::gallery {

// Web Images 탭이 이미지를 요청하고 상태를 읽는 경계다(Docs/Design/UiToolkit 16.12절). 갤러리는
// PresenterWebImageLoader(공유 RemoteImagePresenter)를, self-test는 네트워크 없는 가짜를 넘긴다.
// 모든 함수는 UI 스레드에서 부르고, loader는 그것을 쓰는 페이지보다 오래 살아야 한다.
//
// 사용 예:
//   PresenterWebImageLoader loader(presenter);
//   auto page = WebImagesPage::Create(context, catalog, &loader, onClearCache);
class WebImageLoader {
public:
    virtual ~WebImageLoader() noexcept = default;

    // view에 url을 요청한다(빈 url은 요청·표시를 놓는다). 오류는 RemoteImagePresenter::SetUrl과
    // 같다 — 그때 view는 Failed와 그 오류다.
    virtual Result<void> SetUrl(const SharedPtr<RemoteImageView>& view,
                                StringView url) noexcept = 0;
    // view의 지금 상태와 Failed 원인이다(요청한 적 없으면 Empty·None).
    virtual image::RemoteImageState State(const RemoteImageView& view) const noexcept = 0;
    virtual ErrorCode Error(const RemoteImageView& view) const noexcept = 0;
};

} // namespace rocks::ui::gallery
