#include "CodeLineLabels.h"
#include "CodeLineWidths.h"

#include <ToolElements/Code/CodeView.h>

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 찾기다(Docs/Design/UiToolkit 53.13.6절).
namespace rocks::ui {

namespace {

constexpr LogCategory LogCodeSearch{"ToolElements.Code"};

} // namespace

Optional<CodeRange> CodeView::WordAt(CodePosition position) const noexcept {
    CodeRange word;
    if (!shaper_ || !UnitAt(document_.Clamp(position), DragUnit::Word, word) || word.IsEmpty()) {
        return {};
    }

    return word;
}

Result<void> CodeView::SetSearch(StringView query, CodeSearchOptions options) noexcept {
    if (query == search_.Query() && options == search_.Options()) {
        return Result<void>::Success();
    }

    auto set = search_.Set(query, options);
    InvalidatePaint();
    NotifySearchChanged();
    return set;
}

const CodeSearch& CodeView::Search() const noexcept {
    return search_;
}

bool CodeView::SelectMatch(CodeSearchStep step) noexcept {
    if (!labels_ || composing_ || !search_.Update() || search_.Count() == 0) {
        return false;
    }

    const usize count = search_.Count();
    const CodeRange range = selection_.Range();
    usize index = search_.FirstFrom(step == CodeSearchStep::Next ? range.end : range.begin);
    if (step == CodeSearchStep::Previous) {
        index = index == 0 ? count - 1 : index - 1;
    } else if (index == count) {
        index = 0;
    }

    const CodeRange match = search_.Match(index);
    Select({match.begin, match.end});
    return true;
}

void CodeView::SetShowMatches(bool show) noexcept {
    if (showMatches_ != show) {
        showMatches_ = show;
        InvalidatePaint();
    }
}

void CodeView::SetOnSearchChanged(Delegate<void()>&& callback) noexcept {
    searchChanged_ = Move(callback);
}

void CodeView::NotifySearchChanged() noexcept {
    if (!searchChanged_.IsBound()) {
        return;
    }

    if (auto updated = search_.Update(); !updated) {
        Log::Warning(LogCodeSearch, "The code search could not be updated: {Error}",
                     ErrorCodeName(updated.Error()));
    }

    searchChanged_.Execute();
}

} // namespace rocks::ui
