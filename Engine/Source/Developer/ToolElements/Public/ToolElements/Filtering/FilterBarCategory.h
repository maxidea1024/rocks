#pragma once

#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

// 필터 범주의 메뉴 표시다(Docs/Design/UiToolkit 41.1절 — UE FFilterCategory). 이름만 보이면 되는
// 범주는 적지 않아도 된다.
struct FilterBarCategory {
    // FilterBarItem의 범주와 같은 문구다(Text::IsIdentical).
    Text name{};
    // 범주 항목에 머물면 보이는 설명이다.
    Text toolTip{};
    // 펼친 범주(FilterBar::Args::expandedCategory)의 전체 항목에 보인다. UE는 하위 메뉴에 범주
    // 아이콘을 두지 않는다.
    VectorImageKey icon{};
};

} // namespace rocks::ui
