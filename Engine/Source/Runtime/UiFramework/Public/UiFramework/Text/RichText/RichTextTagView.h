#pragma once

#include <UiFramework/Text/RichText/RichTextMarkup.h>

namespace rocks::ui {

// 데코레이터가 보는 태그 하나다(Docs/Design/UiToolkit 27.4절). 분석 결과를 빌려 보므로 데코레이터
// 호출 동안만 유효하다.
class ROCKS_UIFRAMEWORK_API RichTextTagView {
public:
    RichTextTagView(const RichTextMarkup& markup, const RichTextMarkup::Tag& tag) noexcept;

    StringView Name() const noexcept;
    bool IsSelfClosing() const noexcept;
    // 태그를 벗긴 내용 글자다(자체 닫힘은 비어 있다).
    StringView Content() const noexcept;
    usize AttributeCount() const noexcept;
    StringView AttributeName(usize index) const noexcept;
    StringView AttributeValue(usize index) const noexcept;
    Optional<StringView> Attribute(StringView name) const noexcept;

private:
    const RichTextMarkup& markup_;
    const RichTextMarkup::Tag& tag_;
};

} // namespace rocks::ui
