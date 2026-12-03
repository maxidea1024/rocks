#pragma once

#include <HttpRequest/HttpRequest.h>

namespace rocks::http::detail {

class CurlBackend;

// HTTP 작업 스레드만 접근한다. request와 allocator는 이 객체가 파괴될 때까지 유효해야
// 하며 request는 Initialize부터 파괴까지 변경하거나 이동할 수 없다. Initialize는 한 번만
// 시도한다. 실패한 객체도 backend보다 먼저 파괴해야 한다.
// 헤더는 상태 줄과 중간 응답, trailer의 경계를 잃지 않도록 원본 바이트로 보관한다.
class ROCKS_HTTPREQUEST_API CurlTransfer {
public:
    CurlTransfer(Allocator& allocator, const HttpRequest& request, usize maxBodyBytes,
                 usize maxHeaderBytes) noexcept;
    ~CurlTransfer() noexcept;

    CurlTransfer(const CurlTransfer&) = delete;
    CurlTransfer& operator=(const CurlTransfer&) = delete;

    Result<void> Initialize(CurlBackend& backend, uint32 connectTimeoutMs,
                            uint32 timeoutMs) noexcept;
    Result<void> SetTimeout(uint32 timeoutMs) noexcept;

    Span<const uint8> Body() const noexcept;
    Span<const uint8> RawHeaders() const noexcept;
    ErrorCode Error() const noexcept;
    long StatusCode() const noexcept;
    int BackendCode() const noexcept;
    bool TimedOut() const noexcept;
    Array<uint8> TakeBody() noexcept;
    Array<uint8> TakeRawHeaders() noexcept;

private:
    friend class CurlBackend;

    static usize WriteBody(char* data, usize size, usize count, void* context) noexcept;
    static usize WriteHeader(char* data, usize size, usize count, void* context) noexcept;
    usize Append(Array<uint8>& output, usize limit, char* data, usize size, usize count) noexcept;

    Allocator& allocator_;
    const HttpRequest& request_;
    const usize maxBodyBytes_;
    const usize maxHeaderBytes_;
    String url_;
    String method_;
    Array<uint8> body_;
    Array<uint8> headers_;
    void* easy_ = nullptr;
    void* requestHeaders_ = nullptr;
    ErrorCode error_ = ErrorCode::None;
    long statusCode_ = 0;
    int backendCode_ = 0;
    CurlBackend* backend_ = nullptr;
    bool attached_ = false;
    bool completed_ = false;
    bool initializeAttempted_ = false;
    bool initialized_ = false;
};

// 이 객체는 서비스의 작업 스레드 소유다. Initialize와 Shutdown은 다른 curl 전역
// 소비자가 없는 상태에서 호출한다. Wakeup을 제외한 모든 메서드는 같은 스레드에서
// 호출하며, Wakeup과 Shutdown 사이의 수명 동기화는 서비스가 보장해야 한다.
class ROCKS_HTTPREQUEST_API CurlBackend {
public:
    CurlBackend() noexcept = default;
    ~CurlBackend() noexcept;

    CurlBackend(const CurlBackend&) = delete;
    CurlBackend& operator=(const CurlBackend&) = delete;

    Result<void> Initialize() noexcept;
    Result<void> Add(CurlTransfer& transfer) noexcept;
    Result<void> Remove(CurlTransfer& transfer) noexcept;
    Result<void> Perform() noexcept;
    Result<void> Wait(uint32 timeoutMs) noexcept;
    Result<void> Wakeup() noexcept;
    CurlTransfer* TakeCompleted() noexcept;
    void Shutdown() noexcept;

private:
    friend class CurlTransfer;

    void* multi_ = nullptr;
    usize liveTransfers_ = 0;
    bool globalInitialized_ = false;
};

} // namespace rocks::http::detail
