#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

// HTTP 구문 검사 helper다(RFC 9110 5.1 field-name·5.5 field-value·5.6.2 token). 요청을 만드는
// HttpRequest·HttpHeaders와 응답을 읽는 HttpCache가 같은 규칙을 쓴다(따로 구현하지 않는다).
//
// 사용 예:
//   if (!http::IsToken(method)) { return Result<void>::Failure(ErrorCode::InvalidArgument); }
//   const usize authority = http::HttpSchemeLength(url); // "https://..."는 8, 아니면 0
namespace rocks::http {

// 캐시·소비자가 판단에 쓰는 HTTP 상태 코드다(RFC 9110 15장).
inline constexpr int32 HttpStatusOk = 200;
inline constexpr int32 HttpStatusNotModified = 304;
inline constexpr int32 HttpStatusNotFound = 404;
inline constexpr int32 HttpStatusGone = 410;

// "http://"·"https://" 길이다(scheme과 "://").
inline constexpr usize HttpSchemePrefixBytes = 7;
inline constexpr usize HttpsSchemePrefixBytes = 8;

// HTTP method와 header 이름에 쓰는 RFC token byte다.
inline bool IsTokenByte(uint8 c) noexcept {
    if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
        return true;
    }

    switch (c) {
    case '!':
    case '#':
    case '$':
    case '%':
    case '&':
    case '\'':
    case '*':
    case '+':
    case '-':
    case '.':
    case '^':
    case '_':
    case '`':
    case '|':
    case '~':
        return true;
    default:
        return false;
    }
}

// 비지 않은 token이다(method·header 이름).
inline bool IsToken(StringView text) noexcept {
    if (text.IsEmpty()) {
        return false;
    }

    for (char c : text) {
        if (!IsTokenByte(static_cast<uint8>(c))) {
            return false;
        }
    }

    return true;
}

// header 값에 올 수 있는 byte다(탭과 보이는 문자·obs-text — 그 밖의 제어 문자와 DEL은 안 된다).
inline bool IsFieldValueByte(uint8 c) noexcept {
    return (c >= 0x20 || c == '\t') && c != 0x7f;
}

inline bool IsFieldValue(Span<const uint8> value) noexcept {
    for (uint8 c : value) {
        if (!IsFieldValueByte(c)) {
            return false;
        }
    }

    return true;
}

inline bool IsFieldValue(StringView value) noexcept {
    return IsFieldValue(
        Span<const uint8>(reinterpret_cast<const uint8*>(value.Data()), value.ByteCount()));
}

// url이 "http://"·"https://"(대소문자 무시)로 시작하면 그 길이(authority 시작 위치), 아니면 0이다.
inline usize HttpSchemeLength(StringView url) noexcept {
    if (url.StartsWith("https://", StringComparison::IgnoreAsciiCase)) {
        return HttpsSchemePrefixBytes;
    }

    return url.StartsWith("http://", StringComparison::IgnoreAsciiCase) ? HttpSchemePrefixBytes : 0;
}

} // namespace rocks::http
