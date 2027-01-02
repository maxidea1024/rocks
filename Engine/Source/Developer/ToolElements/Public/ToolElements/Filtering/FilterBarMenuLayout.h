#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 필터 추가 메뉴에서 범주를 놓는 모양이다(Docs/Design/UiToolkit 41.1절).
enum class FilterBarMenuLayout : uint8 {
    // 범주마다 제목을 두고 항목을 모두 편다(UE UseSectionsForCategories). 범주가 적을 때 쓴다.
    Sections,
    // 범주마다 하위 메뉴를 둔다. 타입 필터는 "Type Filters", 나머지는 "Other Filters" 아래다(UE
    // SAssetFilterBar).
    SubMenus,
};

} // namespace rocks::ui
