#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class CommandList;
class TextShaper;
class ToolBarBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class TexturePreviewPanel;

// 툴바를 채울 창의 재료다(모두 필수).
struct TextureEditorToolBarTarget {
    SharedPtr<TexturePreviewPanel> panel{};
    SharedPtr<ui::CommandList> commands{};
    SharedPtr<ui::TextShaper> shaper{};
};

// 텍스처 편집기 툴바의 칸을 더한다(Docs/Design/TextureEditor.ko.md 3장 2): R G B A | Mip |
// Exposure | Slice | Face | View. 텍스처에 없는 칸은 만들지 않는다(노출은 HDR 형식, 층은 배열·
// volume, 면은 cube — 텍스처가 준비되기 전에는 채널과 View만 선다). 칸이 바뀌면 화면의
// SetOnToolsChanged·SetOnInfoChanged가 알리고 부르는 쪽이 툴바를 다시 짓는다. 칸은 화면을 약하게
// 가리킨다. 오류: 재료가 모자람 InvalidArgument.
Result<void> AppendTextureEditorToolBar(ui::ToolBarBuilder& bar, Allocator& allocator,
                                        const TextureEditorToolBarTarget& target) noexcept;

} // namespace rocks::editor
