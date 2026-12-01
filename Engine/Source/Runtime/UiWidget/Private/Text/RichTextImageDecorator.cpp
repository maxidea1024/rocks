#include <UiWidget/Text/RichTextImageDecorator.h>

namespace rocks::ui {

namespace {

constexpr StringView ImageTagName = "img";

} // namespace

RichTextImageDecorator::RichTextImageDecorator(Allocator& allocator) noexcept
    : entries_(allocator) {
}

Result<void> RichTextImageDecorator::SetImage(StringView id, const PaintGlyph& image) noexcept {
    if (id.IsEmpty() || image.resource.IsNull() || !image.size.IsFinite() || image.size.x <= 0 ||
        image.size.y <= 0 || !image.position.IsFinite() || !image.uv.IsValid() ||
        !image.tint.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (auto& entry : entries_) {
        if (entry.id.View() == id) {
            entry.image = image;
            return Result<void>::Success();
        }
    }

    Entry entry(entries_.GetAllocator());
    auto assigned = entry.id.TryAssign(id);
    if (!assigned) {
        return assigned;
    }

    entry.image = image;
    return entries_.TryPushBack(Move(entry));
}

bool RichTextImageDecorator::Supports(const RichTextTagView& tag) const noexcept {
    return tag.Name() == ImageTagName;
}

Result<RichTextDecoration> RichTextImageDecorator::Decorate(Allocator&, const RichTextTagView& tag,
                                                            const FontStyle&) noexcept {
    const Optional<StringView> id = tag.Attribute("id");
    if (!id) {
        return Result<RichTextDecoration>::Failure(ErrorCode::InvalidArgument);
    }

    for (const auto& entry : entries_) {
        if (entry.id.View() == *id) {
            RichTextDecoration decoration;
            decoration.object = true;
            decoration.kind = RichTextObjectKind::Image;
            decoration.image = entry.image;
            decoration.size = entry.image.size;
            // 이미지 아래가 글자 기준선이다(UE FSlateImageRun Baseline 기본 0).
            decoration.baselineOffset = 0.0f;
            if (const Optional<StringView> alt = tag.Attribute("alt")) {
                decoration.alt = *alt;
            }

            return Result<RichTextDecoration>::Success(Move(decoration));
        }
    }

    return Result<RichTextDecoration>::Failure(ErrorCode::NotFound);
}

} // namespace rocks::ui
