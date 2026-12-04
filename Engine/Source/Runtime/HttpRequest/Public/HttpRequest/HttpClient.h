#pragma once

#include <HttpRequest/HttpRequest.h>

namespace rocks::http {

// 승인된 요청과 아직 소비하지 않은 완료를 합쳐 maxRequests개까지 보관한다.
// maxRequestBytes는 URL, method, header 이름·값과 본문 바이트의 합이다.
// 응답 한도는 요청별 payload 한도이며 container 여유 용량과 curl 내부 할당은 별도다.
struct HttpClientOptions {
    usize maxRequests = 128;
    usize maxConcurrent = 16;
    usize maxRequestBytes = 64 * 1024 * 1024;
    usize maxResponseBodyBytes = 8 * 1024 * 1024;
    usize maxResponseHeaderBytes = 256 * 1024;
    uint32 connectTimeoutMs = 10'000;
    uint32 timeoutMs = 30'000;
};

// Succeeded는 HTTP 통신 완료를 뜻한다. 4xx/5xx는 statusCode로 확인한다.
enum class HttpOutcome : uint8 {
    Succeeded,
    Failed,
    Cancelled,
    TimedOut
};

// 완료 결과가 응답 바이트를 소유한다. rawHeaders는 상태 줄과 중간 응답을 포함한
// libcurl 수신 순서의 원본이다. HTTP 오류 상태도 전송에 성공했다면 error는 None이다.
struct HttpCompletion {
    explicit HttpCompletion(Allocator& allocator) noexcept
        : body(allocator), rawHeaders(allocator) {
    }

    HttpCompletion(const HttpCompletion&) = delete;
    HttpCompletion& operator=(const HttpCompletion&) = delete;
    HttpCompletion(HttpCompletion&&) noexcept = default;
    HttpCompletion& operator=(HttpCompletion&&) noexcept = default;

    uint64 id = 0;
    // 전송 작업이 terminal 상태를 확정한 단조 시각이다. 소비자의 폴링 시각과 독립적이다.
    uint64 completedNs = 0;
    HttpOutcome outcome = HttpOutcome::Failed;
    ErrorCode error = ErrorCode::None;
    int backendCode = 0; // 진단용 백엔드 코드. 값과 의미는 백엔드별로 다르다.
    long statusCode = 0;
    Array<uint8> body;
    Array<uint8> rawHeaders;
};

// 비동기 HTTP 요청을 전용 스레드에서 처리한다. 사용자 콜백은 실행하지 않으며
// 완료는 TryTakeCompletion을 호출한 스레드에서 소비한다.
//
// Initialize와 소멸은 다른 메서드와 동시에 호출하지 않는다. 초기화 후 Submit, Cancel,
// TryTakeCompletion과 Shutdown은 여러 스레드에서 호출할 수 있다. 소멸 전에 모든
// 호출을 종료해야 한다. allocator 및 제출한 요청의 allocator는 작업 스레드와 결과를
// 소비하는 스레드의 동시 할당·해제를 지원하고, 결과 파괴까지 살아 있어야 한다.
class ROCKS_HTTPREQUEST_API HttpClient {
public:
    explicit HttpClient(Allocator& allocator) noexcept;
    ~HttpClient() noexcept;

    HttpClient(const HttpClient&) = delete;
    HttpClient& operator=(const HttpClient&) = delete;

    // Windows x64 외 플랫폼은 현재 Unsupported를 반환한다.
    Result<void> Initialize(HttpClientOptions options = {}) noexcept;

    // 성공하면 요청을 이동해 배타적으로 소유한다. 거부하면 요청을 이동하지 않는다.
    // 전체 시간 제한은 이 호출의 승인 시점부터 계산한다. 취소나 시간 초과가 서버에서
    // 이미 시작한 처리의 부작용까지 되돌리지는 않는다.
    Result<uint64> Submit(HttpRequest&& request) noexcept;

    // 완료가 이미 확정된 요청은 취소하지 않는다. 성공은 취소 요청의 접수만 뜻한다.
    Result<void> Cancel(uint64 id) noexcept;

    // 완료가 없으면 NotReady다. 반환된 결과는 클라이언트보다 오래 살아도 된다.
    Result<HttpCompletion> TryTakeCompletion() noexcept;

    // 새 요청을 거부하고 미확정 요청을 취소한 뒤 작업 스레드를 회수한다. 완료 확정과
    // Shutdown 중 먼저 내부 잠금을 획득한 쪽이 결과를 결정한다.
    // 소비하지 않은 완료는 소멸 전까지 TryTakeCompletion으로 가져올 수 있다.
    void Shutdown() noexcept;

private:
    Allocator& allocator_;
    void* state_ = nullptr;
};

} // namespace rocks::http
