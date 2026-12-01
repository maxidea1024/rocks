#include <UiFramework/Text/RichText/RichTextLink.h>

namespace rocks::ui {

RichTextLink::RichTextLink(usize index, StringView data, Span<const Field> fields) noexcept
    : index_(index), data_(data), fields_(fields) {
}

usize RichTextLink::Index() const noexcept {
    return index_;
}

StringView RichTextLink::Href() const noexcept {
    const Optional<StringView> href = Attribute("href");
    return href ? *href : StringView{};
}

StringView RichTextLink::Id() const noexcept {
    const Optional<StringView> id = Attribute("id");
    return id ? *id : StringView{};
}

usize RichTextLink::AttributeCount() const noexcept {
    return fields_.Size();
}

StringView RichTextLink::AttributeName(usize index) const noexcept {
    return index < fields_.Size()
               ? data_.SliceBytes(fields_[index].nameOffset, fields_[index].nameLength)
               : StringView{};
}

StringView RichTextLink::AttributeValue(usize index) const noexcept {
    return index < fields_.Size()
               ? data_.SliceBytes(fields_[index].valueOffset, fields_[index].valueLength)
               : StringView{};
}

Optional<StringView> RichTextLink::Attribute(StringView name) const noexcept {
    for (usize i = 0; i < fields_.Size(); ++i) {
        if (AttributeName(i) == name) {
            return AttributeValue(i);
        }
    }

    return {};
}

} // namespace rocks::ui
