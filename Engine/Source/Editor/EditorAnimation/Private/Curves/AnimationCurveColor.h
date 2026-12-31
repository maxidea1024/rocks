#pragma once

#include <Core/Math/Color.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class ThemeColors;

} // namespace rocks::ui

namespace rocks::editor {

// 커브의 색이다(Docs/Design/AnimationComposition 13.16.9절). 색상은 이름으로 정하고 밝기와 채도는
// 테마마다 하나다. 그래서 다시 열어도, 자리가 바뀌어도 같은 색이다. ASCII 대소문자는 가리지 않는다.
//
// 사용 예:
//   style.color = AnimationCurveColor(name, list.Theme());
LinearColor AnimationCurveColor(StringView name, const ui::ThemeColors& theme) noexcept;

} // namespace rocks::editor
