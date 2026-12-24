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

// 실패가 아닌 사정을 같은 자리에 알린다(표시 아이콘 없음, 5초). showLog면 Output Log 링크를 단다.
//
// 사용 예:
//   ShowClothInfo(allocator_, window_, Text(CopyNoneText), false);
void ShowClothInfo(Allocator& allocator, AssetEditorWindow* window, Text&& text,
                   bool showLog) noexcept;

} // namespace rocks::editor
