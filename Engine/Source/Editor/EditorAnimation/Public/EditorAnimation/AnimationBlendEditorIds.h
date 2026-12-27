#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

// 블렌드 편집기의 셸 등록 이름과 탭 id다(Docs/Design/AnimationBlend 10.2절). 사용자 배치
// 파일(`AssetEditor-AnimationBlendEditor`)과 메뉴 이름(`AssetEditor.AnimationBlendEditor.*`)이
// 가리키므로 바꾸지 않는다. 다른 모듈이 이 편집기의 툴바나 메뉴에 항목을 더할 때 쓴다.
inline constexpr StringView AnimationBlendEditorName = "AnimationBlendEditor";
inline constexpr StringView AnimationBlendGridTab = "AnimationBlendEditor.Grid";
inline constexpr StringView AnimationBlendDetailsTab = "AnimationBlendEditor.Details";
inline constexpr StringView AnimationBlendAssetBrowserTab = "AnimationBlendEditor.AssetBrowser";

// 툴바와 상태 아이콘의 묶음이다.
inline constexpr StringView AnimationBlendEditorToolBarName =
    "AssetEditor.AnimationBlendEditor.ToolBar";
inline constexpr StringView AnimationBlendStatusSection = "BlendStatus";

} // namespace rocks::editor
