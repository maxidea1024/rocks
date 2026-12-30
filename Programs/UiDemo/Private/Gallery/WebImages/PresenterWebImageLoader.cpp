#include "PresenterWebImageLoader.h"

#include <UiRemoteImage/RemoteImagePresenter.h>

namespace rocks::ui::gallery {

PresenterWebImageLoader::PresenterWebImageLoader(RemoteImagePresenter& presenter) noexcept
    : presenter_(presenter) {
}

Result<void> PresenterWebImageLoader::SetUrl(const SharedPtr<RemoteImageView>& view,
                                             StringView url) noexcept {
    return presenter_.SetUrl(view, url);
}

image::RemoteImageState PresenterWebImageLoader::State(const RemoteImageView& view) const noexcept {
    return view.State();
}

ErrorCode PresenterWebImageLoader::Error(const RemoteImageView& view) const noexcept {
    return view.Error();
}

} // namespace rocks::ui::gallery
