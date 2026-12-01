#pragma once

#include "../GalleryParts.h"
#include "GalleryRichTextSamples.h"

#include <UiFramework/Text/RichText/RichTextDecorator.h>

namespace rocks::ui::gallery {

// <button label="OK"/>을 인라인 버튼 Element로 바꾸는 견본 데코레이터다(Docs/Design/UiToolkit
// 27.4절 — UE FSlateWidgetRun). 버튼 아래가 글자 기준선이다. 누르면 samples.clicks를 올린다.
class GalleryButtonDecorator final : public RichTextDecorator {
public:
    GalleryButtonDecorator(GalleryContext& context, GalleryRichTextSamples& samples) noexcept;

    bool Supports(const RichTextTagView& tag) const noexcept override;
    Result<RichTextDecoration> Decorate(Allocator& allocator, const RichTextTagView& tag,
                                        const FontStyle& font) noexcept override;

private:
    GalleryContext& context_;
    GalleryRichTextSamples& samples_;
};

} // namespace rocks::ui::gallery
