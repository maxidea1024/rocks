#include "CodeComments.h"

#include "CodeLineScan.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/Code/CodeDocument.h>

namespace rocks::ui {

namespace {

StringView AfterLeading(StringView line, const CodeLeading& leading) noexcept {
    return line.SliceBytes(leading.bytes, line.ByteCount() - leading.bytes);
}

} // namespace

Result<void> PlanCommentToggle(const CodeDocument& document, const CodeSelection& selection,
                               StringView marker, uint32 tabWidth, CodeEditPlan& plan) noexcept {
    const CodeRange range = selection.Range();
    const usize end = SelectedLinesEnd(range);
    bool comment = false;
    usize shallowest = NumericLimits<usize>::Max();
    for (usize line = range.begin.line; line < end; ++line) {
        const StringView text = document.Line(line);
        const CodeLeading leading = MeasureLeading(text, tabWidth);
        if (leading.bytes < text.ByteCount()) {
            comment = comment || !AfterLeading(text, leading).StartsWith(marker);
            shallowest = math::Min(shallowest, leading.cells);
        }
    }

    plan.after = selection;
    const bool blank = shallowest == NumericLimits<usize>::Max();
    // 주석은 가장 얕은 줄의 탭 자리에 나란히 놓는다.
    const usize cells = blank ? 0 : shallowest - shallowest % tabWidth;
    auto done = plan.text.TryAppend(marker);
    if (done) {
        done = plan.text.TryAppend(" ");
    }

    for (usize line = range.begin.line; done && !blank && line < end; ++line) {
        const StringView text = document.Line(line);
        const CodeLeading leading = MeasureLeading(text, tabWidth);
        if (leading.bytes == text.ByteCount()) {
            continue;
        }

        const usize at = comment ? LeadingColumnAt(text, cells, tabWidth) : leading.bytes;
        usize removed = 0;
        if (!comment) {
            const usize after = at + marker.ByteCount();
            const bool space = after < text.ByteCount() && text.Data()[after] == ' ';
            removed = marker.ByteCount() + (space ? 1 : 0);
        }

        const StringView inserted = comment ? plan.text.View() : StringView{};
        done = plan.replacements.TryPushBack({{{line, at}, {line, at + removed}}, inserted});
        const auto follow = [&](CodePosition& position) noexcept {
            if (position.line == line && position.column >= at) {
                position.column =
                    math::Max(at + removed, position.column) - removed + inserted.ByteCount();
            }
        };
        follow(plan.after.anchor);
        follow(plan.after.caret);
    }

    // 이어서 누르면 다음 줄도 바꿀 수 있게 한 줄 내려간다.
    const usize next = selection.caret.line + 1;
    if (selection.IsEmpty() && (comment || blank) && next < document.LineCount()) {
        plan.after = CodeSelection::At(
            {next, math::Min(selection.caret.column, document.Line(next).ByteCount())});
    }

    return done;
}

} // namespace rocks::ui
