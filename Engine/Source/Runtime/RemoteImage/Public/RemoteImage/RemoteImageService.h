#pragma once

#include <Core/Delegate.h>
#include <RemoteImage/RemoteImageHandle.h>
#include <RemoteImage/RemoteImageOptions.h>

namespace rocks::image {

namespace detail {

struct RemoteImageServiceState;

} // namespace detail

// 익명 HTTP GET과 PNG/JPEG 디코딩을 수행한다. 서로 다른 사용자 세션은 별도 서비스를
// 사용한다. 매 프레임 Pump로 완료를 전달한다. 다운로드와 압축 해제는 작업 스레드에서 한다.
// allocator는 스레드 간 사용 가능해야 하며 마지막 결과 핸들까지 살아 있어야 한다.
//
// 사용 예(소유 스레드):
//   RemoteImageService images(allocator);
//   (void)images.Initialize({.cacheDirectory = "Saved/Cache/Images"},
//                           Delegate<void()>::CreateLambda([&]() noexcept { WakeOwner(); }));
//   auto handle = images.Request("https://example.com/a.png");
//   // 프레임마다(또는 깨어날 때): images.Pump(); if (handle.Value().State() == Ready) { ... }
class ROCKS_REMOTEIMAGE_API RemoteImageService {
public:
    explicit RemoteImageService(Allocator& allocator) noexcept;
    ~RemoteImageService() noexcept;

    RemoteImageService(const RemoteImageService&) = delete;
    RemoteImageService& operator=(const RemoteImageService&) = delete;

    // 작업 스레드와 HTTP 캐시를 시작한다. onProgress는 Pump할 일이 생기면(전송·캐시 작업·디코드 끝)
    // 작업 스레드에서 부른다 — 소유 스레드를 깨우는 데만 쓰고 이 서비스를 부르지 않는다(시간 제한은
    // Pump가 시각으로 판정하므로 알림 없이도 주기적으로 Pump한다). 오류: 두 번째 호출은
    // AlreadyExists, 0 한도·maxTransfers > maxEntries는 InvalidArgument, 스레드·캐시 시작 실패는 그
    // 오류, 할당 실패는 OutOfMemory다.
    Result<void> Initialize(RemoteImageOptions options = {},
                            Delegate<void()> onProgress = {}) noexcept;
    // url의 이미지를 요청한다. 같은 URL이 진행 중이거나 신선한 결과가 있으면 그 핸들을 공유한다.
    // 오류: Initialize 전 NotReady, 캐시 삭제 중 Busy, 모든 칸이 진행 중이라 바꿀 칸이 없으면
    // CapacityExceeded, http·https가 아니거나 잘못된 URL은 InvalidArgument, 전송 거절은 그 오류,
    // 할당 실패는 OutOfMemory다.
    Result<RemoteImageHandle> Request(StringView url) noexcept;
    // 소유 스레드에서 삭제를 시작한다. 이미 받은 Ready 핸들의 픽셀은 유효하다.
    // 진행 중인 핸들은 Cancelled로 끝나며, 삭제 중 Request와 중복 시작은 Busy다.
    Result<void> BeginClearCache() noexcept;
    // 시작 전에는 NotReady다. Pump가 이전 디코딩과 HTTP 캐시 삭제를 마치면
    // true 또는 삭제 오류를 반환하며, 다음 삭제까지 그 결과를 유지한다.
    Result<bool> PollClearCache() const noexcept;
    // 취소된 요청까지 계속 수거해야 하면 true다. 캐시된 Ready 핸들만 남으면 false다.
    bool Pump() noexcept;
    // 진행 중인 핸들을 Cancelled로 끝내고 작업 스레드를 회수한다. Ready 핸들의 픽셀은 유효하다.
    void Shutdown() noexcept;

private:
    Allocator& allocator_;
    SharedPtr<detail::RemoteImageServiceState> state_;
};

} // namespace rocks::image
