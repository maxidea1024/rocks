#pragma once

#include <Base/Types.h>

// LaunchUrl 입력 검사다(Docs/Design/UiToolkit 27.10절 — Win64·Posix가 같이 쓴다). URL은 브라우저
// 명령줄의 %1 자리에 그대로 들어가므로 인용을 깨거나 인자를 나누는 글자를 받지 않는다: NUL·제어
// 문자(0x00–0x1F·0x7F), 공백, 큰따옴표, 백슬래시(따옴표 앞 백슬래시는 닫는 따옴표를 escape한다).
// 정책(Core UrlPolicy)이 먼저 거르지만 플랫폼 API도 스스로 막는다.
namespace rocks::platform::detail {

// 0x20 미만은 제어 문자, 0x7F는 DEL이다.
inline constexpr unsigned char LaunchUrlFirstPrintable = 0x20;
inline constexpr unsigned char LaunchUrlDelete = 0x7F;

inline bool IsLaunchableUrl(const char* url, usize bytes) noexcept {
    if (!url || bytes == 0) {
        return false;
    }

    for (usize i = 0; i < bytes; ++i) {
        const auto c = static_cast<unsigned char>(url[i]);
        if (c < LaunchUrlFirstPrintable || c == LaunchUrlDelete || c == ' ' || c == '"' ||
            c == '\\') {
            return false;
        }
    }

    return true;
}

} // namespace rocks::platform::detail
