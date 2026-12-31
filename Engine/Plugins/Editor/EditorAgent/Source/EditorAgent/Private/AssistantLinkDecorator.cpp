#include "AssistantLinkDecorator.h"

#include "AssistantLinkChip.h"
#include "AssistantStyle.h"

#include <Core/Move.h>
#include <UiFramework/Text/RichText/RichTextObjectKind.h>
#include <UiFramework/Text/RichText/RichTextTagView.h>

namespace rocks::editor {

namespace {

constexpr StringView LinkTag = "a";
constexpr StringView LinkTarget = "href";

} // namespace

bool AssistantLinkDecorator::Supports(const ui::RichTextTagView& tag) const noexcept {
    if (tag.Name() != LinkTag || tag.IsSelfClosing()) {
        return false;
    }

    const Optional<StringView> href = tag.Attribute(LinkTarget);
    return href && AssistantLinkChip::IsEditorLink(*href);
}

Result<ui::RichTextDecoration> AssistantLinkDecorator::Decorate(Allocator& allocator,
                                                                const ui::RichTextTagView& tag,
                                                                const ui::FontStyle&) noexcept {
    using Made = Result<ui::RichTextDecoration>;
    auto chip = SharedPtr<AssistantLinkChip>::TryMake(allocator, allocator, view_);
    if (!chip) {
        return Made::Failure(chip.Error());
    }

    if (auto built = chip.Value()->Build(*tag.Attribute(LinkTarget), tag.Content()); !built) {
        return Made::Failure(built.Error());
    }

    ui::RichTextDecoration decoration;
    decoration.object = true;
    decoration.kind = ui::RichTextObjectKind::Element;
    decoration.alt = tag.Content();
    decoration.element = chip.Value();
    return Made::Success(Move(decoration));
}

} // namespace rocks::editor
