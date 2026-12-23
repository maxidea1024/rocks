#include <EditorFramework/Commands/HistoryMenuText.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Localization/Loc.h>
#include <UiFramework/Text/CommonText.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral HistoryUndoTitleText = Loc("EditorFramework.Menu.UndoTitle", "Undo {Title}");
constexpr TextLiteral HistoryRedoTitleText = Loc("EditorFramework.Menu.RedoTitle", "Redo {Title}");

Text HistoryStepText(const TextLiteral& plain, const TextLiteral& titled,
                     StringView title) noexcept {
    if (title.IsEmpty()) {
        return plain;
    }

    return Text::Format(titled, {{"Title", Text::FromValue(title)}});
}

} // namespace

Text UndoMenuText(const EditDocument* document) noexcept {
    return HistoryStepText(ui::CommonText::Undo, HistoryUndoTitleText,
                           document != nullptr ? document->History().NextUndoTitle()
                                               : StringView());
}

Text RedoMenuText(const EditDocument* document) noexcept {
    return HistoryStepText(ui::CommonText::Redo, HistoryRedoTitleText,
                           document != nullptr ? document->History().NextRedoTitle()
                                               : StringView());
}

} // namespace rocks::editor
