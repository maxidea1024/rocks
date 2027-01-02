#pragma once

#include <Base/Guid.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 셸 명령 셋 이름이다(Docs/Design/RocksStrata 26장 STD85 — UE GenericCommands·MainFrame). 셸 모듈이
// 시작할 때 등록한다. 패널은 같은 명령이면 Generic 정의를 자기 범위 명령 목록에 매핑한다.
inline constexpr StringView GenericCommandSetName = "Strata.Generic";
inline constexpr StringView MainFrameCommandSetName = "Strata.MainFrame";
// 에셋 창 명령 셋 이름이다(Docs/Design/RocksStrata 33.10절 8 — UE FAssetEditorCommonCommands).
inline constexpr StringView AssetEditorCommandSetName = "Strata.AssetEditor";

// 명령 id 영역이다(STD86 — GUID 앞 절반, "STRAGENR"·"STRAMAIN"). 사용자 단축키 파일이 id로
// 가리키므로 바꾸지 않는다. Asset Editor 영역은 "STRAASED"다.
inline constexpr uint64 GenericCommandDomain = 0x5354524147454E52ull;
inline constexpr uint64 MainFrameCommandDomain = 0x535452414D41494Eull;
inline constexpr uint64 AssetEditorCommandDomain = 0x5354524141534544ull;

// Strata.Generic 명령이다(UE FGenericCommands).
inline constexpr Guid GenericUndoCommand{GenericCommandDomain, 1};
inline constexpr Guid GenericRedoCommand{GenericCommandDomain, 2};
inline constexpr Guid GenericRenameCommand{GenericCommandDomain, 3};
inline constexpr Guid GenericDeleteCommand{GenericCommandDomain, 4};
inline constexpr Guid GenericDuplicateCommand{GenericCommandDomain, 5};
// 편집 명령이다(UE FGenericCommands Cut·Copy·Paste·SelectAll — Docs/Design/NodeGraph 11.4.8절
// GD-V61).
inline constexpr Guid GenericCutCommand{GenericCommandDomain, 6};
inline constexpr Guid GenericCopyCommand{GenericCommandDomain, 7};
inline constexpr Guid GenericPasteCommand{GenericCommandDomain, 8};
inline constexpr Guid GenericSelectAllCommand{GenericCommandDomain, 9};

// Strata.MainFrame 명령이다(UE FMainFrameCommands).
inline constexpr Guid MainFrameSaveLevelCommand{MainFrameCommandDomain, 1};
// Element Tree 패널을 연다(UE FMainFrameCommands::OpenWidgetReflector — RocksStrata 28장 STD105).
inline constexpr Guid MainFrameOpenElementTreeCommand{MainFrameCommandDomain, 2};
// 상태 표시줄 서랍을 열고 닫는다(UE FStatusBarCommands::OpenContentBrowserDrawer·
// OpenOutputLogDrawer — RocksStrata 20.10절 STD163).
inline constexpr Guid MainFrameContentDrawerCommand{MainFrameCommandDomain, 3};
inline constexpr Guid MainFrameOutputLogDrawerCommand{MainFrameCommandDomain, 4};
// File › Open Level...이다(UE FGlobalEditorCommonCommands::OpenLevel — RocksStrata 33.13절 4).
inline constexpr Guid MainFrameOpenLevelCommand{MainFrameCommandDomain, 5};
// File › New Level...이다(UE FLevelEditorCommands::NewLevel — RocksStrata 38장 세부 4).
inline constexpr Guid MainFrameNewLevelCommand{MainFrameCommandDomain, 6};
// 콘솔 입력 → Output Log 서랍 → 닫기를 차례로 돈다(UE FGlobalEditorCommonCommands::
// OpenConsoleCommandBox — RocksStrata 44.4.3 2).
inline constexpr Guid MainFrameConsoleCommand{MainFrameCommandDomain, 7};
// 창 오른쪽의 옆 칸을 열고 닫는다(RocksStrata 20.13절 8).
inline constexpr Guid MainFrameSidePanelCommand{MainFrameCommandDomain, 8};
// 커서 밑의 것이 무엇인지 묻는다(RocksStrata 20.13절 9).
inline constexpr Guid MainFrameExplainCommand{MainFrameCommandDomain, 9};
// File › Save All과 Choose Files to Save...다(UE FMainFrameCommands::SaveAll·ChooseFilesToSave).
inline constexpr Guid MainFrameSaveAllCommand{MainFrameCommandDomain, 10};
inline constexpr Guid MainFrameChooseFilesToSaveCommand{MainFrameCommandDomain, 11};
// Edit › Configuration의 Keyboard Shortcuts...다.
inline constexpr Guid MainFrameKeyboardShortcutsCommand{MainFrameCommandDomain, 12};
// Window › Enable Fullscreen이다(UE FMainFrameCommands::ToggleFullscreen).
inline constexpr Guid MainFrameToggleFullscreenCommand{MainFrameCommandDomain, 13};

// Strata.AssetEditor 명령이다(UE FAssetEditorCommonCommands::SaveAsset — 창의 에셋을 저장한다).
inline constexpr Guid AssetEditorSaveCommand{AssetEditorCommandDomain, 1};
// 창의 에셋을 주 창 Asset Browser에서 고른다(UE FGlobalEditorCommonCommands::FindInContentBrowser
// "Browse to Asset" — RocksStrata 26장 26.5절 7, MaterialEditor 5.7절).
inline constexpr Guid AssetEditorFindInAssetBrowserCommand{AssetEditorCommandDomain, 2};
// 에셋 창을 닫는다(UE FTabCommands::CloseMajorTab — UE는 에셋 편집기가 메이저 탭이다).
inline constexpr Guid AssetEditorCloseCommand{AssetEditorCommandDomain, 3};

// Tryout 명령 셋 이름이다(Docs/Design/RocksStrata 35.13절 1 — UE FPlayWorldCommands).
inline constexpr StringView PlayWorldCommandSetName = "Strata.PlayWorld";
// Play World 명령 id 영역이다("STRAPLAY" — 사용자 단축키 파일이 id로 가리키므로 바꾸지 않는다).
inline constexpr uint64 PlayWorldCommandDomain = 0x53545241504C4159ull;
// 열린 레벨로 Tryout을 시작한다(UE FPlayWorldCommands::RepeatLastPlay — "Play", Alt+P).
inline constexpr Guid PlayWorldPlayCommand{PlayWorldCommandDomain, 1};
// Tryout 세션을 끝낸다(UE FPlayWorldCommands::StopPlaySession — Esc).
inline constexpr Guid PlayWorldStopCommand{PlayWorldCommandDomain, 2};
// pause면 이어 하고 아니면 pause한다(UE TogglePlayPauseOfPlaySession — Pause 키, 35.14절 2).
inline constexpr Guid PlayWorldTogglePauseCommand{PlayWorldCommandDomain, 3};
// Tryout을 pause·이어 하기·한 프레임 진행한다(UE PausePlaySession·ResumePlaySession·
// SingleFrameAdvance — 키 없음).
inline constexpr Guid PlayWorldPauseCommand{PlayWorldCommandDomain, 4};
inline constexpr Guid PlayWorldResumeCommand{PlayWorldCommandDomain, 5};
inline constexpr Guid PlayWorldSkipCommand{PlayWorldCommandDomain, 6};
// 게임 화면이 잡은 마우스와 키보드를 에디터에 돌려준다(UE GetMouseControl — Shift+F1).
inline constexpr Guid PlayWorldMouseControlCommand{PlayWorldCommandDomain, 7};
// Play 방식을 고르고 시작한다(UE PlayInViewport·PlayInEditorFloating — 키 없음). 고른 방식은 다음
// Play부터 쓴다.
inline constexpr Guid PlayWorldPlayInViewportCommand{PlayWorldCommandDomain, 8};
inline constexpr Guid PlayWorldPlayInNewWindowCommand{PlayWorldCommandDomain, 9};
// 도는 게임의 조종을 놓거나 다시 잡는다(UE PossessEjectPlayer — F8, RocksStrata 54.5절).
inline constexpr Guid PlayWorldPossessEjectCommand{PlayWorldCommandDomain, 10};
// 조종을 놓은 화면으로 시작한다. 이미 돌고 있으면 조종을 놓는다(UE Simulate — Alt+S, RocksStrata
// 54.6절).
inline constexpr Guid PlayWorldSimulateCommand{PlayWorldCommandDomain, 11};

// Sparks 명령 셋 이름이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.121절 c2-D4 — UE Live Coding
// 명령 자리).
inline constexpr StringView SparksCommandSetName = "Strata.Sparks";
// Sparks 명령 id 영역이다("STRASPRK" — 사용자 단축키 파일이 id로 가리키므로 바꾸지 않는다).
inline constexpr uint64 SparksCommandDomain = 0x535452415350524Bull;
// 프로젝트의 Sparks 스크립트를 지금 compile한다("Compile Sparks Scripts", Ctrl+Alt+F11).
inline constexpr Guid SparksCompileScriptsCommand{SparksCommandDomain, 1};

} // namespace rocks::editor
