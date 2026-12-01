#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <UiFramework/Text/RichText/RichTextDecorator.h>

namespace rocks::ui {

// <img id="coin"/>을 등록된 텍스처 영역 하나(인라인 이미지 객체)로 바꾼다(Docs/Design/UiToolkit
// 27.4·27.11절 — UE FSlateImageRun). 같은 id를 다시 등록하면 다음 RefreshText부터 새 영역을 쓴다.
// 화면의 텍스처 등록자가 resource의 수명을 관리한다. 이미지 크기만큼 줄 폭을 차지하고 아래가 글자
// 기준선이다(이미지가 글꼴보다 높으면 그 줄이 높아진다). 등록되지 않은 id는 NotFound다.
class ROCKS_UIWIDGET_API RichTextImageDecorator final : public RichTextDecorator {
public:
    explicit RichTextImageDecorator(Allocator& allocator) noexcept;

    Result<void> SetImage(StringView id, const PaintGlyph& image) noexcept;
    bool Supports(const RichTextTagView& tag) const noexcept override;
    Result<RichTextDecoration> Decorate(Allocator& allocator, const RichTextTagView& tag,
                                        const FontStyle& font) noexcept override;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : id(allocator) {
        }

        String id;
        PaintGlyph image{};
    };

    Array<Entry> entries_;
};

} // namespace rocks::ui
