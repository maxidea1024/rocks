#pragma once

#include <UiCore/VectorImageKey.h>

// 코드 편집기의 그림이다(Docs/Design/UiToolkit 53.13.6절 — Engine/Content/Ui/Icons/Code 아래 SVG).
namespace rocks::ui::icons {

// 대소문자 구분("Aa")과 단어 단위(밑줄 친 "ab")다.
inline constexpr VectorImageKey CodeMatchCase = VectorImageKey::FromPath("Code/MatchCase");
inline constexpr VectorImageKey CodeWholeWord = VectorImageKey::FromPath("Code/WholeWord");

} // namespace rocks::ui::icons
