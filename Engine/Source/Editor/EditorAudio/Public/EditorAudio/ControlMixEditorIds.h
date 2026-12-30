#pragma once

#include <Base/Guid.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 컨트롤 믹스 편집기의 셸 등록 이름과 명령 id다(Docs/Design/AudioSystem 3.60c.4절). 사용자 단축키
// 파일이 가리키므로 바꾸지 않는다. 다른 모듈이 이 편집기의 툴바에 항목을 더할 때 쓴다.
inline constexpr StringView ControlMixEditorName = "ControlMixEditor";

inline constexpr StringView ControlMixEditorCommandSetName = "Strata.ControlMixEditor";
// 명령 id 영역이다("CTRLMIXE").
inline constexpr uint64 ControlMixEditorCommandDomain = 0x4354524c4d495845ull;
inline constexpr Guid ControlMixEditorActivateCommand{ControlMixEditorCommandDomain, 1};
inline constexpr Guid ControlMixEditorDeactivateCommand{ControlMixEditorCommandDomain, 2};
inline constexpr Guid ControlMixEditorDeactivateAllCommand{ControlMixEditorCommandDomain, 3};
inline constexpr Guid ControlMixEditorSoloCommand{ControlMixEditorCommandDomain, 4};
inline constexpr Guid ControlMixEditorSaveProfileCommand{ControlMixEditorCommandDomain, 5};
inline constexpr Guid ControlMixEditorLoadProfileCommand{ControlMixEditorCommandDomain, 6};

inline constexpr StringView ControlMixEditorToolBarName = "AssetEditor.ControlMixEditor.ToolBar";
inline constexpr StringView ControlMixEditorMixSection = "Mix";
inline constexpr StringView ControlMixEditorProfileSection = "Profile";

} // namespace rocks::editor
