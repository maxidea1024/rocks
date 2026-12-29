#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AssetNoteCell.h"
#include "EditorInputActionsLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/PlainLabel.h>

namespace rocks::editor {

InspectorRowUi AssetRowUi(const InspectorValueArgs& args) noexcept {
    return {.shaper = args.ui.shaper,
            .platform = args.ui.platform,
            .fontSize = args.ui.fontSize,
            .assets = args.handle.AssetContext()};
}

Result<SharedPtr<AssetNote>> AssetNote::Make(const InspectorValueArgs& args,
                                             Delegate<Text()>&& note) noexcept {
    using Out = Result<SharedPtr<AssetNote>>;
    auto made = SharedPtr<AssetNote>::TryMake(args.allocator);
    auto label =
        ui::MakePlainLabel(args.allocator, args.ui.shaper, ui::BlankIfEmpty({}), args.ui.fontSize);
    if (!made || !label) {
        return Out::Failure(!made ? made.Error() : label.Error());
    }

    label.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Warning));
    if (auto ellipsis =
            ui::EnableEllipsis(*label.Value(), args.allocator, args.ui.shaper, args.ui.fontSize);
        !ellipsis) {
        return Out::Failure(ellipsis.Error());
    }

    AssetNote& self = *made.Value();
    self.label_ = label.Value();
    self.shaper_ = args.ui.shaper;
    self.note_ = Move(note);
    self.fontSize_ = args.ui.fontSize;
    return Out::Success(made.Value());
}

Result<void> AssetNote::Update() noexcept {
    if (refresh_.IsBound()) {
        if (auto refreshed = refresh_.Execute(); !refreshed) {
            return refreshed;
        }
    }

    const Text text = note_.Execute();
    label_->SetVisibility(text.IsEmpty() ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    return ui::BindPlainLabel(*label_, shaper_, ui::BlankIfEmpty(text), fontSize_);
}

void UpdateNote(const WeakPtr<AssetNote>& note) noexcept {
    const SharedPtr<AssetNote> kept = note.Lock();
    if (!kept) {
        return;
    }

    if (auto updated = kept->Update(); !updated) {
        Log::Warning(LogEditorInputActions, "The asset cell could not be updated ({Error})",
                     ErrorCodeName(updated.Error()));
    }
}

Result<InspectorValueCell> MakeAssetNoteCell(const InspectorValueArgs& args,
                                             const SharedPtr<ui::Element>& box,
                                             const SharedPtr<AssetNote>& note,
                                             Delegate<Result<void>()>&& refresh) noexcept {
    using Cell = Result<InspectorValueCell>;
    auto column = SharedPtr<ui::StackPanel>::TryMake(args.allocator, args.allocator,
                                                     ui::StackDirection::Vertical);
    if (!column) {
        return Cell::Failure(column.Error());
    }

    note->refresh_ = Move(refresh);
    Result<void> built = note->Update();
    if (built) {
        built = column.Value()->TryAddSlot(box, {});
    }

    if (built) {
        built = column.Value()->TryAddSlot(note->label_, {});
    }

    if (!built) {
        return Cell::Failure(built.Error());
    }

    const auto sync = [note](ui::Element&, const InspectorValueArgs&) noexcept {
        return note->Update();
    };
    return Cell::Success(
        {.element = column.Value(), .sync = InspectorValueSync::CreateLambda(sync)});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
