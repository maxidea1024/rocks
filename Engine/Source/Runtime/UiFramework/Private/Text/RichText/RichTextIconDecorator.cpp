#include <UiFramework/Text/RichText/RichTextIconDecorator.h>

#include <Core/Math/Color.h>
#include <Core/Text/NumberText.h>

namespace rocks::ui {

namespace {

constexpr StringView IconTagName = "icon";
// 96 DPI 포인트 → UI 단위 px(em)다.
constexpr float IconPointsToPixels = 4.0f / 3.0f;

// 테마 슬롯 이름이나 #hex(sRGB)를 색으로 푼다.
Optional<ColorRef> ParseIconColor(StringView text) noexcept {
    for (usize i = 0; i < static_cast<usize>(ThemeSlot::Count); ++i) {
        const auto slot = static_cast<ThemeSlot>(i);
        if (ThemeSlotName(slot) == text) {
            return ColorRef::FromTheme(slot);
        }
    }

    Color parsed;
    if (!text.IsEmpty() && text.Data()[0] == '#' && Color::TryParseHex(text, parsed)) {
        return ColorRef::Specified(LinearColor::FromSRGB(parsed));
    }

    return {};
}

} // namespace

bool RichTextIconDecorator::Supports(const RichTextTagView& tag) const noexcept {
    return tag.Name() == IconTagName;
}

Result<RichTextDecoration> RichTextIconDecorator::Decorate(Allocator&, const RichTextTagView& tag,
                                                           const FontStyle& font) noexcept {
    const Optional<StringView> source = tag.Attribute("src");
    if (!source || source->IsEmpty()) {
        return Result<RichTextDecoration>::Failure(ErrorCode::InvalidArgument);
    }

    float size = font.size * IconPointsToPixels;
    if (const Optional<StringView> sizeText = tag.Attribute("size")) {
        auto parsed = TryParseFloat(*sizeText);
        if (!parsed || !math::IsFinite(parsed.Value()) || parsed.Value() <= 0) {
            return Result<RichTextDecoration>::Failure(ErrorCode::InvalidArgument);
        }

        size = parsed.Value();
    }

    RichTextDecoration decoration;
    decoration.object = true;
    decoration.kind = RichTextObjectKind::Icon;
    decoration.icon = VectorImageKey::FromPath(*source);
    decoration.size = {size, size};
    if (const Optional<StringView> colorText = tag.Attribute("color")) {
        decoration.color = ParseIconColor(*colorText);
        if (!decoration.color) {
            return Result<RichTextDecoration>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (const Optional<StringView> alt = tag.Attribute("alt")) {
        decoration.alt = *alt;
    }

    return Result<RichTextDecoration>::Success(Move(decoration));
}

} // namespace rocks::ui
