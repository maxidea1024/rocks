#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>

namespace rocks::image {

namespace detail {

struct RemoteImageEntry;

} // namespace detail

class RemoteImageHandle;

// 원격 이미지 하나의 진행 상태다(Request 직후 Loading, 디코드 끝 Ready, 실패·취소 Failed — 빈
// 핸들은 Empty).
enum class RemoteImageState : uint8 {
    Empty,
    Loading,
    Ready,
    Failed
};

// 응답 세대를 비교하는 약한 식별자다. 원본 픽셀을 보존하지 않으며, 항목이 소멸하면
// 이후 같은 URL이나 같은 메모리 주소를 쓰는 다른 응답과도 일치하지 않는다.
//
// 사용 예:
//   const RemoteImageIdentity shown = handle.Identity();
//   if (!shown.Matches(service.Request(url).Value())) { /* 새 응답 — 다시 올린다 */ }
class RemoteImageIdentity {
public:
    bool Matches(const RemoteImageHandle& handle) const noexcept;

private:
    explicit RemoteImageIdentity(const SharedPtr<detail::RemoteImageEntry>& entry) noexcept
        : entry_(entry) {
    }

    WeakPtr<detail::RemoteImageEntry> entry_;
    friend class RemoteImageHandle;
};

// 같은 서비스에서 발급된 핸들은 요청과 디코딩 결과를 공유한다. 핸들을 기본값으로
// 바꾸면 해당 관찰자가 해제된다(마지막 관찰자가 사라지면 서비스가 진행 중인 요청을 취소한다).
// 완성된 픽셀 뷰는 핸들이 결과를 보유하는 동안 유효하다. 핸들과 서비스는 한 소유 스레드에서
// 사용한다. 픽셀 배열은 상단 행부터 straight RGBA8이다.
class ROCKS_REMOTEIMAGE_API RemoteImageHandle {
public:
    RemoteImageHandle() noexcept = default;

    RemoteImageState State() const noexcept;
    // Failed의 원인이다(NotFound: HTTP 404, IoError: 그 밖의 HTTP 오류·전송 실패, Cancelled,
    // CorruptData·Unsupported·CapacityExceeded: 디코드). 그 밖의 상태는 None이다.
    ErrorCode Error() const noexcept;
    // 전송에 쓰는 인코딩된 URL이다. 빈 핸들은 빈 뷰를 반환한다. 수명은 핸들과 같다.
    StringView Url() const noexcept;
    // Ready일 때의 픽셀 크기와 RGBA8 바이트다(그 밖에는 0·빈 span).
    uint32 Width() const noexcept;
    uint32 Height() const noexcept;
    Span<const uint8> Pixels() const noexcept;

    RemoteImageIdentity Identity() const noexcept {
        return RemoteImageIdentity(entry_);
    }

    friend bool operator==(const RemoteImageHandle&, const RemoteImageHandle&) noexcept = default;

private:
    explicit RemoteImageHandle(SharedPtr<detail::RemoteImageEntry> entry) noexcept
        : entry_(Move(entry)) {
    }

    SharedPtr<detail::RemoteImageEntry> entry_;
    friend class RemoteImageIdentity;
    friend class RemoteImageService;
};

inline bool RemoteImageIdentity::Matches(const RemoteImageHandle& handle) const noexcept {
    return handle.entry_ && entry_.Lock() == handle.entry_;
}

} // namespace rocks::image
