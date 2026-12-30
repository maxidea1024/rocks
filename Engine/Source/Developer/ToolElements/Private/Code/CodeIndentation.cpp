#include "CodeIndentation.h"

#include "CodeLineScan.h"
#include "CodeLineText.h"

#include <Core/Math/MathUtility.h>
#include <Core/Optional.h>
#include <ToolElements/Code/CodeDocument.h>
#include <ToolElements/Code/CodeHighlighter.h>

namespace rocks::ui {

namespace {

bool IsBlank(char byte) noexcept {
    return byte == ' ' || byte == '\t';
}

// 탭 자리에 맞는 cells칸 들여쓰기의 byte 수다.
usize IndentBytes(usize cells, const CodeIndentStyle& style) noexcept {
    return style.useTabs ? cells / style.width : cells;
}

Result<void> AppendIndent(usize cells, const CodeIndentStyle& style, String& out) noexcept {
    const StringView unit = style.useTabs ? "\t" : " ";
    for (usize i = 0; i < IndentBytes(cells, style); ++i) {
        if (auto added = out.TryAppend(unit); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

usize NextStop(usize cells, uint32 width) noexcept {
    return cells - cells % width + width;
}

// 앞 탭 자리다. 이미 탭 자리면 한 단계 앞이다.
usize PreviousStop(usize cells, uint32 width) noexcept {
    return cells == 0 ? 0 : (cells - 1) / width * width;
}

usize IndentTarget(usize cells, uint32 width, bool increase) noexcept {
    return increase ? NextStop(cells, width) : PreviousStop(cells, width);
}

// line의 [0, end)에 닫히지 않은 '{'가 있는지다. 앞에서 연 것을 닫는 '}'는 세지 않는다("} else {").
bool HasOpenBrace(StringView line, Span<const CodeToken> tokens, usize end) noexcept {
    usize depth = 0;
    VisitBrackets(line, tokens, 0, end, [&](usize, char bracket) noexcept {
        if (bracket == '{') {
            ++depth;
        } else if (bracket == '}' && depth > 0) {
            --depth;
        }

        return true;
    });
    return depth > 0;
}

// line의 begin 뒤에서 짝이 없는 첫 '}'의 자리다.
Optional<usize> FindExtraBrace(StringView line, Span<const CodeToken> tokens,
                               usize begin) noexcept {
    usize depth = 0;
    Optional<usize> found{};
    VisitBrackets(line, tokens, begin, line.ByteCount(), [&](usize at, char bracket) noexcept {
        if (bracket == '{') {
            ++depth;
        } else if (bracket == '}') {
            if (depth == 0) {
                found = at;
                return false;
            }

            --depth;
        }

        return true;
    });
    return found;
}

} // namespace

Result<void> PlanTab(const CodeDocument& document, const CodeSelection& selection,
                     const CodeIndentStyle& style, CodeEditPlan& plan) noexcept {
    const CodeRange range = selection.Range();
    const StringView head = document.Line(range.begin.line).SliceBytes(0, range.begin.column);
    const usize cells = CountCodeCells(head, style.width);
    auto done = AppendIndent(style.useTabs ? style.width : NextStop(cells, style.width) - cells,
                             style, plan.text);
    if (done) {
        done = plan.replacements.TryPushBack({range, plan.text.View()});
    }

    plan.after = CodeSelection::At({range.begin.line, range.begin.column + plan.text.ByteCount()});
    return done;
}

Result<void> PlanIndentLines(const CodeDocument& document, const CodeSelection& selection,
                             const CodeIndentStyle& style, bool increase,
                             CodeEditPlan& plan) noexcept {
    const CodeRange range = selection.Range();
    const usize end = SelectedLinesEnd(range);
    // 조각들이 빌려 쓸 가장 긴 들여쓰기를 먼저 만든다.
    usize longest = 0;
    for (usize line = range.begin.line; line < end; ++line) {
        const CodeLeading leading = MeasureLeading(document.Line(line), style.width);
        longest = math::Max(longest, IndentTarget(leading.cells, style.width, increase));
    }

    if (auto made = AppendIndent(longest, style, plan.text); !made) {
        return made;
    }

    plan.after = selection;
    for (usize line = range.begin.line; line < end; ++line) {
        const CodeLeading leading = MeasureLeading(document.Line(line), style.width);
        const usize target = IndentTarget(leading.cells, style.width, increase);
        const usize bytes = IndentBytes(target, style);
        if (target == leading.cells) {
            continue;
        }

        auto added = plan.replacements.TryPushBack(
            {{{line, 0}, {line, leading.bytes}}, plan.text.View().SliceBytes(0, bytes)});
        if (!added) {
            return added;
        }

        // 선택은 글자를 따라간다.
        const auto follow = [&](CodePosition& at) noexcept {
            if (at.line == line) {
                const usize moved = at.column + bytes;
                at.column = moved > leading.bytes ? moved - leading.bytes : 0;
            }
        };
        follow(plan.after.anchor);
        follow(plan.after.caret);
    }

    return Result<void>::Success();
}

Result<void> PlanNewLine(const CodeDocument& document, const CodeHighlighter& highlighter,
                         const CodeSelection& selection, const CodeIndentStyle& style,
                         CodeEditPlan& plan) noexcept {
    CodeRange range = selection.Range();
    const StringView first = document.Line(range.begin.line);
    const StringView last = document.Line(range.end.line);
    const StringView head = first.SliceBytes(0, range.begin.column);
    const CodeLeading leading = MeasureLeading(head, style.width);
    if (leading.bytes < head.ByteCount()) {
        // 나눈 자리의 공백은 새 줄의 들여쓰기가 대신한다.
        while (range.end.column < last.ByteCount() && IsBlank(last.Data()[range.end.column])) {
            ++range.end.column;
        }
    }

    Array<CodeToken> tokens(plan.allocator);
    if (auto split = highlighter.Tokenize(range.begin.line, tokens); !split) {
        return split;
    }

    const bool opened = HasOpenBrace(first, tokens.View(), head.ByteCount());
    Optional<usize> brace{};
    if (opened) {
        if (auto split = highlighter.Tokenize(range.end.line, tokens); !split) {
            return split;
        }

        brace = FindExtraBrace(last, tokens.View(), range.end.column);
    }

    auto done = plan.text.TryAppend("\n");
    if (done) {
        done = opened ? AppendIndent(NextStop(leading.cells, style.width), style, plan.text)
                      : plan.text.TryAppend(head.SliceBytes(0, leading.bytes));
    }

    const usize inner = plan.text.ByteCount();
    if (done && brace) {
        done = plan.text.TryAppend("\n");
        if (done) {
            done = plan.text.TryAppend(head.SliceBytes(0, leading.bytes));
        }
    }

    if (!done) {
        return done;
    }

    plan.after = CodeSelection::At({range.begin.line + 1, inner - 1});
    const StringView text = plan.text.View();
    if (!brace || *brace == range.end.column) {
        return plan.replacements.TryPushBack({range, text});
    }

    // caret과 '}' 사이의 글은 새 줄에 남는다.
    usize kept = *brace;
    while (IsBlank(last.Data()[kept - 1])) {
        --kept;
    }

    done = plan.replacements.TryPushBack({range, text.SliceBytes(0, inner)});
    return done ? plan.replacements.TryPushBack({{{range.end.line, kept}, {range.end.line, *brace}},
                                                 text.SliceBytes(inner, text.ByteCount() - inner)})
                : Move(done);
}

} // namespace rocks::ui
