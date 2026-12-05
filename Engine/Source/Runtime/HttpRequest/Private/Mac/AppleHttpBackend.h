#pragma once

#include <HttpRequest/HttpRequest.h>
#include <Platform/Sync.h>

namespace rocks::http::detail {

class AppleHttpTransfer;

// NSURLSession 하나로 하는 macOS 전송 백엔드다(UE FAppleHttp와 같은 OS 전송 — TLS·인증서 신뢰·
// 프록시 설정은 OS가 한다). CurlBackend와 같은 모양이라 HttpClient 작업 스레드가 그대로 쓴다
// (HttpTransferBackend.h). 세션 delegate는 전용 직렬 큐에서 돌고, 붙은 transfer의 결과를 이
// backend의 잠금 안에서 채운 뒤 완료 목록에 넣고 Wait를 깨운다. Wakeup을 제외한 모든 메서드는
// 작업 스레드에서 부른다.
//
// 사용 예(작업 스레드):
//   AppleHttpBackend backend;
//   if (!backend.Initialize()) { return; }
//   for (;;) { (void)backend.Perform(); while (auto* done = backend.TakeCompleted()) { ... }
//              (void)backend.Wait(waitMs); }
class AppleHttpBackend {
public:
    AppleHttpBackend() noexcept = default;
    ~AppleHttpBackend() noexcept;

    AppleHttpBackend(const AppleHttpBackend&) = delete;
    AppleHttpBackend& operator=(const AppleHttpBackend&) = delete;

    // 세션을 만든다. 두 번째 호출은 DependencyFailed, 세션 생성 실패는 DependencyFailed다.
    Result<void> Initialize() noexcept;
    // 초기화된 transfer의 작업을 만들어 시작한다/뗀다(뗄 때 끝나지 않았으면 취소한다). 이 backend
    // 것이 아니거나 상태가 맞지 않으면 InvalidArgument, 작업 생성 실패는 DependencyFailed다.
    Result<void> Add(AppleHttpTransfer& transfer) noexcept;
    Result<void> Remove(AppleHttpTransfer& transfer) noexcept;
    // 전송은 세션 큐가 진행하므로 할 일이 없다(CurlBackend와 같은 모양).
    Result<void> Perform() noexcept;
    Result<void> Wait(uint32 timeoutMs) noexcept;
    // 다른 스레드에서 Wait를 깨운다.
    Result<void> Wakeup() noexcept;
    // 끝난 transfer 하나(없으면 nullptr)다.
    AppleHttpTransfer* TakeCompleted() noexcept;
    // 세션을 무효화한다. 살아 있는 transfer가 있으면 Fatal이다.
    void Shutdown() noexcept;

    // 세션 delegate가 부른다(세션 큐 — 잠금은 delegate가 쥔다). 작업에 붙은 transfer다.
    AppleHttpTransfer* FindLocked(const void* task) noexcept;
    // 완료를 목록에 넣고 Wait를 깨운다(잠금 안).
    void CompleteLocked(AppleHttpTransfer& transfer) noexcept;

private:
    friend class AppleHttpTransfer;

    platform::ManualResetEvent wake_;
    // delegate(Objective-C)와 세션이다. 잠금은 delegate 안에 있다(세션 수명이 backend보다 길 수
    // 있다).
    void* session_ = nullptr;
    void* delegate_ = nullptr;
    AppleHttpTransfer* attached_ = nullptr;
    AppleHttpTransfer* completedHead_ = nullptr;
    AppleHttpTransfer* completedTail_ = nullptr;
    usize liveTransfers_ = 0;
};

// NSURLSessionDataTask 하나로 하는 HTTP 전송이다(CurlTransfer와 같은 계약). request와 allocator는
// 이 객체가 파괴될 때까지 유효해야 한다. 응답 헤더는 상태 줄과 필드로 다시 만든 원본 모양이다
// (NSURLSession은 원본 바이트와 중간 응답을 주지 않는다). 리다이렉트는 따라가지 않는다.
class AppleHttpTransfer {
public:
    AppleHttpTransfer(Allocator& allocator, const HttpRequest& request, usize maxBodyBytes,
                      usize maxHeaderBytes) noexcept;
    ~AppleHttpTransfer() noexcept;

    AppleHttpTransfer(const AppleHttpTransfer&) = delete;
    AppleHttpTransfer& operator=(const AppleHttpTransfer&) = delete;

    // 요청을 만든다(전송은 backend.Add 뒤 시작). 오류: 두 번째 호출·빈 URL·0 시한·잘못된
    // authority·URL 안 자격 증명은 InvalidArgument, HEAD에 본문이 있으면 Unsupported, 할당 실패는
    // OutOfMemory다. connectTimeoutMs는 따로 걸 수 없어(NSURLSession) 전체 시한만 쓴다.
    Result<void> Initialize(AppleHttpBackend& backend, uint32 connectTimeoutMs,
                            uint32 timeoutMs) noexcept;
    // 붙이기 전의 전체 시한을 바꾼다. 붙인 뒤·초기화 전·0이면 InvalidArgument다.
    Result<void> SetTimeout(uint32 timeoutMs) noexcept;

    Span<const uint8> Body() const noexcept;
    Span<const uint8> RawHeaders() const noexcept;
    // 없으면 None, 한도 초과는 CapacityExceeded, 통신 실패는 IoError다.
    ErrorCode Error() const noexcept;
    int32 StatusCode() const noexcept;
    // NSURLError 코드다(성공이면 0).
    int32 BackendCode() const noexcept;
    bool TimedOut() const noexcept;
    Array<uint8> TakeBody() noexcept;
    Array<uint8> TakeRawHeaders() noexcept;

    // 세션 delegate가 부른다(세션 큐, backend 잠금 안).
    bool ReceiveResponse(const void* response) noexcept;
    bool ReceiveData(const void* data) noexcept;
    void ReceiveCompletion(const void* error) noexcept;

private:
    friend class AppleHttpBackend;

    bool Append(Array<uint8>& output, usize limit, Span<const uint8> bytes) noexcept;

    const HttpRequest& request_;
    const usize maxBodyBytes_;
    const usize maxHeaderBytes_;
    Array<uint8> body_;
    Array<uint8> headers_;
    // NSMutableURLRequest·NSURLSessionDataTask다.
    void* urlRequest_ = nullptr;
    void* task_ = nullptr;
    AppleHttpBackend* backend_ = nullptr;
    AppleHttpTransfer* nextAttached_ = nullptr;
    AppleHttpTransfer* nextCompleted_ = nullptr;
    ErrorCode error_ = ErrorCode::None;
    int32 statusCode_ = 0;
    int32 backendCode_ = 0;
    bool timedOut_ = false;
    bool attached_ = false;
    bool completed_ = false;
    bool initializeAttempted_ = false;
    bool initialized_ = false;
};

} // namespace rocks::http::detail
