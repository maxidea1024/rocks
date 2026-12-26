#pragma once

#include <Core/Result.h>

namespace rocks::ui {

class MenuBuilder;
class ToolBarBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class EditorPreviewViewport;

// 미리보기 툴바의 프로필 메뉴를 더한다(Docs/Design/RocksStrata 48.10절 — UE
// CreateAssetViewerProfileSubmenu): 프로필 고르기, 배경·바닥·후처리, 설정 탭 열기. 단추의 설명이
// 지금 프로필을 말한다. viewport는 툴바보다 오래 산다.
//
// 사용 예(툴바 동적 묶음):
//   AppendPreviewSceneCombo(bar, *context->viewport);
void AppendPreviewSceneCombo(ui::ToolBarBuilder& bar, EditorPreviewViewport& viewport) noexcept;

// 그 단추가 펼치는 메뉴를 채운다(시험도 쓴다).
Result<void> FillPreviewSceneMenu(ui::MenuBuilder& menu, EditorPreviewViewport& viewport) noexcept;

} // namespace rocks::editor
