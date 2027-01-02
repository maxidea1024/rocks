#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

// 셸 주 메뉴 이름이다(Docs/Design/RocksStrata 25장 STD81 — UE MainFrame.MainMenu.*). 기능 모듈이
// 이 이름으로 묶음·항목을 더한다(EditorShell::Menus()).
//
// 사용 예(기능 모듈 Startup — Edit › Configuration 항목, 31장 세부 13):
//   (void)shell->Menus().AddEntry(owner, ShellEditMenuName, ShellEditConfigurationSection,
//                                 {.kind = MenuEntryKind::Action, .name = "MyPanel", ...});
inline constexpr StringView ShellMainMenuName = "Shell.MainMenu";
inline constexpr StringView ShellFileMenuName = "Shell.MainMenu.File";
inline constexpr StringView ShellEditMenuName = "Shell.MainMenu.Edit";
inline constexpr StringView ShellWindowMenuName = "Shell.MainMenu.Window";
// Tools 막대 메뉴다(Window 뒤·Help 앞 — UE MainFrame.MainMenu.Tools, ScriptRuntime 32.121절
// c2-D5).
inline constexpr StringView ShellToolsMenuName = "Shell.MainMenu.Tools";
// Build 막대 메뉴와 조명 묶음이다(Docs/Design/Ignis 14.16.7절 — UE MainFrame.MainMenu.Build의
// "LevelEditorLighting").
inline constexpr StringView ShellBuildMenuName = "Shell.MainMenu.Build";
inline constexpr StringView ShellLightingQualityMenuName = "Shell.MainMenu.Build.LightingQuality";
inline constexpr StringView ShellBuildLightingSection = "Lighting";
inline constexpr StringView ShellLightingQualitySection = "QualityLevel";
inline constexpr StringView ShellBuildLightingEntry = "BuildLighting";
inline constexpr StringView ShellLightingQualityEntry = "LightingQuality";
inline constexpr StringView ShellPreviewLightingEntry = "PreviewLighting";
inline constexpr StringView ShellFollowEditsEntry = "UpdateWhileEditing";
inline constexpr StringView ShellLightingBarsEntry = "LightingProgressBars";
inline constexpr StringView ShellCancelLightingEntry = "CancelLighting";
// Build 메뉴의 navigation 묶음이다(Docs/Design/Navigation 15.7절 — UE "LevelEditorNavigation").
inline constexpr StringView ShellBuildNavigationSection = "Navigation";
inline constexpr StringView ShellBuildPathsEntry = "BuildPaths";
inline constexpr StringView ShellCancelNavigationEntry = "CancelNavigation";
inline constexpr StringView ShellUpdateNavigationEntry = "UpdateNavigation";
inline constexpr StringView ShellHelpMenuName = "Shell.MainMenu.Help";
// 막대의 Help 항목 이름이다(자리 대상 — 기능 모듈 막대 메뉴는 Before 이것으로 단다, UE
// LevelEditor.MainMenu "Help").
inline constexpr StringView ShellHelpBarEntry = "Help";
// File › Recent Projects 하위 메뉴다(30.4절 8 ST7c3).
inline constexpr StringView ShellRecentProjectsMenuName = "Shell.MainMenu.File.RecentProjects";
// Home 탭이 앞일 때의 막대와 메뉴다(43.4.4절 STD394 — UE HomeScreen.MainMenu). File·Edit에는 레벨
// 항목이 없고 프로젝트·끝내기·설정 묶음은 주 메뉴와 이름이 같다. Help는 ShellHelpMenuName을 함께
// 쓴다. 레벨이 필요 없는 기능만 항목을 더한다.
//
// 사용 예(설정 화면 모듈 — Edit의 Configuration 묶음):
//   (void)shell->Menus().AddEntry(owner, ShellHomeEditMenuName, ShellEditConfigurationSection,
//                                 {.kind = MenuEntryKind::Action, .name = "MyPanel", ...});
inline constexpr StringView ShellHomeMenuName = "Shell.HomeMenu";
inline constexpr StringView ShellHomeFileMenuName = "Shell.HomeMenu.File";
inline constexpr StringView ShellHomeEditMenuName = "Shell.HomeMenu.Edit";
// 셸 묶음 이름이다(자리 대상).
inline constexpr StringView ShellFileProjectSection = "FileProject";
// File의 Open·Save 묶음이다(UE "FileOpen"·"FileSave"). 차례는 Open, Save, Project, Exit다.
inline constexpr StringView ShellFileOpenSection = "FileOpen";
inline constexpr StringView ShellFileSaveSection = "FileSave";
inline constexpr StringView ShellExitSection = "Exit";
inline constexpr StringView ShellEditHistorySection = "EditHistory";
// Edit의 설정 화면 묶음이다(UE Edit "Configuration" — 31장 세부 13). 셸이 기록 묶음 뒤에 올리고
// 설정 화면 모듈이 항목을 더한다.
inline constexpr StringView ShellEditConfigurationSection = "EditConfiguration";
// Window의 패널 묶음이다(UE "Level Editor"·"Log"). 항목은 PanelDesc::menu가 정한다.
inline constexpr StringView ShellWindowPanelsSection = "WindowPanels";
inline constexpr StringView ShellWindowLogSection = "WindowLog";
inline constexpr StringView ShellWindowLayoutSection = "WindowLayout";
inline constexpr StringView ShellHelpAboutSection = "HelpAbout";
// Tools의 Programming 묶음이다(UE "Programming" — 셸이 머리글과 함께 미리 둔다).
inline constexpr StringView ShellToolsProgrammingSection = "Programming";
// Tools의 패널 묶음과 Instrumentation 묶음, 그 안의 Debug 하위 메뉴다. Debug에 명령을 더하려면 이
// 이름에 묶음을 더한다. 패널은 PanelDesc::menu로 놓는다.
inline constexpr StringView ShellToolsPanelsSection = "ToolsPanels";
inline constexpr StringView ShellToolsInstrumentationSection = "Instrumentation";
inline constexpr StringView ShellToolsDebugMenuName = "Shell.MainMenu.Tools.Debug";

// 상태 표시줄 도구 막대 메뉴 이름이다(ScriptRuntime 32.121절 c2-D6 — UE
// LevelEditor.StatusBar.ToolBar). 셸이 상태 글과 진행 영역 사이에 아이콘 툴바로 짓고, 등록부가
// 바뀌면 다음 프레임에 다시 짓는다. 기능 모듈은 이 이름에 묶음·항목을 더한다.
//
// 사용 예(기능 모듈 — UE "Compile" 묶음):
//   (void)shell->Menus().AddEntry(owner, ShellStatusBarToolBarName, ShellStatusBarCompileSection,
//                                 {.kind = MenuEntryKind::Action, .name = "Compile", ...});
inline constexpr StringView ShellStatusBarToolBarName = "Shell.StatusBar.ToolBar";
inline constexpr StringView ShellStatusBarCompileSection = "Compile";

// Output Log 행 메뉴의 끝에 채우는 메뉴다. 채우기 문맥에는 그 창(ui::OutputLog)이 있다. 기능 모듈이
// 고른 줄로 하는 일을 더한다(예: Ask Assistant — Docs/Design/EditorAgent/01-AssistantPanel.ko.md).
//
// 사용 예(동적 묶음 채우기):
//   ui::OutputLog* log = context.Find<ui::OutputLog>();
//   if (log != nullptr && log->HasSelection()) { ... log->SelectedText(lines) ... }
inline constexpr StringView ShellOutputLogContextMenuName = "Shell.OutputLog.ContextMenu";

// 주 툴바 메뉴 이름이다(Docs/Design/RocksStrata 20.11절 STD164 — UE
// LevelEditor.LevelEditorToolBar.*). 왼쪽 툴바(File·Content·Play 묶음)와 오른쪽 설정 툴바, 설정
// 콤보가 여는 메뉴다. 기능 모듈은 이 이름에 묶음·항목을 더한다(등록부가 바뀌면 셸이 다음 프레임에
// 툴바를 다시 짓는다).
//
// 사용 예(기능 모듈 Startup — 설정 콤보 메뉴 항목):
//   (void)shell->Menus().AddEntry(owner, ShellToolBarSettingsMenuName,
//                                 ShellToolBarSettingsMenuSection,
//                                 {.kind = MenuEntryKind::Action, .name = "MySettings", ...});
inline constexpr StringView ShellMainToolBarName = "Shell.MainToolBar";
inline constexpr StringView ShellSettingsToolBarName = "Shell.MainToolBar.Settings";
inline constexpr StringView ShellToolBarSettingsMenuName = "Shell.MainToolBar.Settings.Menu";
// 주 툴바 묶음 이름이다(UE "File"·"Content"·"Play"·"ProjectSettings"·"ProjectSettingsSection").
inline constexpr StringView ShellToolBarFileSection = "File";
// 편집 모드 콤보 자리다(51장 51.6절 — LevelEditor가 채운다. File 다음, Content 앞).
inline constexpr StringView ShellToolBarModesSection = "EditorModes";
inline constexpr StringView ShellToolBarContentSection = "Content";
inline constexpr StringView ShellToolBarPlaySection = "Play";
inline constexpr StringView ShellToolBarSettingsSection = "ProjectSettings";
inline constexpr StringView ShellToolBarSettingsMenuSection = "ProjectSettingsSection";
// Content 묶음 항목 이름이다(UE "AddContent"·"OpenBlueprint"). Add 콤보는 셸이 달고, Sparks 콤보는
// LevelEditor가 Add 뒤에 단다(Docs/Design/RocksStrata 41장 41.6절 1 — 셸 self-test가 이 이름으로
// 찾는다).
inline constexpr StringView ShellToolBarAddContentEntry = "AddContent";
// Modes 묶음의 편집 모드 콤보다(LevelEditor가 단다).
inline constexpr StringView ShellToolBarModesEntry = "EditorModes";
// Play 묶음 끝 Play Options 콤보와 그 메뉴·묶음·항목 이름이다(Docs/Design/RocksStrata 44.4.1 4 —
// UE "PIECombo"·"LevelEditorPlayModes"·"LevelEditorPlayTip"). 기능 모듈은 이 메뉴에 묶음을 더한다.
inline constexpr StringView ShellToolBarPlayOptionsEntry = "PlayOptions";
inline constexpr StringView ShellPlayOptionsMenuName = "Shell.MainToolBar.PlayOptions";
inline constexpr StringView ShellPlayOptionsModesSection = "Modes";
inline constexpr StringView ShellPlayOptionsPlayersSection = "Multiplayer";
inline constexpr StringView ShellPlayOptionsTipSection = "Tip";
inline constexpr StringView ShellPlayOptionsSelectedViewportEntry = "SelectedViewport";
inline constexpr StringView ShellPlayOptionsNewWindowEntry = "NewWindow";
inline constexpr StringView ShellPlayOptionsSimulateEntry = "Simulate";
inline constexpr StringView ShellToolBarSparksEntry = "OpenSparks";
// Tryout 동안 레벨 viewport 툴바의 Settings 콤보가 여는 메뉴와 첫 묶음이다(Docs/Design/RocksStrata
// 53.5d절 — UE CreatePIESettingsSubmenu). LevelEditor가 등록하고 기능 모듈이 묶음을 더한다(음량 —
// EditorAudio, Advanced Settings — SettingsEditor). 채우기 문맥에는 LevelEditorMenuContext가 있다.
inline constexpr StringView ShellTryoutViewportSettingsMenuName =
    "LevelEditor.TryoutViewportToolbar.Settings";
inline constexpr StringView ShellTryoutViewportSettingsSection = "Settings";

// 주 툴바 Add 콤보가 여는 메뉴와 셸 묶음·항목 이름이다(Docs/Design/RocksStrata 36장 36.3절 16 — UE
// LevelEditor.LevelEditorToolBar.AddQuickMenu·"Content"). 기능 모듈은 이 메뉴에 묶음을 더한다(배치
// — LevelEditor). 채우기 문맥에는 LevelEditorMenuContext가 있다.
inline constexpr StringView ShellAddQuickMenuName = "Shell.MainToolBar.AddQuickMenu";
inline constexpr StringView ShellAddGetContentSection = "GetContent";
inline constexpr StringView ShellAddImportContentEntry = "ImportContent";
// LevelEditor가 Add 메뉴에 더하는 배치 묶음 이름이다(36장 36.3절 17 — 자리 대상·self-test).
inline constexpr StringView ShellAddPlaceActorsSection = "PlaceActors";
inline constexpr StringView ShellAddRecentSection = "Recent";

} // namespace rocks::editor
