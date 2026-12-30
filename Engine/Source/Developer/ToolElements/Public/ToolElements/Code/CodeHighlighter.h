#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <ToolElements/Code/CodeChange.h>
#include <ToolElements/Code/CodeToken.h>

namespace rocks::ui {

class CodeDocument;
class CodeTokenizer;

// Update 한 번이 나누는 글자의 한도다(줄마다 조금씩 더 센다).
inline constexpr usize CodeHighlightBytesPerUpdate = 256 * 1024;

// 줄마다의 시작 state를 들고, 편집 뒤 바뀐 줄부터 state가 같아질 때까지만 다시 나눈다
// (Docs/Design/UiToolkit 53.13.3절). 문서가 바뀔 때마다 OnChanged를 부르고, 프레임마다 Update를
// 부른다. 아직 차례가 오지 않은 줄도 Tokenize는 지금 아는 state로 답한다.
//
// 사용 예:
//   CodeHighlighter highlighter(allocator, document);
//   (void)highlighter.SetTokenizer(tokenizer);
//   document.SetOnChanged(... highlighter.OnChanged(change) ...);
//   while (highlighter.IsPending()) (void)highlighter.Update();
//   (void)highlighter.Tokenize(line, tokens);
class ROCKS_TOOLELEMENTS_API CodeHighlighter {
public:
    // document는 이것보다 오래 살아야 한다.
    CodeHighlighter(Allocator& allocator, const CodeDocument& document) noexcept;
    ~CodeHighlighter() noexcept;

    // 토큰기를 바꾸고 모든 줄을 다시 나누게 한다. 비우면 강조하지 않는다. 실패하면 전과 같다.
    Result<void> SetTokenizer(SharedPtr<const CodeTokenizer> tokenizer) noexcept;
    const CodeTokenizer* Tokenizer() const noexcept;

    // 할당에 실패하면 모든 줄을 다시 나눈다(다음 Update가 다시 잡는다).
    void OnChanged(const CodeChange& change) noexcept;
    bool IsPending() const noexcept;
    // 차례가 된 줄을 byteBudget만큼 나눈다. 오류(할당 실패)면 남은 줄은 그대로 기다린다.
    Result<void> Update(usize byteBudget = CodeHighlightBytesPerUpdate) noexcept;

    // line의 지금 시작 state다. 값이 달라졌으면 그 줄을 다시 칠한다.
    uint32 StateAt(usize line) const noexcept;
    // line의 조각을 out에 쓴다(먼저 비운다). 토큰기가 없으면 조각 하나다.
    Result<void> Tokenize(usize line, Array<CodeToken>& out) const noexcept;
    // 문서의 줄 대신 text를 line의 시작 state로 나눈다(IME 조합 중인 줄).
    Result<void> TokenizeText(usize line, StringView text, Array<CodeToken>& out) const noexcept;

    // Update가 지금까지 나눈 줄 수다(증분 갱신 시험).
    uint64 UpdatedLineCount() const noexcept;

private:
    struct LineState {
        uint32 state = 0;
        bool dirty = true;
    };

    Result<void> ResetStates() noexcept;
    // 조각을 구해 out에 쓰고 끝 state를 돌려준다. 토큰기가 잘못 나눈 줄은 조각 하나로 둔다.
    Result<uint32> Run(StringView text, uint32 state, Array<CodeToken>& out) const noexcept;

    Allocator& allocator_;
    const CodeDocument& document_;
    SharedPtr<const CodeTokenizer> tokenizer_;
    Array<LineState> lines_;
    Array<CodeToken> scratch_;
    // 이 앞의 줄은 모두 끝났다.
    usize firstDirty_ = 0;
    // 마지막 Update 뒤 줄 수가 바뀐 편집이 옮긴 원소 수다.
    usize moved_ = 0;
    uint64 updatedLines_ = 0;
    bool resetNeeded_ = false;
    mutable bool warned_ = false;
};

} // namespace rocks::ui
