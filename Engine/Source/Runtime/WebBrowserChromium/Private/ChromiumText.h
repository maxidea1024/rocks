#pragma once

#include "ChromiumApi.h"

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks::web {

// CEF에 넘길 UTF-16 문자열이다. 소멸 때 CEF 할당을 놓는다.
//
// 사용 예:
//   ChromiumText url(functions);
//   if (url.Assign("https://example.com")) { frame->load_url(frame, url.Get()); }
class ChromiumText {
public:
    explicit ChromiumText(const ChromiumFunctions& functions) noexcept : functions_(functions) {
    }

    ~ChromiumText() noexcept {
        functions_.utf16Clear(&text_);
    }

    ChromiumText(const ChromiumText&) = delete;
    ChromiumText& operator=(const ChromiumText&) = delete;

    // UTF-8을 바꿔 담는다. 할당 실패나 잘못된 UTF-8이면 거짓이다.
    bool Assign(StringView text) noexcept {
        return AssignTo(functions_, text, text_);
    }

    bool Assign(Span<const char16_t> text) noexcept {
        return functions_.utf16Set(text.Data(), text.Size(), &text_, 1) != 0;
    }

    const cef_string_t* Get() const noexcept {
        return &text_;
    }

    // CEF가 놓을 칸(설정 구조체 등)에 바로 담는다.
    static bool AssignTo(const ChromiumFunctions& functions, StringView text,
                         cef_string_t& out) noexcept {
        return functions.utf8ToUtf16(text.Data(), text.ByteCount(), &out) != 0;
    }

private:
    const ChromiumFunctions& functions_;
    cef_string_t text_{};
};

// CEF 문자열을 UTF-8로 out에 담는다. 짝 없는 surrogate는 CEF가 U+FFFD로 바꾼다. null은 빈
// 문자열이다.
Result<void> ReadChromiumText(const ChromiumFunctions& functions, const cef_string_t* text,
                              String& out) noexcept;

// CEF 함수가 돌려준 글자를 놓는다. 빈 글자는 null로 오며 CEF의 해제 함수는 null을 받지 못한다.
void FreeChromiumText(const ChromiumFunctions& functions, cef_string_userfree_t text) noexcept;

} // namespace rocks::web
