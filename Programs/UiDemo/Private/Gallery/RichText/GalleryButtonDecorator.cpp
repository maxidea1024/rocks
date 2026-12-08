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
    // self-test가 보는 버튼은 마지막으로 지은 것이다. 말줄임 전체 글자 툴팁 사본도 이 데코레이터를
    // 다시 부르므로(27.4절) 버튼 태그는 말줄임 견본에 두지 않는다.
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
