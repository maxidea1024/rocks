#include "TranslationPanelText.h"

#include <Base/InitializerList.h>
#include <Localization/Loc.h>
#include <Platform/Fatal.h>

namespace rocks::editor {

Text TranslationStateText(TextSourceState state) noexcept {
    switch (state) {
    case TextSourceState::Translated:
        return Text(Loc("TranslationEditor.State.Translated", "Translated"));
    case TextSourceState::Reviewed:
        return Text(Loc("TranslationEditor.State.Reviewed", "Reviewed"));
    case TextSourceState::NeedsReview:
        return Text(Loc("TranslationEditor.State.NeedsReview", "Needs review"));
    case TextSourceState::Stale:
        return Text(Loc("TranslationEditor.State.Stale", "The source text changed"));
    case TextSourceState::Unaccepted:
        return Text(Loc("TranslationEditor.State.Unaccepted", "Edited by hand, not accepted"));
    case TextSourceState::New:
        return Text(Loc("TranslationEditor.State.New", "Not translated"));
    case TextSourceState::Rejected:
        return Text(Loc("TranslationEditor.State.Rejected", "Has errors"));
    }

    platform::Fatal("TranslationStateText: unknown state");
}

Text TranslationTabText(TranslationTab tab, usize count) noexcept {
    const auto shown = static_cast<int64>(count);
    switch (tab) {
    case TranslationTab::All:
        return Text::Format(Loc("TranslationEditor.Tab.All", "All ({Count, number})"),
                            {{"Count", shown}});
    case TranslationTab::Untranslated:
        return Text::Format(
            Loc("TranslationEditor.Tab.Untranslated", "Untranslated ({Count, number})"),
            {{"Count", shown}});
    case TranslationTab::NeedsReview:
        return Text::Format(
            Loc("TranslationEditor.Tab.NeedsReview", "Needs Review ({Count, number})"),
            {{"Count", shown}});
    case TranslationTab::Completed:
        return Text::Format(Loc("TranslationEditor.Tab.Completed", "Completed ({Count, number})"),
                            {{"Count", shown}});
    }

    platform::Fatal("TranslationTabText: unknown tab");
}

Text TranslationWriteProblemText(TranslationWriteResult result) noexcept {
    switch (result) {
    case TranslationWriteResult::Written:
    case TranslationWriteResult::Unchanged:
        return Text();
    case TranslationWriteResult::Refused:
        return Text(Loc("TranslationEditor.Problem.Refused",
                        "Not saved. Fix the errors below and save again."));
    case TranslationWriteResult::Blocked:
        return Text(Loc("TranslationEditor.Problem.Blocked",
                        "This text cannot be edited here because its translation file has an "
                        "error. Fix the file by hand, then reload."));
    case TranslationWriteResult::NoCultureFolder:
        return Text(Loc("TranslationEditor.Problem.NoCultureFolder",
                        "This text cannot be edited here because its Localization folder has no "
                        "folder for this language."));
    case TranslationWriteResult::Changed:
        return Text(Loc("TranslationEditor.Problem.Changed",
                        "Not saved. Another program changed the file, and it has been read again. "
                        "Check the text and save it again."));
    case TranslationWriteResult::Unwritable:
        return Text(Loc("TranslationEditor.Problem.Unwritable",
                        "Not saved. The translation file has a value that cannot be written back. "
                        "Fix the file by hand, then reload."));
    }

    platform::Fatal("TranslationWriteProblemText: unknown result");
}

} // namespace rocks::editor
