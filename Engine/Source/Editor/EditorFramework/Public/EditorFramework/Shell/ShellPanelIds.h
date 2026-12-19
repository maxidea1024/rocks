#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

// 셸이 등록하는 패널 ID와 기본 배치 자리다(Docs/Design/RocksStrata 20.12절 STD168 — 레벨 viewport는
// LevelEditor가 등록한다, 37.12절 5). 기능 모듈이 닫힌 자리(PanelPlacement — UE 기본 배치의
// ClosedTab)를 셸 패널 옆으로 정할 때 쓴다.
//
// 사용 예(Asset Browser — UE Content Browser 1은 뷰포트 아래 묶음):
//   .placement = {.relativeTo = ShellViewportPanelId, .side = ui::DockSide::Bottom,
//                 .share = ShellBottomPanelShare},
//   .openOnRegister = false,

// 레벨 viewport 패널이다(UE LevelEditorViewport "Viewport 1" — LevelEditor LevelViewportPanel).
inline constexpr StringView ShellViewportPanelId = "LevelViewport";
// Output Log 패널이다(UE OutputLog — 뷰포트 아래 묶음의 닫힌 자리).
inline constexpr StringView ShellOutputLogPanelId = "OutputLog";
// Message Log 패널이다(UE MessageLog — Output Log와 같은 닫힌 자리, ScriptRuntime 32.126절 d3-D5).
inline constexpr StringView ShellMessageLogPanelId = "MessageLog";
// World Settings 패널이다(UE WorldSettingsTab — Inspector 모듈이 등록하고 아웃라이너 World 줄·
// 주 툴바 Settings 메뉴가 연다, Docs/Design/RocksStrata 41.3절 3·41.4절 3).
inline constexpr StringView ShellWorldSettingsPanelId = "WorldSettings";
// 뷰포트 아래 묶음의 몫이다(UE SLevelEditor 기본 배치 위 0.75 : 아래 0.4 → 0.4 / 1.15).
inline constexpr float ShellBottomPanelShare = 0.35f;

} // namespace rocks::editor
