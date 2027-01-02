#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class CommandList;
class TextShaper;
class ToolBarBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class TextureEditorPreferences;
class TexturePreviewPanel;

// 툴바를 채울 창의 재료다(showsReimport 밖은 모두 필수). preferences는 툴바보다 오래 산다.
struct TextureEditorToolBarTarget {
    SharedPtr<TexturePreviewPanel> panel{};
    SharedPtr<ui::CommandList> commands{};
    SharedPtr<ui::TextShaper> shaper{};
    TextureEditorPreferences* preferences = nullptr;
    // Reimport 단추를 둔다(원본 파일에서 만드는 텍스처).
    bool showsReimport = false;
};

// 텍스처 편집기 툴바의 칸을 더한다(Docs/Design/TextureEditor.ko.md 3장 2 — 차례·폭은 UE
// FTextureEditorToolkit::FillToolbar): Reimport | R G B A | Mip, Exposure Bias | Slice | Face |
// Zoom | 오른쪽 끝의 View Settings. 텍스처에 없는 칸은 만들지 않는다(노출은 HDR 형식, 층은
// 배열·volume, 면은 cube). mip이 하나면 Mip 칸은 꺼진다. 텍스처가 바뀌면 화면의 SetOnInfoChanged가
// 알리고 부르는 쪽이 툴바를 다시 짓는다. 그 밖의 상태는 칸이 프레임마다 따른다. 칸은 화면을 약하게
// 가리킨다. 오류: 재료가 모자람 InvalidArgument.
Result<void> AppendTextureEditorToolBar(ui::ToolBarBuilder& bar, Allocator& allocator,
                                        const TextureEditorToolBarTarget& target) noexcept;

} // namespace rocks::editor
