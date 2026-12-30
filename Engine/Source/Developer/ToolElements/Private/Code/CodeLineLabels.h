#pragma once

#include "CodeLineLabel.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <ToolElements/Code/CodeChange.h>
#include <ToolElements/Code/CodeToken.h>
#include <UiCore/Styles/CodeEditorStyle.h>

namespace rocks::ui {

class CodeDocument;
class CodeHighlighter;
class TextShaper;

// 보이는 줄만 셰이핑해 들고 있는다(Docs/Design/UiToolkit 53.13.4절). 스크롤해도 남는 줄은 그대로
// 쓰고, 편집하면 바뀐 줄만 다시 셰이핑한다. 색만 바뀌면 셰이핑하지 않고 다시 칠한다. 레이블은
// 요소 트리에 넣지 않으므로 쓰는 쪽이 놓고 그린다.
//
// 사용 예(배치할 때마다):
//   labels.BeginUse();
//   for (usize line = first; line < last; ++line) { (void)labels.Ensure(line); }
//   labels.EndUse();                         // 쓰지 않은 레이블은 다음에 다시 쓴다
//   if (const CodeLineLabel* shown = labels.Find(line)) { ... }
class CodeLineLabels {
public:
    // 참조로 받은 것들은 이것보다 오래 살아야 한다.
    CodeLineLabels(Allocator& allocator, const CodeDocument& document,
                   const CodeHighlighter& highlighter, const CodeEditorStyle& style,
                   SharedPtr<TextShaper> shaper) noexcept;
    ~CodeLineLabels() noexcept;

    // 글꼴이나 탭 폭이 바뀌었다. 모든 줄을 다시 셰이핑한다. lineHeight는 빈 줄에 쓴다.
    void SetFont(float fontSize, float lineHeight, uint32 tabWidth) noexcept;
    // 색이나 토큰기가 바뀌었다. 모든 줄을 다시 칠한다.
    void Recolor() noexcept;
    void OnChanged(const CodeChange& change) noexcept;
    // line을 문서 글 대신 text로 보인다(IME 조합). text는 ClearPreview까지 살아 있어야 하고,
    // 바뀔 때마다 다시 부른다.
    void SetPreview(usize line, const String& text) noexcept;
    void ClearPreview() noexcept;

    void BeginUse() noexcept;
    // line을 최신으로 맞춰 돌려준다. 셰이핑하지 못하면 null이고 이유를 로그에 남긴다. 다음
    // EndUse까지 유효하다.
    const CodeLineLabel* Ensure(usize line) noexcept;
    void EndUse() noexcept;
    // 마지막으로 맞춘 그대로다. 없거나 낡았으면 null이다.
    const CodeLineLabel* Find(usize line) const noexcept;

    Span<const UniquePtr<CodeLineLabel>> Items() const noexcept;
    // 들고 있는 줄 가운데 가장 넓은 폭이다.
    float Widest() const noexcept;

private:
    CodeLineLabel* FindItem(usize line) const noexcept;
    // 비어 있는 항목을 찾거나 만든다.
    CodeLineLabel* Acquire() noexcept;
    Result<void> Shape(CodeLineLabel& item) noexcept;
    Result<void> Color(CodeLineLabel& item) noexcept;
    StringView LineText(usize line) const noexcept;

    Allocator& allocator_;
    const CodeDocument& document_;
    const CodeHighlighter& highlighter_;
    const CodeEditorStyle& style_;
    SharedPtr<TextShaper> shaper_;
    Array<UniquePtr<CodeLineLabel>> items_;
    Array<CodeToken> tokens_;
    const String* preview_ = nullptr;
    usize previewLine_ = 0;
    float fontSize_ = 0;
    float lineHeight_ = 0;
    uint32 tabWidth_ = 1;
    bool warned_ = false;
};

} // namespace rocks::ui
