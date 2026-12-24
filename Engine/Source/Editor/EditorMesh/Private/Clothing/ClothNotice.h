#pragma once

#include <Core/Memory/Allocator.h>
#include <Localization/Text.h>

namespace rocks::editor {

class AssetEditorWindow;

// 천 편집이 되지 않은 까닭을 에디터 알림으로 띄운다(Docs/Design/MeshEditor 12.2절 MXD27 — 실패
// 표시, 5초, Output Log 링크). window가 null이면 아무것도 하지 않는다. 로그는 부른 쪽이 남긴다.
//
// 사용 예:
//   ShowClothNotice(allocator_, window_, Text(EditFailedText));
void ShowClothNotice(Allocator& allocator, AssetEditorWindow* window, Text&& text) noexcept;

} // namespace rocks::editor
