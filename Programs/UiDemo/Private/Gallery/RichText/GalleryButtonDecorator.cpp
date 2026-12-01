#include "GalleryButtonDecorator.h"

namespace rocks::ui::gallery {

namespace {

constexpr StringView GalleryButtonTag = "button";

} // namespace

GalleryButtonDecorator::GalleryButtonDecorator(GalleryContext& context,
                                               GalleryRichTextSamples& samples) noexcept
    : context_(context), samples_(samples) {
}

bool GalleryButtonDecorator::Supports(const RichTextTagView& tag) const noexcept {
    return tag.Name() == GalleryButtonTag;
}

Result<RichTextDecoration> GalleryButtonDecorator::Decorate(Allocator&, const RichTextTagView& tag,
                                                            const FontStyle&) noexcept {
    const Optional<StringView> label = tag.Attribute("label");
    auto button = MakeTextButton(context_, label ? *label : StringView("OK"), DefaultButtonStyle());
    if (!button) {
        return Result<RichTextDecoration>::Failure(button.Error());
    }

    GalleryRichTextSamples* samples = &samples_;
    button.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([samples]() noexcept { ++samples->clicks; }));
    samples_.button = button.Value();
    RichTextDecoration decoration;
    decoration.object = true;
    decoration.kind = RichTextObjectKind::Element;
    decoration.element = button.Value();
    decoration.baselineOffset = 0.0f;
    decoration.alt = label ? *label : StringView("OK");
    return Result<RichTextDecoration>::Success(Move(decoration));
}

} // namespace rocks::ui::gallery
