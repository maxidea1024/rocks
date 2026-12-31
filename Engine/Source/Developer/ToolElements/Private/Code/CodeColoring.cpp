#include <ToolElements/Code/CodeColoring.h>

#include "CodeSyntaxColor.h"

#include <ToolElements/Code/CodeTokenizer.h>

namespace rocks::ui {

Result<void> ColorizeCode(const CodeTokenizer& tokenizer, StringView code,
                          const CodeSyntaxColors& colors, Array<RichTextColorRange>& out) noexcept {
    Array<CodeToken> tokens(out.GetAllocator());
    uint32 state = 0;
    // 한 줄이 아주 길 수도 있어 줄이 아니라 글을 자른다.
    code = code.LeftBytesAtCodePoint(CodeColoringByteLimit);
    const usize limit = code.ByteCount();
    for (usize begin = 0; begin < limit;) {
        usize end = begin;
        while (end < limit && code.Data()[end] != '\n') {
            ++end;
        }

        const usize next = end + 1;
        if (end > begin && code.Data()[end - 1] == '\r') {
            --end;
        }

        tokens.Clear();
        const Result<uint32> left =
            tokenizer.TokenizeLine(code.SliceBytes(begin, end - begin), state, tokens);
        if (!left) {
            return Result<void>::Failure(left.Error());
        }

        state = left.Value();
        usize at = begin;
        for (const CodeToken& token : tokens) {
            const usize until = begin + token.end;
            if (token.kind != CodeTokenKind::Text) {
                const ColorRef& color = SyntaxColorOf(colors, token.kind);
                if (auto added = out.TryPushBack({at, until, color}); !added) {
                    return added;
                }
            }

            at = until;
        }

        begin = next;
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
