#pragma once

#include <Core/Text/StringView.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>

namespace rocks::ui {

// 디테일 격자의 구획 하나다(Docs/Design/UiToolkit 35.24절 — UE FPropertySection): 검색 줄 아래 단추
// 하나이고, 누르면 그 구획에 든 범주만 보인다. id는 고름을 기억하는 이름이고 name은 단추 글이다.
// id는 원본이 쥐고 다음 ListSections까지 유효해야 한다.
struct PropertyGridSection {
    StringView id{};
    PropertyGridText name{};
};

// 격자가 스스로 더하는 단추의 id다. 원본은 이 이름을 구획에 쓰지 않는다. All은 고름을 비우고,
// Modified는 구획을 가리지 않고 기본값에서 바뀐 속성만 보인다(보기 메뉴의 Show Helper Sections).
inline constexpr StringView PropertyGridAllSectionId = "All";
inline constexpr StringView PropertyGridModifiedSectionId = "Modified";

} // namespace rocks::ui
