#pragma once

#include <Core/Text/StringView.h>

namespace rocks::ui {

// 인라인 객체 자리 문자(U+FFFC)의 UTF-8이다(Docs/Design/UiToolkit 27.2절). RichText 본체·선택이
// 같이 쓴다.
inline constexpr StringView RichTextObjectText = "\xEF\xBF\xBC";

} // namespace rocks::ui
