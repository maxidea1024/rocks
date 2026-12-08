#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

// Asset Browser 모듈 이름이다(호스트 기능 모듈 목록 — Docs/Design/RocksStrata 22장 STD46).
inline constexpr StringView AssetBrowserModuleName = "AssetBrowser";
// Asset Browser 패널 ID다(배치 저장·다른 패널의 PanelPlacement::relativeTo — 표시 이름과 분리).
inline constexpr StringView AssetBrowserPanelId = "AssetBrowser";

} // namespace rocks::editor
