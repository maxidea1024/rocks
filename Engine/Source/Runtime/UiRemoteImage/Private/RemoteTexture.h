#pragma once

#include <Core/Text/String.h>
#include <UiRemoteImage/RemoteImagePresenter.h>

namespace rocks::ui::detail {

// 같은 결과를 보고 있는 뷰만 이 객체를 소유한다. presenter는 약한 참조를 유지한다.
struct RemoteTexture {
    RemoteTexture(Allocator& allocator, RemoteImagePresenter& owner, UiRenderer& renderer,
                  uint64& residentBytes, const image::RemoteImageHandle& handle) noexcept
        : presenter(owner), renderer(renderer), resident(residentBytes), url(allocator),
          identity(handle.Identity()), source(handle), views(allocator) {
    }

    ~RemoteTexture() noexcept {
        Release();
    }

    void Release() noexcept {
        if (!texture.IsNull()) {
            renderer.ReleaseTexture(texture);
            resident -= pixelBytes;
            texture = {};
        }
    }

    RemoteImagePresenter& presenter;
    UiRenderer& renderer;
    uint64& resident;
    String url;
    uint64 pixelBytes = 0;
    image::RemoteImageIdentity identity;
    image::RemoteImageHandle source;
    uint32 width = 0;
    uint32 height = 0;
    Array<WeakPtr<RemoteImageView>> views;
    UiTextureId texture{};
    bool uploaded = false;
    ErrorCode error = ErrorCode::None;
};

} // namespace rocks::ui::detail
