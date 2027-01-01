#include "FontIssueMarker.h"

#include <Core/Move.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

// Docs/Design/Font 17.10절.
namespace rocks::editor {

namespace {

namespace font_issue_marker_file {

ui::ThemeSlot NoteColor(const FontIssueNotes& notes) noexcept {
    return notes.hasError ? ui::ThemeSlot::Error : ui::ThemeSlot::Warning;
}

} // namespace font_issue_marker_file

} // namespace

using namespace font_issue_marker_file;

FontIssueMarker::FontIssueMarker(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : Frame(allocator), allocator_(allocator), shaper_(Move(shaper)) {
    SetDesiredSize(ui::icons::Icon16);
    SetVisibility(ui::Visibility::Collapsed);
}

Result<void> FontIssueMarker::Show(const FontIssueNotes& notes) noexcept {
    SetVisibility(notes.IsEmpty() ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    if (auto told = ui::SetTextToolTip(*this, allocator_, shaper_, notes.text); !told) {
        return told;
    }

    shown_ = {.text = notes.text.Clone(), .hasError = notes.hasError};
    return SetStyleBrush(ui::StyleBrush::Svg(notes.hasError ? ui::icons::Error : ui::icons::Warning,
                                             ui::icons::Icon16, NoteColor(notes)));
}

ui::StyleBrush FontIssueBrush(ui::ThemeSlot fill, const FontIssueNotes& notes) noexcept {
    const ui::StyleMetrics metrics = ui::DefaultStyleMetrics();
    return notes.IsEmpty() ? ui::StyleBrush::RoundedBox(fill, metrics.radius.control)
                           : ui::StyleBrush::RoundedBox(fill, metrics.radius.control,
                                                        NoteColor(notes), metrics.spacing.hairline);
}

} // namespace rocks::editor
