#pragma once

#include <HttpRequest/HttpHeaders.h>

namespace rocks::http {

// 요청을 구성할 때 적용하는 메모리 상한이다. 서비스의 응답·동시 요청 한도와 별개다.
struct HttpRequestLimits {
    usize maxUrlBytes = 8192;
    usize maxMethodBytes = 64;
    usize maxBodyBytes = 16 * 1024 * 1024;
    HttpHeaderLimits headers{};
};

// URL, HTTP method, header와 body를 소유한다. 비동기 제출 전에 호출자가 구성한다.
// allocator는 요청과 요청을 이동해 받은 소유자보다 오래 살아야 한다.
// 동일 요청을 여러 스레드에서 읽고 변경할 때의 동기화는 호출자가 맡는다.
class ROCKS_HTTPREQUEST_API HttpRequest {
public:
    explicit HttpRequest(Allocator& allocator, HttpRequestLimits limits = {}) noexcept;

    HttpRequest(const HttpRequest&) = delete;
    HttpRequest& operator=(const HttpRequest&) = delete;
    HttpRequest(HttpRequest&& other) noexcept;
    HttpRequest& operator=(HttpRequest&& other) = delete;

    // HTTP/HTTPS scheme과 제어 문자를 검사한다. 전체 URL의 해석은 전송 백엔드가 수행한다.
    // 실패하면 이전 URL을 보존한다.
    Result<void> TrySetUrl(StringView url) noexcept;

    // RFC token 형식의 method를 복사한다. 설정하지 않으면 GET이다.
    // 빈 값, 제어 문자와 구분 문자는 거부하며 실패 시 이전 값을 보존한다.
    Result<void> TrySetMethod(StringView method) noexcept;

    // 임의의 이진 body를 복사한다. 자기 body의 부분 view도 허용한다.
    // 한도 초과나 할당 실패 시 기존 body는 변하지 않는다.
    Result<void> TrySetBody(Span<const uint8> body) noexcept;

    StringView Url() const noexcept;

    StringView Method() const noexcept;

    Span<const uint8> Body() const noexcept;

    HttpHeaders& Headers() noexcept;

    const HttpHeaders& Headers() const noexcept;

private:
    Allocator& allocator_;
    HttpRequestLimits limits_;
    String url_;
    String method_;
    Array<uint8> body_;
    HttpHeaders headers_;
};

} // namespace rocks::http
