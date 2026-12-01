#pragma once

#include <Core/Text/StringView.h>

namespace rocks::ui::gallery {

// 견본 Outliner·Content Browser가 함께 쓰는 이름 비교다(Docs/Design/UiToolkit 26.11·26.12절 —
// 견본 이름은 ASCII 영어라 ASCII 대소문자만 무시한다).

// 대소문자를 무시한 사전 순 비교다. a가 앞이면 음수, 같으면 0, 뒤면 양수다.
int32 CompareNamesNoCase(StringView a, StringView b) noexcept;
// text 안에 part가 대소문자를 무시하고 들어 있는지다(빈 part는 참).
bool ContainsNameNoCase(StringView text, StringView part) noexcept;
// 앞뒤 공백·탭을 자른 이름이다(UE FText::TrimPrecedingAndTrailing).
StringView TrimName(StringView text) noexcept;
// '/'나 '\'가 들어 있는지다(폴더·자산 이름 검사).
bool HasPathSeparator(StringView text) noexcept;

} // namespace rocks::ui::gallery
