#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AssetNoteCell.h"

#include <Core/Move.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

struct NoteState {
    SharedPtr<ui::TextLabel> label;
    SharedPtr<ui::TextShaper> shaper;
    Delegate<Result<void>()> refresh;
    Delegate<Text()> note;
    float fontSize = 0;

    Result<void> Show() noexcept {
        const Text text = note.Execute();
        label->SetVisibility(text.IsEmpty() ? ui::Visibility::Collapsed : ui::Visibility::Visible);
        return ui::BindPlainLabel(*label, shaper, ui::BlankIfEmpty(text), fontSize);
    }
};

} // namespace

InspectorRowUi AssetRowUi(const InspectorValueArgs& args) noexcept {
    return {.shaper = args.ui.shaper,
            .platform = args.ui.platform,
            .fontSize = args.ui.fontSize,
            .assets = args.handle.AssetContext()};
}

Result<InspectorValueCell> MakeAssetNoteCell(const InspectorValueArgs& args,
                                             const SharedPtr<ui::Element>& box,
                                             Delegate<Result<void>()>&& refresh,
                                             Delegate<Text()>&& note) noexcept {
    using Cell = Result<InspectorValueCell>;
    auto state = SharedPtr<NoteState>::TryMake(args.allocator);
    auto column = SharedPtr<ui::StackPanel>::TryMake(args.allocator, args.allocator,
                                                     ui::StackDirection::Vertical);
    auto label =
        ui::MakePlainLabel(args.allocator, args.ui.shaper, ui::BlankIfEmpty({}), args.ui.fontSize);
    if (!state || !column || !label) {
        return Cell::Failure(!state ? state.Error() : !column ? column.Error() : label.Error());
    }

    label.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Warning));
    NoteState& made = *state.Value();
    made.label = label.Value();
    made.shaper = args.ui.shaper;
    made.refresh = Move(refresh);
    made.note = Move(note);
    made.fontSize = args.ui.fontSize;
    Result<void> built =
        ui::EnableEllipsis(*label.Value(), args.allocator, args.ui.shaper, args.ui.fontSize);
    if (built) {
        built = made.Show();
    }

    if (built) {
        built = column.Value()->TryAddSlot(box, {});
    }

    if (built) {
        built = column.Value()->TryAddSlot(label.Value(), {});
    }

    if (!built) {
        return Cell::Failure(built.Error());
    }

    const auto sync = [kept = state.Value()](ui::Element&, const InspectorValueArgs&) noexcept {
        auto refreshed = kept->refresh.Execute();
        return refreshed ? kept->Show() : Move(refreshed);
    };
    return Cell::Success(
        {.element = column.Value(), .sync = InspectorValueSync::CreateLambda(sync)});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
