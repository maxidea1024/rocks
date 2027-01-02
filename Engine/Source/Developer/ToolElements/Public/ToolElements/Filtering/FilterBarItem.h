#pragma once

#include <Core/Containers/Span.h>
#include <Localization/Text.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

// 필터 막대에 둘 수 있는 필터 하나다(Docs/Design/UiToolkit 41.1절 — UE FFilterBase). name은 칩
// 글자·메뉴 항목(비면 InvalidArgument), category는 추가 메뉴 묶음 제목(같은 범주는 OR, 다른 범주는
// AND — 앱이 판정, 빈 범주는 제목 없는 묶음), color는 칩 왼쪽 색 띠다. 이름·범주는 표시 문구라
// Text이고(Docs/Design/Localization 9.2c절 LZ2c3c1 — 보통 Loc) FilterBar가 복제해 쥔다. 같은 범주는
// Text::IsIdentical로 정한다(같은 Loc이면 같은 범주 — 보이는 글자가 같아도 형태가 다르면(Loc과
// FromValue) 다른 범주라 같은 제목이 둘 보인다).
struct FilterBarItem {
    Text name{};
    Text category{};
    ThemeSlot color = ThemeSlot::Primary;
    // 메뉴에서 이 필터를 함께 보일 다른 범주다(UE FCustomClassFilterData::AddCategory). 칩은 하나고
    // 판정도 category로만 한다. category와 같은 것과 겹친 것은 한 번만 보인다. Construct 동안만
    // 빌린다.
    //   const Text more[] = {Loc("Actors.Geometry", "Geometry")};
    //   items[0].extraCategories = more;
    Span<const Text> extraCategories{};
    // 메뉴 항목의 아이콘과 설명이다. 타입 필터의 설명이 비면 "Filter by 이름"이다.
    VectorImageKey icon{};
    Text toolTip{};
    // 에셋이나 Actor의 타입을 고르는 필터인지다. SubMenus 메뉴가 "Type Filters"에 이름순으로 둔다.
    bool isType = false;
};

} // namespace rocks::ui
