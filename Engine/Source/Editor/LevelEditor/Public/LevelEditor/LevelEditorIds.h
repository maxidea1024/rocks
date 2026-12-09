#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

// LevelEditor 모듈 이름이다(호스트 기능 모듈 목록 — Docs/Design/RocksStrata 24장 STD63).
inline constexpr StringView LevelEditorModuleName = "LevelEditor";
// Outliner 패널 ID다(배치 저장·다른 패널의 PanelPlacement::relativeTo — 표시 이름과 분리).
inline constexpr StringView OutlinerPanelId = "Outliner";
// Outliner 문맥 메뉴 이름이다(메뉴 등록부 — Docs/Design/RocksStrata 25장 STD82, UE
// LevelEditor.LevelEditorSceneOutliner.ContextMenu). 다른 모듈이 이 이름에 묶음·항목을 더한다.
inline constexpr StringView OutlinerContextMenuName = "LevelEditor.Outliner.ContextMenu";

} // namespace rocks::editor
