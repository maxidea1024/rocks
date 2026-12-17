#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

// 머티리얼 편집기의 셸 등록 이름과 탭 id다(Docs/Design/MaterialEditor 5.8절). 사용자 배치 파일
// (`AssetEditor-MaterialEditor`)과 메뉴 이름(`AssetEditor.MaterialEditor.*`)이 가리키므로 바꾸지
// 않는다. 다른 모듈이 이 편집기의 툴바·메뉴에 항목을 더할 때 쓴다.
//
// 사용 예(열린 창이 머티리얼 편집기인지 본다):
//   if (assetEditors.FindEditorName(asset) == MaterialEditorName) { … }
inline constexpr StringView MaterialEditorName = "MaterialEditor";
inline constexpr StringView MaterialEditorViewportTab = "MaterialEditor.Viewport";
inline constexpr StringView MaterialEditorDetailsTab = "MaterialEditor.Details";
inline constexpr StringView MaterialEditorGraphTab = "MaterialEditor.Graph";

} // namespace rocks::editor
