#pragma once

#include <Core/Text/StringView.h>
#include <UiCore/ThemeColors.h>

namespace rocks::ui {

// 필터 막대에 둘 수 있는 필터 하나다(Docs/Design/UiToolkit 41.1절 — UE FFilterBase). name은 칩
// 글자·메뉴 항목, category는 추가 메뉴 묶음(같은 범주는 OR, 다른 범주는 AND — 앱이 판정), color는
// 칩 왼쪽 색 띠다. 글자는 FilterBar가 복사한다.
struct FilterBarItem {
    StringView name{};
    StringView category{};
    ThemeSlot color = ThemeSlot::Primary;
};

} // namespace rocks::ui
