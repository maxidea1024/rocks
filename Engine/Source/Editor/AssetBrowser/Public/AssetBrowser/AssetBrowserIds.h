#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

// Asset Browser 모듈 이름이다(호스트 기능 모듈 목록 — Docs/Design/RocksStrata 22장 STD46).
inline constexpr StringView AssetBrowserModuleName = "AssetBrowser";
// Asset Browser 패널 ID다(배치 저장·다른 패널의 PanelPlacement::relativeTo — 표시 이름과 분리).
inline constexpr StringView AssetBrowserPanelId = "AssetBrowser";
// Asset Browser 문맥 메뉴 이름이다(메뉴 등록부 — Docs/Design/RocksStrata 25장 STD82, UE
// ContentBrowser.AssetContextMenu·ContentBrowser.AddNewContextMenu). 항목(카드·행) 메뉴와 빈 자리
// 메뉴다. 다른 모듈이 이 이름에 묶음·항목을 더한다.
inline constexpr StringView AssetBrowserItemContextMenuName = "AssetBrowser.ItemContextMenu";
inline constexpr StringView AssetBrowserAreaContextMenuName = "AssetBrowser.AreaContextMenu";
// Add 단추 메뉴다(Docs/Design/RocksStrata 33.12절 4 — UE ContentBrowser.AddNewContextMenu). 빈
// 자리 메뉴가 이것을 부모로 물려받는다. 묶음은 Folder·GetContent·NewBasicAsset·NewAdvancedAsset
// 차례다.
inline constexpr StringView AssetBrowserAddNewContextMenuName = "AssetBrowser.AddNewContextMenu";

} // namespace rocks::editor
