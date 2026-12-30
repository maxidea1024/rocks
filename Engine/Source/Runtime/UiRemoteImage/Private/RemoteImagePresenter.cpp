#include "RemoteTexture.h"

#include <Platform/Clock.h>

namespace rocks::ui {

namespace {

// 단조 시계(나노초)를 초로 바꾼다.
constexpr double NanosecondsPerSecond = 1.0e9;

} // namespace

RemoteImagePresenter::RemoteImagePresenter(Allocator& allocator, image::RemoteImageService& service,
                                           UiRenderer& renderer, RemoteImageUploadLimits limits,
                                           ClockFunction clock) noexcept
    : allocator_(allocator), service_(service), renderer_(renderer), limits_(limits),
      clock_(Move(clock)), textures_(allocator), pending_(allocator) {
}

RemoteImagePresenter::~RemoteImagePresenter() noexcept {
    ResetViews(ErrorCode::None);
}

double RemoteImagePresenter::Now() const noexcept {
    return clock_.IsBound()
               ? clock_.Execute()
               : static_cast<double>(platform::MonotonicNanoseconds()) / NanosecondsPerSecond;
}

void RemoteImagePresenter::ResetViews(ErrorCode error) noexcept {
    for (const auto& weak : textures_) {
        if (const auto texture = weak.Lock()) {
            for (const auto& observer : texture->views) {
                // 요청 중이든 표시 중이든 이 presenter의 텍스처를 쥔 뷰는 비운다(텍스처가
                // presenter를 가리키므로 presenter보다 오래 남지 않게 — RemoteImageView 수명 계약).
                if (const auto view = observer.Lock();
                    view && (view->request_ == texture || view->displayed_ == texture)) {
                    view->SetPresentation(error == ErrorCode::None
                                              ? image::RemoteImageState::Empty
                                              : image::RemoteImageState::Failed,
                                          {}, {}, error);
                }
            }
        }
    }

    textures_.Clear();
    pending_.Clear();
}

Result<SharedPtr<detail::RemoteTexture>>
RemoteImagePresenter::FindOrCreate(const image::RemoteImageHandle& source) noexcept {
    for (usize i = 0; i < textures_.Size();) {
        auto texture = textures_[i].Lock();
        if (!texture) {
            (void)textures_.TryRemoveAtSwap(i);
            continue;
        }

        if (texture->error == ErrorCode::None && texture->identity.Matches(source)) {
            return Result<SharedPtr<detail::RemoteTexture>>::Success(Move(texture));
        }

        ++i;
    }

    auto made = SharedPtr<detail::RemoteTexture>::TryMake(allocator_, allocator_, *this, renderer_,
                                                          residentBytes_, source);
    if (!made) {
        return made;
    }

    if (auto saved = made.Value()->url.TryAssign(source.Url()); !saved) {
        return Result<SharedPtr<detail::RemoteTexture>>::Failure(saved.Error());
    }

    const WeakPtr<detail::RemoteTexture> weak(made.Value());
    if (auto stored = textures_.TryPushBack(weak); !stored) {
        return Result<SharedPtr<detail::RemoteTexture>>::Failure(stored.Error());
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
        return Result<SharedPtr<detail::RemoteTexture>>::Failure(queued.Error());
    }

    return made;
}

Result<void> RemoteImagePresenter::SetUrl(const SharedPtr<RemoteImageView>& view,
                                          StringView url) noexcept {
    if (!view) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (url.IsEmpty()) {
        view->SetPresentation(image::RemoteImageState::Empty, {}, {});
        return Result<void>::Success();
    }

    auto fail = [&](ErrorCode error) noexcept {
        view->SetPresentation(image::RemoteImageState::Failed, {}, {}, error);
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
    if (view->request_ != found.Value()) {
        for (usize i = 0; i < texture.views.Size();) {
            auto previous = texture.views[i].Lock();
            if (!previous || previous->request_ != found.Value()) {
                (void)texture.views.TryRemoveAtSwap(i);
            } else {
                ++i;
            }
        }

        if (auto stored = texture.views.TryPushBack(WeakPtr<RemoteImageView>(view)); !stored) {
            return fail(stored.Error());
        }
    }

    if (texture.uploaded) {
        view->SetPresentation(image::RemoteImageState::Ready, found.Value(), found.Value());
    } else {
        const auto& shown = view->displayed_;
        const bool retain =
            shown && &shown->presenter == this && shown->url.View() == texture.url.View();
        view->SetPresentation(image::RemoteImageState::Loading, found.Value(),
                              retain ? shown : SharedPtr<detail::RemoteTexture>{});
    }

    return Result<void>::Success();
}

Result<void> RemoteImagePresenter::BeginClearCache() noexcept {
    auto started = service_.BeginClearCache();
    if (started) {
        ResetViews(ErrorCode::None);
    }

    return started;
}

Result<bool> RemoteImagePresenter::PollClearCache() const noexcept {
    return service_.PollClearCache();
}

bool RemoteImagePresenter::Advance(detail::RemoteTexture& texture, uint32& uploadsLeft,
                                   uint64& bytesLeft) noexcept {
    if (texture.texture.IsNull()) {
        switch (texture.source.State()) {
        case image::RemoteImageState::Loading:
            return false;
        case image::RemoteImageState::Ready:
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
            bytes > limits_.maxResidentBytes) {
            texture.error = ErrorCode::CapacityExceeded;
            return true;
        }

        if (!uploadsLeft || bytes > bytesLeft) {
            return false;
        }

        if (bytes > limits_.maxResidentBytes - residentBytes_) {
            // 교체를 기다리는 뷰가 보유한 이전 표시만 해제한다. 다른 뷰의 자원은 유지한다.
            for (const auto& observer : texture.views) {
                if (const auto view = observer.Lock(); view && view->request_.Get() == &texture) {
                    view->SetPresentation(image::RemoteImageState::Loading, view->request_, {});
                    if (bytes <= limits_.maxResidentBytes - residentBytes_) {
                        break;
                    }
                }
            }

            if (bytes > limits_.maxResidentBytes - residentBytes_) {
                texture.error = ErrorCode::CapacityExceeded;
                return true;
            }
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
                if (const auto view = observer.Lock(); view && view->request_ == texture) {
                    if (texture->uploaded) {
                        view->SetPresentation(image::RemoteImageState::Ready, texture, texture);
                    } else {
                        view->SetPresentation(image::RemoteImageState::Failed, texture, {},
                                              texture->error);
                    }
                }
            }
        }
    }

    (void)pending_.TryResize(retained);
    // 마지막 다운로드 뒤에도 페이드가 끝날 때까지 프레임을 예약한다. 약한 참조만
    // 순회하므로 화면에서 없어진 뷰나 취소한 요청의 애니메이션은 붙잡지 않는다.
    const double now = Now();
    bool animating = false;
    for (usize index = 0; index < textures_.Size();) {
        const auto texture = textures_[index].Lock();
        if (!texture) {
            (void)textures_.TryRemoveAtSwap(index);
            continue;
        }

        for (const auto& observer : texture->views) {
            if (const auto view = observer.Lock(); view && view->request_ == texture) {
                animating |= view->AdvancePresentation(now);
            }
        }

        ++index;
    }

    return servicePending || !pending_.IsEmpty() || animating;
}

} // namespace rocks::ui
