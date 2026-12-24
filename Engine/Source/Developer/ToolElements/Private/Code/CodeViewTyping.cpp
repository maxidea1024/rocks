#include "CodeComments.h"
#include "CodeIndentation.h"
#include "CodeLineLabels.h"
#include "CodeLineScan.h"
#include "CodeLineWidths.h"

#include <ToolElements/Code/CodeView.h>

#include <Core/Diagnostics/Log.h>
#include <ToolElements/Code/CodeTokenizer.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 들여쓰기·괄호·주석을 돕는 키다(Docs/Design/UiToolkit 53.13.5절).
namespace rocks::ui {

namespace {

constexpr LogCategory LogCodeTyping{"ToolElements.Code"};

} // namespace

void CodeView::ApplyPlan(const Result<void>& planned, const CodeEditPlan& plan) noexcept {
    auto done = planned ? Result<void>::Success() : Result<void>::Failure(planned.Error());
    if (done) {
        document_.BreakMerge();
        done = document_.ReplaceMany(plan.replacements.View(), selection_, plan.after);
    }

    if (!done) {
        Log::Error(LogCodeTyping, "The code edit was not applied: {Error}",
                   ErrorCodeName(done.Error()));
        return;
    }

    goalX_.Reset();
    SetSelectionTo(plan.after, true);
    if (!plan.replacements.IsEmpty()) {
        NotifyChanged();
    }
}

void CodeView::InsertNewLine() noexcept {
    CodeEditPlan plan(allocator_);
    const auto planned = PlanNewLine(document_, highlighter_, selection_, indent_, plan);
    ApplyPlan(planned, plan);
}

void CodeView::PressTab(bool shift) noexcept {
    CodeEditPlan plan(allocator_);
    const auto planned = selection_.IsEmpty() && !shift
                             ? PlanTab(document_, selection_, indent_, plan)
                             : PlanIndentLines(document_, selection_, indent_, !shift, plan);
    ApplyPlan(planned, plan);
}

bool CodeView::CanToggleComment() const noexcept {
    const CodeTokenizer* tokenizer = highlighter_.Tokenizer();
    return labels_ && !readOnly_ && !composing_ && tokenizer && !tokenizer->LineComment().IsEmpty();
}

void CodeView::ToggleComment() noexcept {
    if (!CanToggleComment()) {
        return;
    }

    CodeEditPlan plan(allocator_);
    const auto planned = PlanCommentToggle(
        document_, selection_, highlighter_.Tokenizer()->LineComment(), indent_.width, plan);
    ApplyPlan(planned, plan);
}

bool CodeView::TypeBracket(char32_t point) noexcept {
    if (readOnly_) {
        return false;
    }

    const CodeRange range = selection_.Range();
    const StringView line = document_.Line(range.end.line);
    const bool atEnd = range.end.column == line.ByteCount();
    const char next = atEnd ? '\0' : line.Data()[range.end.column];
    if (IsClosingBracket(point)) {
        if (!range.IsEmpty() || atEnd || static_cast<char32_t>(next) != point) {
            return false;
        }

        // 이미 있는 짝을 넘어간다.
        MoveCaret({range.end.line, range.end.column + 1}, false);
        return true;
    }

    const char close = ClosingBracket(point);
    if (close == 0 ||
        !(atEnd || next == ' ' || next == '\t' ||
          (IsClosingBracket(next) && NeedsClosing(range, static_cast<char>(point), close)))) {
        return false;
    }

    CodeEditPlan plan(allocator_);
    const char pair[] = {static_cast<char>(point), close};
    auto planned = plan.text.TryAppend(StringView(pair, sizeof(pair)));
    if (planned) {
        planned = plan.replacements.TryPushBack({range, plan.text.View()});
    }

    plan.after = CodeSelection::At({range.begin.line, range.begin.column + 1});
    ApplyPlan(planned, plan);
    return true;
}

bool CodeView::NeedsClosing(const CodeRange& range, char open, char close) const noexcept {
    // 앞에 열린 채 남은 수가 뒤에서 닫는 수보다 적으면, 지금 치는 괄호의 짝은 이미 뒤에 있다.
    int64 balance = 0;
    Array<CodeToken> tokens(allocator_);
    const auto count = [&](usize line, usize begin, usize end) noexcept {
        if (!highlighter_.Tokenize(line, tokens)) {
            return;
        }

        VisitBrackets(document_.Line(line), tokens.View(), begin, end,
                      [&](usize, char bracket) noexcept {
                          balance += bracket == open ? 1 : bracket == close ? -1 : 0;
                          return true;
                      });
    };
    count(range.begin.line, 0, range.begin.column);
    count(range.end.line, range.end.column, document_.Line(range.end.line).ByteCount());
    return balance >= 0;
}

bool CodeView::EraseBracketPair() noexcept {
    const CodePosition caret = selection_.caret;
    const StringView line = document_.Line(caret.line);
    if (!selection_.IsEmpty() || caret.column == 0 || caret.column == line.ByteCount()) {
        return false;
    }

    const char close = ClosingBracket(line.Data()[caret.column - 1]);
    if (close == 0 || line.Data()[caret.column] != close) {
        return false;
    }

    ReplaceRange({{caret.line, caret.column - 1}, {caret.line, caret.column + 1}}, {},
                 CodeEditKind::Separate);
    return true;
}

} // namespace rocks::ui
