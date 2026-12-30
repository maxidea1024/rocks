#pragma once

#include "../GalleryGrid.h"

#include <Core/Memory/UniquePtr.h>
#include <ToolElements/Code/CodeEditor.h>

// 코드 탭이다(Docs/Design/UiToolkit 53.13.7절). 행: 보통 편집기, 진단이 달린 읽기 전용 편집기, 밝은
// 바탕의 편집기, 10만 줄 문서.
namespace rocks::ui::gallery {

struct CodePage {
    static constexpr usize DiagnosticCount = 3;
    static constexpr usize LargeLineCount = 100000;

    SharedPtr<Element> root;
    UniquePtr<GalleryGrid> grid;
    SharedPtr<CodeEditor> editor;
    SharedPtr<CodeEditor> diagnostics;
    SharedPtr<CodeEditor> light;
    // "float Value0(float x) { ... }"처럼 번호를 단 LargeLineCount줄이다.
    SharedPtr<CodeEditor> large;
};

Result<CodePage> BuildCodePage(GalleryContext& context) noexcept;

} // namespace rocks::ui::gallery
