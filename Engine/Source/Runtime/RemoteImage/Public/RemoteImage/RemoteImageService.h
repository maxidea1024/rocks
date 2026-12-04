#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>

namespace rocks::image {

namespace detail {

struct RemoteImageEntry;
struct RemoteImageServiceState;

} // namespace detail

class RemoteImageHandle;

// 응답 세대를 비교하는 약한 식별자다. 원본 픽셀을 보존하지 않으며, 항목이 소멸하면
// 이후 같은 URL이나 같은 메모리 주소를 쓰는 다른 응답과도 일치하지 않는다.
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

enum class RemoteImageState : uint8 {
    Empty,
    Loading,
    Ready,
    Failed
};

// 같은 서비스에서 발급된 핸들은 요청과 디코딩 결과를 공유한다. 핸들을 기본값으로
// 바꾸면 해당 관찰자가 해제된다. 완성된 픽셀 뷰는 핸들이 결과를 보유하는 동안 유효하다.
// 핸들과 서비스는 한 소유 스레드에서 사용한다. 픽셀 배열은 상단 행부터 straight RGBA8이다.
class ROCKS_REMOTEIMAGE_API RemoteImageHandle {
public:
    RemoteImageHandle() noexcept = default;

    RemoteImageState State() const noexcept;
    ErrorCode Error() const noexcept;
    // 전송에 쓰는 인코딩된 URL이다. 빈 핸들은 빈 뷰를 반환한다. 수명은 핸들과 같다.
    StringView Url() const noexcept;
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

struct RemoteImageOptions {
    // 저장 경로는 Initialize에서 복사한다. 빈 경로에서는 메모리 캐시만 사용한다.
    // 인증 주체나 프로필을 전환할 때에는 별도 디렉터리를 사용한다.
    StringView cacheDirectory;
    uint64 maxDiskBytes = 256 * 1024 * 1024;
    uint32 maxEntries = 32;
    uint32 maxTransfers = 4;
    uint32 decodeWorkers = 2;
    uint32 maxDimension = 4096;
    // 표시용 축소의 긴 변 상한이다. 0이면 원본 크기를 유지하고, 확대하지 않는다.
    // 워커에서 알파를 고려한 영역 평균으로 축소하며 원본 디코드 제한은 별도로 적용한다.
    uint32 maxOutputDimension = 0;
    usize maxEncodedBytes = 8 * 1024 * 1024;
    uint64 maxPixelBytes = 32 * 1024 * 1024;
    uint64 decodeBudgetBytes = 128 * 1024 * 1024;
};

// 익명 HTTP GET과 PNG/JPEG 디코딩을 수행한다. 서로 다른 사용자 세션은 별도 서비스를
// 사용한다. 매 프레임 Pump로 완료를 전달한다. 다운로드와 압축 해제는 작업 스레드에서 한다.
// allocator는 스레드 간 사용 가능해야 하며 마지막 결과 핸들까지 살아 있어야 한다.
class ROCKS_REMOTEIMAGE_API RemoteImageService {
public:
    explicit RemoteImageService(Allocator& allocator) noexcept;
    ~RemoteImageService() noexcept;

    RemoteImageService(const RemoteImageService&) = delete;
    RemoteImageService& operator=(const RemoteImageService&) = delete;

    Result<void> Initialize(RemoteImageOptions options = {}) noexcept;
    Result<RemoteImageHandle> Request(StringView url) noexcept;
    // 소유 스레드에서 삭제를 시작한다. 이미 받은 Ready 핸들의 픽셀은 유효하다.
    // 진행 중인 핸들은 Cancelled로 끝나며, 삭제 중 Request와 중복 시작은 Busy다.
    Result<void> BeginClearCache() noexcept;
    // 시작 전에는 NotReady다. Pump가 이전 디코딩과 HTTP 캐시 삭제를 마치면
    // true 또는 삭제 오류를 반환하며, 다음 삭제까지 그 결과를 유지한다.
    Result<bool> PollClearCache() const noexcept;
    // 취소된 요청까지 계속 수거해야 하면 true다. 캐시된 Ready 핸들만 남으면 false다.
    bool Pump() noexcept;
    void Shutdown() noexcept;

private:
    Allocator& allocator_;
    SharedPtr<detail::RemoteImageServiceState> state_;
};

} // namespace rocks::image
