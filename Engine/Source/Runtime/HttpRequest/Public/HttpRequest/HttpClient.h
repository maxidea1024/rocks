#pragma once

#include <Core/Delegate.h>
#include <HttpRequest/HttpRequest.h>

namespace rocks::http {

// 승인된 요청과 아직 소비하지 않은 완료를 합쳐 maxRequests개까지 보관한다.
// maxRequestBytes는 URL, method, header 이름·값과 본문 바이트의 합이다.
// 응답 한도는 요청별 payload 한도이며 container 여유 용량과 curl 내부 할당은 별도다.
struct HttpClientOptions {
    // 보관하는 요청(대기·진행·꺼내지 않은 완료) 수와 동시에 전송하는 수다(maxConcurrent ≤
    // maxRequests).
    usize maxRequests = 128;
    usize maxConcurrent = 16;
    // 보관 중인 요청 전체의 바이트 합 상한이다(넘으면 Submit이 CapacityExceeded).
    usize maxRequestBytes = 64 * 1024 * 1024;
    // 응답 본문·응답 헤더(상태 줄·중간 응답 포함 원본) 하나의 상한이다. 넘으면 그 요청은 Failed ·
    // CapacityExceeded다.
    usize maxResponseBodyBytes = 8 * 1024 * 1024;
    usize maxResponseHeaderBytes = HttpDefaultMaxHeaderBytes;
    // 연결 시한과 전체 시한(Submit 승인부터)이다. 넘으면 TimedOut이다. 0은 안 된다.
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
    // 진단용 백엔드 코드다. 값과 의미는 백엔드별로 다르다(libcurl CURLcode).
    int32 backendCode = 0;
    // HTTP 상태 코드다(응답을 받지 못했으면 0).
    int32 statusCode = 0;
    Array<uint8> body;
    Array<uint8> rawHeaders;
};

// 비동기 HTTP 요청을 전용 스레드에서 처리한다. 완료는 TryTakeCompletion을 호출한 스레드에서
// 소비한다. 완료 알림(Initialize의 onCompletion)만 작업 스레드에서 부른다.
//
// 사용 예:
//   HttpClient client(allocator);
//   platform::ManualResetEvent done;
//   (void)client.Initialize({}, Delegate<void()>::CreateLambda([&]() noexcept { done.Signal(); }));
//   auto id = client.Submit(Move(request));
//   (void)done.Wait();
//   auto completion = client.TryTakeCompletion(); // completion.Value().statusCode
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

    // 작업 스레드를 시작한다. onCompletion은 완료 하나를 TryTakeCompletion으로 꺼낼 수 있게 된 직후
    // 작업 스레드에서(내부 잠금 밖) 부른다 — 짧게 끝내야 하고 Submit·Cancel·TryTakeCompletion은
    // 불러도 되지만 이 클라이언트의 Shutdown·소멸은 부르면 안 된다(작업 스레드를 기다린다). 비우면
    // 알리지 않는다(폴링). 오류: 두 번째 호출이나 잘못된 옵션은 InvalidArgument, Windows x64·macOS·
    // iOS·Android 외 플랫폼은 Unsupported, 스레드·백엔드 시작 실패는 DependencyFailed, 할당 실패는
    // OutOfMemory다.
    Result<void> Initialize(HttpClientOptions options = {},
                            Delegate<void()> onCompletion = {}) noexcept;

    // 성공하면 요청을 이동해 배타적으로 소유하고 요청 id(1부터)를 돌려준다. 거부하면 요청을
    // 이동하지 않는다. 전체 시간 제한은 이 호출의 승인 시점부터 계산한다. 취소나 시간 초과가
    // 서버에서 이미 시작한 처리의 부작용까지 되돌리지는 않는다. 오류: Initialize 전이면 NotReady,
    // Shutdown 뒤면 ShuttingDown, 백엔드가 영구 실패했으면 DependencyFailed(원인은 Error 로그),
    // 보관 수·바이트 한도를 넘으면 CapacityExceeded, 크기 합이 넘치거나 id가 고갈되면 Overflow,
    // 할당 실패는 OutOfMemory다.
    Result<uint64> Submit(HttpRequest&& request) noexcept;

    // 완료가 이미 확정된 요청은 취소하지 않는다. 성공은 취소 요청의 접수만 뜻한다(완료는
    // Cancelled로 온다). 오류: Initialize 전이면 NotReady, 그 id가 없거나 이미 완료됐으면
    // NotFound다.
    Result<void> Cancel(uint64 id) noexcept;

    // 완료 하나를 꺼낸다(완료가 확정된 순서가 아니라 제출 순서로 찾는다). 완료가 없거나 Initialize
    // 전이면 NotReady다. 반환된 결과는 클라이언트보다 오래 살아도 된다.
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
