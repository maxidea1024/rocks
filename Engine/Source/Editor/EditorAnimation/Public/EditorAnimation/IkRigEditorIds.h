#pragma once

#include <Base/Guid.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// IK Rig 편집기의 셸 등록 이름과 탭, 명령 id다(Docs/Design/IkRig 6.6절). 사용자 배치 파일
// (`AssetEditor-IkRigEditor`)과 단축키 파일, 메뉴 이름이 가리키므로 바꾸지 않는다. 다른 모듈이 이
// 편집기의 툴바나 메뉴에 항목을 더할 때 쓴다.
inline constexpr StringView IkRigEditorName = "IkRigEditor";
inline constexpr StringView IkRigDetailsTab = "IkRigEditor.Details";
inline constexpr StringView IkRigOutputLogTab = "IkRigEditor.OutputLog";
inline constexpr StringView IkRigViewportTab = "IkRigEditor.Viewport";
inline constexpr StringView IkRigPreviewSceneTab = "IkRigEditor.PreviewScene";
inline constexpr StringView IkRigAssetBrowserTab = "IkRigEditor.AssetBrowser";
inline constexpr StringView IkRigHierarchyTab = "IkRigEditor.Hierarchy";
inline constexpr StringView IkRigSolverStackTab = "IkRigEditor.SolverStack";
inline constexpr StringView IkRigRetargetingTab = "IkRigEditor.Retargeting";

// 명령 셋이다(부모는 공용 편집 셋).
inline constexpr StringView IkRigEditorCommandSetName = "Strata.IkRigEditor";
// 명령 id 영역이다("IKRIGEDT"). 재생과 스켈레톤 보기의 명령도 이 영역을 쓴다.
inline constexpr uint64 IkRigEditorCommandDomain = 0x494b524947454454ull;
// 재생을 멈추고 모든 목표를 처음 자리로 돌린다.
inline constexpr Guid IkRigResetCommand{IkRigEditorCommandDomain, 1};
// 아는 뼈대와 견주어 리타깃 사슬을 만든다.
inline constexpr Guid IkRigAutoChainsCommand{IkRigEditorCommandDomain, 2};
// 아는 뼈대와 견주어 손과 발의 전신 IK를 만든다.
inline constexpr Guid IkRigAutoIkCommand{IkRigEditorCommandDomain, 3};
// 세부 창에 에셋의 설정을 보인다.
inline constexpr Guid IkRigAssetSettingsCommand{IkRigEditorCommandDomain, 4};

// Hierarchy 탭의 명령이다. 61 앞의 번호는 재생과 스켈레톤 보기의 것이다. 지우기와 이름 바꾸기는
// 공용 편집 셋의 명령을 쓴다.
//
// 고른 본마다 목표를 만든다.
inline constexpr Guid IkRigNewGoalCommand{IkRigEditorCommandDomain, 61};
// 고른 목표를 고른 솔버에 잇거나 푼다.
inline constexpr Guid IkRigConnectGoalCommand{IkRigEditorCommandDomain, 62};
inline constexpr Guid IkRigDisconnectGoalCommand{IkRigEditorCommandDomain, 63};
// 고른 본을 고른 솔버의 시작 본이나 끝 본으로 한다.
inline constexpr Guid IkRigSetStartBoneCommand{IkRigEditorCommandDomain, 64};
inline constexpr Guid IkRigSetEndBoneCommand{IkRigEditorCommandDomain, 65};
// 고른 솔버에 고른 본의 설정을 더하거나 지운다.
inline constexpr Guid IkRigAddBoneSettingsCommand{IkRigEditorCommandDomain, 66};
inline constexpr Guid IkRigRemoveBoneSettingsCommand{IkRigEditorCommandDomain, 67};
// 고른 본을 모든 솔버에서 빼거나 다시 넣는다.
inline constexpr Guid IkRigExcludeBoneCommand{IkRigEditorCommandDomain, 68};
inline constexpr Guid IkRigIncludeBoneCommand{IkRigEditorCommandDomain, 69};
// 고른 본에서 리타깃 사슬을 만든다.
inline constexpr Guid IkRigNewChainCommand{IkRigEditorCommandDomain, 70};
inline constexpr Guid IkRigSetPelvisCommand{IkRigEditorCommandDomain, 71};
inline constexpr Guid IkRigClearPelvisCommand{IkRigEditorCommandDomain, 72};
// 미리 보기 메시의 본을 다시 읽는다.
inline constexpr Guid IkRigRefreshHierarchyCommand{IkRigEditorCommandDomain, 73};

// 툴바와 그 묶음이다.
inline constexpr StringView IkRigEditorToolBarName = "AssetEditor.IkRigEditor.ToolBar";
inline constexpr StringView IkRigSetupSection = "RigSetup";

} // namespace rocks::editor
