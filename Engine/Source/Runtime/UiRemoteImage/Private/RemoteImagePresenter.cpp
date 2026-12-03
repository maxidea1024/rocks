#include "RemoteTexture.h"

namespace rocks::ui {

using detail::RemoteTexture;
using image::RemoteImageHandle;
using image::RemoteImageState;

RemoteImagePresenter::RemoteImagePresenter(Allocator& allocator, image::RemoteImageService& service,
                                           UiRenderer& renderer,
                                           RemoteImageUploadLimits limits) noexcept
    : allocator_(allocator), service_(service), renderer_(renderer), limits_(limits),
      textures_(allocator), pending_(allocator) {
}

RemoteImagePresenter::~RemoteImagePresenter() noexcept {
    ResetViews(ErrorCode::None);
}

void RemoteImagePresenter::ResetViews(ErrorCode error) noexcept {
    for (const auto& weak : textures_) {
        if (const auto texture = weak.Lock()) {
            for (const auto& observer : texture->views) {
                if (const auto view = observer.Lock(); view && view->texture_ == texture) {
                    view->texture_.Reset();
                    view->SetState(error == ErrorCode::None ? RemoteImageState::Empty
                                                            : RemoteImageState::Failed,
                                   error);
                }
            }
        }
    }
    textures_.Clear();
    pending_.Clear();
}

Result<SharedPtr<RemoteTexture>>
RemoteImagePresenter::FindOrCreate(const RemoteImageHandle& source) noexcept {
    for (usize i = 0; i < textures_.Size();) {
        auto texture = textures_[i].Lock();
        if (!texture) {
            (void)textures_.TryRemoveAtSwap(i);
            continue;
        }
        if (texture->error == ErrorCode::None && texture->identity.Matches(source)) {
            return Result<SharedPtr<RemoteTexture>>::Success(Move(texture));
        }
        ++i;
    }

    auto made = SharedPtr<RemoteTexture>::TryMake(allocator_, allocator_, renderer_, residentBytes_,
                                                  source);
    if (!made) {
        return made;
    }

    const WeakPtr<RemoteTexture> weak(made.Value());
    if (auto stored = textures_.TryPushBack(weak); !stored) {
        return Result<SharedPtr<RemoteTexture>>::Failure(stored.Error());
    }
    // Pump 사이에 같은 뷰를 여러 번 교체해도 이미 해제된 작업이 누적되지 않는다.
    usize retained = 0;
    for (usize i = 0; i < pending_.Size(); ++i) {
        if (!pending_[i].IsExpired()) {
            if (retained != i) {
                pending_[retained] = Move(pending_[i]);
            }
            ++retained;
        }
    }
    (void)pending_.TryResize(retained);
    if (auto queued = pending_.TryPushBack(weak); !queued) {
        (void)textures_.TryPopBack();
        return Result<SharedPtr<RemoteTexture>>::Failure(queued.Error());
    }

    return made;
}

Result<void> RemoteImagePresenter::SetUrl(const SharedPtr<RemoteImageView>& view,
                                          StringView url) noexcept {
    if (!view) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (url.IsEmpty()) {
        view->texture_.Reset();
        view->SetState(RemoteImageState::Empty);
        return Result<void>::Success();
    }

    auto fail = [&](ErrorCode error) noexcept {
        view->texture_.Reset();
        view->SetState(RemoteImageState::Failed, error);
        return Result<void>::Failure(error);
    };

    if (renderer_.IsDeviceLost()) {
        return fail(ErrorCode::Destroyed);
    }
    auto source = service_.Request(url);
    if (!source) {
        return fail(source.Error());
    }

    auto found = FindOrCreate(source.Value());
    if (!found) {
        return fail(found.Error());
    }

    auto& texture = *found.Value();
    if (view->texture_ != found.Value()) {
        for (usize i = 0; i < texture.views.Size();) {
            auto previous = texture.views[i].Lock();
            if (!previous || previous->texture_ != found.Value()) {
                (void)texture.views.TryRemoveAtSwap(i);
            } else {
                ++i;
            }
        }

        if (auto stored = texture.views.TryPushBack(WeakPtr<RemoteImageView>(view)); !stored) {
            return fail(stored.Error());
        }
        view->texture_ = found.Value();
    }

    if (texture.error != ErrorCode::None) {
        view->SetState(RemoteImageState::Failed, texture.error);
    } else {
        view->SetState(texture.uploaded ? RemoteImageState::Ready : RemoteImageState::Loading);
    }
    return Result<void>::Success();
}

bool RemoteImagePresenter::Advance(RemoteTexture& texture, uint32& uploadsLeft,
                                   uint64& bytesLeft) noexcept {
    if (texture.texture.IsNull()) {
        switch (texture.source.State()) {
        case RemoteImageState::Loading:
            return false;
        case RemoteImageState::Ready:
            break;
        default:
            texture.error = texture.source.Error();
            if (texture.error == ErrorCode::None) {
                texture.error = ErrorCode::Cancelled;
            }
            return true;
        }
        const auto pixels = texture.source.Pixels();
        const uint64 bytes = pixels.Size();
        if (!limits_.maxUploadsPerPump || bytes > limits_.maxBytesPerPump ||
            bytes > limits_.maxResidentBytes - residentBytes_) {
            texture.error = ErrorCode::CapacityExceeded;
            return true;
        }
        if (!uploadsLeft || bytes > bytesLeft) {
            return false;
        }

        --uploadsLeft;
        bytesLeft -= bytes;
        UiTextureDesc desc;
        desc.width = texture.source.Width();
        desc.height = texture.source.Height();
        desc.trackInitialUpload = true;
        auto uploaded = renderer_.CreateTexture(desc, pixels);
        if (!uploaded) {
            texture.error = uploaded.Error();
            return true;
        }
        texture.texture = uploaded.Value();
        texture.width = desc.width;
        texture.height = desc.height;
        // CreateTexture는 초기 픽셀을 자체 업로드 저장소에 복사했다.
        texture.source = {};
        texture.pixelBytes = bytes;
        residentBytes_ += bytes;
    }

    auto ready = renderer_.IsInitialUploadComplete(texture.texture);
    if (!ready) {
        texture.error = ready.Error();
        texture.Release();
        return true;
    }

    texture.uploaded = ready.Value();
    return texture.uploaded;
}

bool RemoteImagePresenter::Pump() noexcept {
    if ((residentBytes_ || !pending_.IsEmpty()) && renderer_.IsDeviceLost()) {
        ResetViews(ErrorCode::Destroyed);
    }
    const bool servicePending = service_.Pump();
    uint32 uploadsLeft = limits_.maxUploadsPerPump;
    uint64 bytesLeft = limits_.maxBytesPerPump;
    usize retained = 0;
    for (usize i = 0; i < pending_.Size(); ++i) {
        const auto texture = pending_[i].Lock();
        if (texture && !Advance(*texture, uploadsLeft, bytesLeft)) {
            // 같은 프레임에 디코드가 끝난 항목은 요청 순서대로 업로드할 기회를 얻는다.
            if (retained != i) {
                pending_[retained] = Move(pending_[i]);
            }
            ++retained;
            continue;
        }
        if (texture) {
            texture->source = {};
            for (const auto& observer : texture->views) {
                if (const auto view = observer.Lock(); view && view->texture_ == texture) {
                    view->SetState(texture->uploaded ? RemoteImageState::Ready
                                                     : RemoteImageState::Failed,
                                   texture->error);
                }
            }
        }
    }
    (void)pending_.TryResize(retained);
    return servicePending || !pending_.IsEmpty();
}

} // namespace rocks::ui
