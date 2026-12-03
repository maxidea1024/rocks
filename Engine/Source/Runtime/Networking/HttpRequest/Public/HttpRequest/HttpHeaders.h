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

// 각 제한은 수신하는 헤더와 호출자가 만드는 요청 헤더 모두에 적용된다.
// maxTotalBytes는 이름과 값의 바이트 합계이며 구분자와 CRLF는 포함하지 않는다.
struct HttpHeaderLimits {
    usize maxFields = 256;
    usize maxNameBytes = 1024;
    usize maxValueBytes = 64 * 1024;
    usize maxTotalBytes = 256 * 1024;
};

// 헤더 필드들을 소유한다. 읽기와 변경의 동기화 및 allocator 수명은 호출자가 관리한다.
// TryAdd가 실패하면 필드 목록과 총 바이트 수는 바뀌지 않는다.
class ROCKS_HTTPREQUEST_API HttpHeaders {
public:
    explicit HttpHeaders(Allocator& allocator, HttpHeaderLimits limits = {}) noexcept;

    HttpHeaders(const HttpHeaders&) = delete;
    HttpHeaders& operator=(const HttpHeaders&) = delete;
    HttpHeaders(HttpHeaders&& other) noexcept;
    HttpHeaders& operator=(HttpHeaders&& other) = delete;

    // 값의 앞뒤 공백은 바꾸지 않는다. wire parser는 헤더 OWS 처리 규칙을 따로 적용한다.
    Result<void> TryAdd(StringView name, Span<const uint8> value) noexcept;

    usize Count() const noexcept;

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
