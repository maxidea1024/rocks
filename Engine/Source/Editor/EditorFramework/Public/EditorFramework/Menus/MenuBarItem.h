#pragma once

#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 메뉴 막대 메뉴 하나다(MenuRegistry::CollectBarMenus — 막대의 하위 메뉴 항목). menu는 등록부가
// 쥔 문자열을 가리키며 등록부가 바뀌기 전까지만 쓴다(막대를 짓는 동안).
struct MenuBarItem {
    Text label{};
    StringView menu{};
};

} // namespace rocks::editor
