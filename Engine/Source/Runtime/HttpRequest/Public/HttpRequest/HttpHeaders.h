#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>

namespace rocks::http {

// 헤더 이름은 ASCII 토큰이고 값은 원본 바이트다. 응답의 obs-text를 UTF-8로
// 강제 변환하지 않으며, 동일한 이름의 여러 필드를 수신 순서대로 보존한다.
struct HttpHeader {
    explicit HttpHeader(Allocator& allocator) noexcept : name(allocator), value(allocator) {
    }

    String name;
    Array<uint8> value;
};

// 헤더 전체 바이트의 기본 상한이다. 요청 헤더(HttpHeaderLimits)·응답 헤더(HttpClientOptions)·
// 캐시가 저장하는 응답 헤더(HttpCache)가 같은 값을 쓴다 — 한쪽만 올리면 큰 응답을 받고도 캐시에
// 저장하지 못한다(HttpCache는 받은 클라이언트의 한도를 따른다).
inline constexpr usize HttpDefaultMaxHeaderBytes = 256 * 1024;

// 각 제한은 수신하는 헤더와 호출자가 만드는 요청 헤더 모두에 적용된다.
// maxTotalBytes는 이름과 값의 바이트 합계이며 구분자와 CRLF는 포함하지 않는다.
struct HttpHeaderLimits {
    // 필드 수, 이름 하나·값 하나의 최대 바이트다.
    usize maxFields = 256;
    usize maxNameBytes = 1024;
    usize maxValueBytes = 64 * 1024;
    usize maxTotalBytes = HttpDefaultMaxHeaderBytes;
};

// 헤더 필드들을 소유한다. 읽기와 변경의 동기화 및 allocator 수명은 호출자가 관리한다.
// TryAdd가 실패하면 필드 목록과 총 바이트 수는 바뀌지 않는다.
//
// 사용 예:
//   HttpHeaders headers(allocator);
//   const uint8 value[] = {'i', 'm', 'a', 'g', 'e', '/', '*'};
//   if (auto added = headers.TryAdd("Accept", value); !added) { return added; }
//   const HttpHeader* accept = headers.FindFirst("accept");
class ROCKS_HTTPREQUEST_API HttpHeaders {
public:
    explicit HttpHeaders(Allocator& allocator, HttpHeaderLimits limits = {}) noexcept;

    HttpHeaders(const HttpHeaders&) = delete;
    HttpHeaders& operator=(const HttpHeaders&) = delete;
    HttpHeaders(HttpHeaders&& other) noexcept;
    HttpHeaders& operator=(HttpHeaders&& other) = delete;

    // 값의 앞뒤 공백은 바꾸지 않는다. wire parser는 헤더 OWS 처리 규칙을 따로 적용한다.
    // 오류: 이름이 비거나 token이 아니거나 값에 제어 문자가 있으면 InvalidArgument, 한도를 넘으면
    // CapacityExceeded, 할당 실패는 OutOfMemory다.
    Result<void> TryAdd(StringView name, Span<const uint8> value) noexcept;

    // 필드 수다(같은 이름의 중복 필드도 따로 센다).
    usize Count() const noexcept;

    // 모든 필드 이름·값 바이트의 합이다(maxTotalBytes와 같은 기준).
    usize TotalBytes() const noexcept;

    // 반환 포인터와 뷰는 목록의 변경이나 파괴 전까지만 유효하다.
    const HttpHeader* At(usize index) const noexcept;

    // 이름은 ASCII 대소문자를 구분하지 않는다. 중복 필드는 첫 항목을 반환한다.
    const HttpHeader* FindFirst(StringView name) const noexcept;

private:
    Allocator& allocator_;
    HttpHeaderLimits limits_;
    Array<HttpHeader> fields_;
    usize totalBytes_ = 0;
};

} // namespace rocks::http
