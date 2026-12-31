#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontIssueLine.h"

#include "FontIssueMarker.h"

#include <Core/Move.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// Docs/Design/Font 17.10절.
namespace rocks::editor {

FontIssueLine::FontIssueLine(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : StackPanel(allocator, ui::StackDirection::Horizontal), allocator_(allocator),
      shaper_(Move(shaper)) {
}

Result<void> FontIssueLine::Initialize() noexcept {
    if (marker_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto marker = SharedPtr<FontIssueMarker>::TryMake(allocator_, allocator_, shaper_);
    auto text =
        ui::MakePlainLabel(allocator_, shaper_, ui::BlankIfEmpty(Text()), ui::NormalFontSize);
    if (!marker || !text) {
        return Result<void>::Failure(!marker ? marker.Error() : text.Error());
    }

    marker_ = Move(marker.Value());
    text_ = Move(text.Value());
    SetVisibility(ui::Visibility::Collapsed);
    Result<void> built = text_->SetLayoutOptions(0.0f, text::TextAlignment::Left, true);
    if (built) {
        built = SetSpacing(ui::DefaultStyleMetrics().spacing.small);
    }

    if (built) {
        built = TryAddSlot(SharedPtr<ui::Element>(marker_), ui::Auto);
    }

    return built ? TryAddSlot(SharedPtr<ui::Element>(text_), ui::Fill(1.0f)) : Move(built);
}

Result<void> FontIssueLine::Show(const FontIssueNotes& notes) noexcept {
    if (!marker_ || !text_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    SetVisibility(notes.IsEmpty() ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    if (auto shown = marker_->Show(notes); !shown) {
        return shown;
    }

    return ui::BindPlainLabel(*text_, shaper_, ui::BlankIfEmpty(notes.text), ui::NormalFontSize);
}

const FontIssueNotes& FontIssueLine::Shown() const noexcept {
    return marker_->Shown();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
