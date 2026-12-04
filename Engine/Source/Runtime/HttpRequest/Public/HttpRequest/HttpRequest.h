#pragma once

#include <HttpRequest/HttpHeaders.h>

namespace rocks::http {

// 요청을 구성할 때 적용하는 메모리 상한이다. 서비스의 응답·동시 요청 한도와 별개다.
// maxUrlBytes는 인코딩한 뒤의 URL, maxMethodBytes는 method, maxBodyBytes는 본문 바이트 상한이다.
struct HttpRequestLimits {
    usize maxUrlBytes = 8192;
    usize maxMethodBytes = 64;
    usize maxBodyBytes = 16 * 1024 * 1024;
    HttpHeaderLimits headers{};
};

// URL, HTTP method, header와 body를 소유한다. 비동기 제출 전에 호출자가 구성한다.
// allocator는 요청과 요청을 이동해 받은 소유자보다 오래 살아야 한다.
// 동일 요청을 여러 스레드에서 읽고 변경할 때의 동기화는 호출자가 맡는다.
//
// 사용 예:
//   HttpRequest request(allocator);
//   if (auto set = request.TrySetUrl("https://example.com/a b.png"); !set) { return set; }
//   // 전송 URL은 "https://example.com/a%20b.png"다.
//   auto id = client.Submit(Move(request));
class ROCKS_HTTPREQUEST_API HttpRequest {
public:
    explicit HttpRequest(Allocator& allocator, HttpRequestLimits limits = {}) noexcept;

    HttpRequest(const HttpRequest&) = delete;
    HttpRequest& operator=(const HttpRequest&) = delete;
    HttpRequest(HttpRequest&& other) noexcept;
    HttpRequest& operator=(HttpRequest&& other) = delete;

    // HTTP/HTTPS 경로·쿼리·fragment의 공백과 UTF-8 비ASCII 바이트를 %HH로 인코딩한다.
    // 기존 %HH와 구분자는 그대로 두며 authority의 공백과 제어 문자는 거부한다.
    // maxUrlBytes는 전송할 URL에 적용한다. 실패하면 이전 URL을 보존한다.
    // 오류: http·https가 아니거나 authority가 비었거나 제어 문자·잘못된 UTF-8이면 InvalidArgument,
    // 한도를 넘으면 CapacityExceeded, 할당 실패는 OutOfMemory다.
    Result<void> TrySetUrl(StringView url) noexcept;

    // RFC token 형식의 method를 복사한다. 설정하지 않으면 GET이다.
    // 빈 값, 제어 문자와 구분 문자는 거부하며 실패 시 이전 값을 보존한다.
    Result<void> TrySetMethod(StringView method) noexcept;

    // 임의의 이진 body를 복사한다. 자기 body의 부분 view도 허용한다.
    // 한도 초과나 할당 실패 시 기존 body는 변하지 않는다.
    Result<void> TrySetBody(Span<const uint8> body) noexcept;

    // 전송할(인코딩한) URL이다. 설정 전에는 비어 있다.
    StringView Url() const noexcept;

    // method다(설정하지 않았으면 "GET").
    StringView Method() const noexcept;

    // 본문 바이트다(없으면 빈 span).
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
