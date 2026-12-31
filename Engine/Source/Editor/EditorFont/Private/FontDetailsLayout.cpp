#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontDetailsLayout.h"

#include "FontIssueText.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontValidation.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>

// Docs/Design/Font 17.4절.
namespace rocks::editor {

void FontDetailsLayout::Attach(const EditDocument& document, ObjectHandle font) noexcept {
    document_ = &document;
    font_ = font;
}

void FontDetailsLayout::Detach() noexcept {
    document_ = nullptr;
    refresh_ = {};
}

InspectorInstanceLayout FontDetailsLayout::MakeLayout() noexcept {
    return {.type = ObjectTypeIdOf<Font>(),
            .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                this, &FontDetailsLayout::Customize)};
}

bool FontDetailsLayout::IsSizeOutOfRange() const noexcept {
    const TransactionHistory& history = document_->History();
    auto borrowed = history.Registry().Resolve<Font>(history.Access(), font_);
    auto font = borrowed ? borrowed.Value().Get() : Result<Font*>::Failure(borrowed.Error());
    return font && (font.Value()->defaultSize < MinDefaultFontSize ||
                    font.Value()->defaultSize > MaxDefaultFontSize);
}

void FontDetailsLayout::OnDocumentChanged() const noexcept {
    if (document_ != nullptr && IsSizeOutOfRange() != warnsAboutSize_) {
        refresh_.Request();
    }
}

Result<void> FontDetailsLayout::Customize(InspectorLayoutBuilder& layout) noexcept {
    refresh_ = layout.RefreshRequest();
    if (auto hidden = layout.HideField("compositeFont"); !hidden) {
        return hidden;
    }

    warnsAboutSize_ = document_ != nullptr && IsSizeOutOfRange();
    if (!warnsAboutSize_) {
        return Result<void>::Success();
    }

    InspectorFieldEdit edit;
    edit.nameWarning = Text(FontIssueText(FontIssue::Kind::DefaultSizeOutOfRange));
    edit.nameWarningIsError = true;
    return layout.EditField("defaultSize", Move(edit));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
