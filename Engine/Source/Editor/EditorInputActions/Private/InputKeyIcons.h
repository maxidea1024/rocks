#pragma once

#include "InputKeyCategory.h"

#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 키 분류의 16×16 아이콘이다(Docs/Design/InputActions 9.5절 —
// Engine/Content/Editor/Icons/InputKey). Unbound는 빈 키를 돌려준다(그림이 없다). 범위 밖 값은
// Fatal이다.
ui::VectorImageKey InputKeyCategoryIcon(InputKeyCategory category) noexcept;

} // namespace rocks::editor
