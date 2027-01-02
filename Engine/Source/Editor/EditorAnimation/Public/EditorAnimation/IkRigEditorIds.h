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

// 툴바와 그 묶음이다.
inline constexpr StringView IkRigEditorToolBarName = "AssetEditor.IkRigEditor.ToolBar";
inline constexpr StringView IkRigSetupSection = "RigSetup";

} // namespace rocks::editor
