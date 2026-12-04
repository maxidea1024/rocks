#pragma once

#include <UiCore/FrameTime.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiRemoteImage/RemoteImageView.h>

namespace rocks::ui {

// 바이트 단위는 업로드 대상의 RGBA8 픽셀 크기다. 장치의 정렬·드라이버 메모리는 별도다.
// 한 이미지가 프레임 예산보다 크거나 사용 중인 텍스처로 전체 예산을 넘으면 CapacityExceeded다.
struct RemoteImageUploadLimits {
    uint32 maxUploadsPerPump = 2;
    uint64 maxBytesPerPump = 32ull * 1024 * 1024;
    uint64 maxResidentBytes = 128ull * 1024 * 1024;
};

// 동일한 렌더러를 쓰는 여러 창과 게임 HUD가 하나를 공유한다. CPU 캐시 정책에 따라
// 같은 결과 핸들을 받은 뷰는 GPU 텍스처도 공유한다. 마지막 표시자가 사라지면 해제한다.
// 초기화한 service와 renderer는 presenter보다 오래 살아야 한다. 모든 API는 UI 스레드용이다.
class ROCKS_UIREMOTEIMAGE_API RemoteImagePresenter {
public:
    // 안내 지연은 실제 단조 시계로 잰다. 주입한 시계는 초 단위로 줄지 않아야 한다.
    RemoteImagePresenter(Allocator& allocator, image::RemoteImageService& service,
                         UiRenderer& renderer, RemoteImageUploadLimits limits = {},
                         ClockFunction clock = {}) noexcept;
    ~RemoteImagePresenter() noexcept;

    RemoteImagePresenter(const RemoteImagePresenter&) = delete;
    RemoteImagePresenter& operator=(const RemoteImagePresenter&) = delete;

    // 새 요청이 기존 요청을 교체한다. 빈 URL은 표시와 관찰을 즉시 해제한다.
    Result<void> SetUrl(const SharedPtr<RemoteImageView>& view, StringView url) noexcept;

    // 서비스가 삭제를 수락하면 이 presenter의 뷰와 교체 대기 중인 이전 텍스처를 비운다.
    // 삭제 중에는 Pump를 계속 호출한다. 삭제 완료만으로 URL을 다시 요청하지 않는다.
    Result<void> BeginClearCache() noexcept;
    Result<bool> PollClearCache() const noexcept;

    // 호스트 당 프레임에 한 번 호출한다. 네트워크·디코드·GPU 작업의 완료를 기다리지 않는다.
    // 반환값이 true이면 호스트가 유휴 상태여도 다음 갱신을 예약한다.
    bool Pump() noexcept;

private:
    friend class RemoteImageView;
    double Now() const noexcept;
    Result<SharedPtr<detail::RemoteTexture>>
    FindOrCreate(const image::RemoteImageHandle& source) noexcept;
    bool Advance(detail::RemoteTexture& texture, uint32& uploadsLeft, uint64& bytesLeft) noexcept;
    void ResetViews(ErrorCode error) noexcept;

    Allocator& allocator_;
    image::RemoteImageService& service_;
    UiRenderer& renderer_;
    RemoteImageUploadLimits limits_;
    ClockFunction clock_;
    uint64 residentBytes_ = 0;
    Array<WeakPtr<detail::RemoteTexture>> textures_;
    Array<WeakPtr<detail::RemoteTexture>> pending_;
};

} // namespace rocks::ui
