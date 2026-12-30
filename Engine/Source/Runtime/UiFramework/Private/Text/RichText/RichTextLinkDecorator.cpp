#include <UiFramework/Text/RichText/RichTextLinkDecorator.h>

namespace rocks::ui {

namespace {

constexpr StringView LinkTagName = "a";

} // namespace

bool RichTextLinkDecorator::Supports(const RichTextTagView& tag) const noexcept {
    return tag.Name() == LinkTagName;
}

Result<RichTextDecoration> RichTextLinkDecorator::Decorate(Allocator&, const RichTextTagView& tag,
                                                           const FontStyle&) noexcept {
    const Optional<StringView> href = tag.Attribute("href");
    const Optional<StringView> id = tag.Attribute("id");
    const bool target = (href && !href->IsEmpty()) || (id && !id->IsEmpty());
    if (!target || tag.IsSelfClosing()) {
        return Result<RichTextDecoration>::Failure(ErrorCode::InvalidArgument);
    }

    RichTextDecoration decoration;
    decoration.link = true;
    return Result<RichTextDecoration>::Success(Move(decoration));
}

} // namespace rocks::ui
