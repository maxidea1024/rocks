#pragma once

#include <HttpRequest/HttpRequest.h>

namespace rocks::http::detail {

class CurlBackend;

// libcurl easy handle 하나로 하는 HTTP 전송이다. HTTP 작업 스레드만 접근한다. request와
// allocator는 이 객체가 파괴될 때까지 유효해야 하며 request는 Initialize부터 파괴까지 변경하거나
// 이동할 수 없다. Initialize는 한 번만 시도한다. 실패한 객체도 backend보다 먼저 파괴해야 한다.
// 헤더는 상태 줄과 중간 응답, trailer의 경계를 잃지 않도록 원본 바이트로 보관한다.
//
// 사용 예(작업 스레드):
//   CurlTransfer transfer(allocator, request, maxBody, maxHeader);
//   if (transfer.Initialize(backend, connectMs, timeoutMs) && backend.Add(transfer)) { ... }
//   // backend.TakeCompleted() == &transfer 뒤 backend.Remove(transfer), 결과 읽기
class CurlTransfer {
public:
    CurlTransfer(Allocator& allocator, const HttpRequest& request, usize maxBodyBytes,
                 usize maxHeaderBytes) noexcept;
    ~CurlTransfer() noexcept;

    CurlTransfer(const CurlTransfer&) = delete;
    CurlTransfer& operator=(const CurlTransfer&) = delete;

    // easy handle을 만들고 옵션을 건다(전송은 backend.Add 뒤 시작). 오류: 두 번째 호출·빈 URL·
    // 0 시한·잘못된 authority·URL 안 자격 증명은 InvalidArgument, HEAD에 본문이 있으면
    // Unsupported, libcurl 옵션 실패는 DependencyFailed(BackendCode), 할당 실패는 OutOfMemory다.
    Result<void> Initialize(CurlBackend& backend, uint32 connectTimeoutMs,
                            uint32 timeoutMs) noexcept;
    // 붙이기 전의 전체 시한을 바꾼다(남은 시간). 붙인 뒤·초기화 전·0이면 InvalidArgument다.
    Result<void> SetTimeout(uint32 timeoutMs) noexcept;

    // 받은 본문·헤더 원본이다(완료 뒤).
    Span<const uint8> Body() const noexcept;
    Span<const uint8> RawHeaders() const noexcept;
    // 전송 오류다: 없으면 None, 한도 초과는 CapacityExceeded, 통신 실패는 IoError, 상태 코드를
    // 읽지 못하면 DependencyFailed다.
    ErrorCode Error() const noexcept;
    // HTTP 상태 코드(못 받았으면 0)와 libcurl 결과 코드다.
    int32 StatusCode() const noexcept;
    int32 BackendCode() const noexcept;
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
    int32 statusCode_ = 0;
    int32 backendCode_ = 0;
    CurlBackend* backend_ = nullptr;
    bool attached_ = false;
    bool completed_ = false;
    bool initializeAttempted_ = false;
    bool initialized_ = false;
};

} // namespace rocks::http::detail
