#pragma once

#include <Core/Text/StringView.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {
class Element;
class MenuAnchor;
class MenuRow;
class ToolBarComboButton;
} // namespace rocks::ui

namespace rocks::editor {

struct PanelSelfCheckContext;

// element가 든 창의 맨 위 요소다. 툴바와 탭은 창 내용의 밖에 있다.
ui::Element& FindWindowRoot(ui::Element& element) noexcept;

// root 아래에서 아이콘이 icon인 툴바 콤보를 찾는다(없으면 null — 도형 콤보는 지금 도형의 아이콘을
// 보인다).
ui::ToolBarComboButton* FindIconCombo(ui::Element& root, const ui::VectorImageKey& icon) noexcept;

// root 아래의 첫 옵션 콤보(점 셋)를 찾는다(없으면 null).
ui::ToolBarComboButton* FindSettingsCombo(ui::Element& root) noexcept;

// combo의 메뉴를 펼쳐 capture라는 이름으로 캡처하고 닫는다. null이면 거짓이다.
bool CaptureComboMenu(ui::ToolBarComboButton* combo, StringView capture,
                      const PanelSelfCheckContext& context) noexcept;

// root 아래에서 아이콘이 icon인 툴바 메뉴를 펼쳐 캡처하고 닫는다. 폭이 모자라 넘침 메뉴로 들어간
// 메뉴는 넘침 메뉴에서 펼친다. 없으면 거짓이다.
bool CaptureIconMenu(ui::Element& root, const ui::VectorImageKey& icon, StringView capture,
                     const PanelSelfCheckContext& context) noexcept;

// root 아래의 첫 옵션 콤보(점 셋) 메뉴를 펼쳐 캡처하고 닫는다. 폭이 모자라 넘침 메뉴로 들어간
// 메뉴는 넘침 메뉴에서 펼친다. 없으면 거짓이다.
bool CaptureSettingsMenu(Allocator& allocator, ui::Element& root, StringView capture,
                         const PanelSelfCheckContext& context) noexcept;

// root 아래 목록의 행에서 글 칸 옆에 놓인 첫 메뉴 단추를 찾는다(없으면 null — 파라미터의 묶음
// 이름).
ui::MenuAnchor* FindTextMenu(ui::Element& root) noexcept;

// 펼친 메뉴 root 아래에서 글이 label인 줄을 찾는다(없거나 root가 null이면 null).
ui::MenuRow* FindMenuRow(ui::Element* root, StringView label) noexcept;

// anchor의 메뉴를 펼쳐 capture라는 이름으로 캡처하고 닫는다. null이면 거짓이다.
bool CaptureTextMenu(ui::MenuAnchor* anchor, StringView capture,
                     const PanelSelfCheckContext& context) noexcept;

} // namespace rocks::editor
