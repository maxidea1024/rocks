#include <UiFramework/Text/RichText/RichTextTagView.h>

namespace rocks::ui {

RichTextTagView::RichTextTagView(const RichTextMarkup& markup,
                                 const RichTextMarkup::Tag& tag) noexcept
    : markup_(markup), tag_(tag) {
}

StringView RichTextTagView::Name() const noexcept {
    return markup_.Name(tag_);
}

bool RichTextTagView::IsSelfClosing() const noexcept {
    return tag_.selfClosing;
}

StringView RichTextTagView::Content() const noexcept {
    return markup_.Plain().SliceBytes(tag_.begin, tag_.end - tag_.begin);
}

usize RichTextTagView::AttributeCount() const noexcept {
    return tag_.attributeCount;
}

StringView RichTextTagView::AttributeName(usize index) const noexcept {
    return markup_.AttributeName(tag_, index);
}

StringView RichTextTagView::AttributeValue(usize index) const noexcept {
    return markup_.AttributeValue(tag_, index);
}

Optional<StringView> RichTextTagView::Attribute(StringView name) const noexcept {
    return markup_.FindAttribute(tag_, name);
}

} // namespace rocks::ui
