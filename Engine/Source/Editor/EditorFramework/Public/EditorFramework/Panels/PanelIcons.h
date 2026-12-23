#pragma once

#include <UiCore/VectorImageKey.h>

// 에디터 패널과 에셋 에디터 탭의 아이콘 키다(Docs/Design/RocksStrata 44.4.4절 7 — 그림은
// Engine/Content/Editor/Icons/Tabs의 SVG). PanelDesc::icon과 DockManager::SetTabIcon에 넘긴다.
namespace rocks::editor::panel_icons {

inline constexpr ui::VectorImageKey Viewport = ui::VectorImageKey::FromPath("Tabs/Viewport");
inline constexpr ui::VectorImageKey Outliner = ui::VectorImageKey::FromPath("Tabs/Outliner");
inline constexpr ui::VectorImageKey Details = ui::VectorImageKey::FromPath("Tabs/Details");
inline constexpr ui::VectorImageKey Graph = ui::VectorImageKey::FromPath("Tabs/Graph");
inline constexpr ui::VectorImageKey MessageLog = ui::VectorImageKey::FromPath("Tabs/MessageLog");
// 주 툴바 Settings 메뉴의 그림을 함께 쓴다.
inline constexpr ui::VectorImageKey WorldSettings =
    ui::VectorImageKey::FromPath("Toolbar/WorldSettings");

} // namespace rocks::editor::panel_icons
