#pragma once

#include <Base/Types.h>

namespace rocks {

// URL 열기 정책 판정이다(UrlPolicy::Check — Docs/Design/UiToolkit 27.10절). Allowed가 아니면 열지
// 않고 판정 이름(UrlVerdictName)을 경고 로그에 남긴다.
enum class UrlVerdict : uint8 {
    Allowed,
    // 빈 URL이다.
    Empty,
    // UrlPolicy::MaxUrlBytes보다 길다.
    TooLong,
    // RFC 3986 문법이 아니다(TryParseUri 실패 — 공백·제어 문자·큰따옴표·비ASCII 등. 비ASCII 글자는
    // percent-encoding해야 한다).
    Malformed,
    // 스킴이 없다(상대 참조).
    NoScheme,
    // 한 글자 스킴이다(드라이브 경로 C:/…).
    DriveLetter,
    // 허용 목록에 없는 스킴이다(file:·javascript: 등).
    SchemeNotAllowed
};

// 로그용 이름이다("SchemeNotAllowed" 등). 모르는 값은 "Unknown"이다.
ROCKS_CORE_API const char* UrlVerdictName(UrlVerdict verdict) noexcept;

} // namespace rocks
