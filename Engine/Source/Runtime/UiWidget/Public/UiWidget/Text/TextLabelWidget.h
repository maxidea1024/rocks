#pragma once

#include <UiWidget/Text/TextLayoutWidget.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

// 지역화 가능한 Text와 논리 글꼴 크기를 애셋에 저장한다. 화면을 열기 전에
// WidgetTree::SetTextShaper로 해당 화면의 글꼴 서비스를 지정한다. 서비스가 준비되지 않은
// 상태에서 비어 있지 않은 텍스트를 그리려 하면 NotReady를 반환한다. 만든 레이블은 글자에 묶여
// 붙은 창의 언어를 따른다(Docs/Design/Localization 9.2c절 LZ2c4 — 언어가 바뀌면 다음 측정 전에
// 다시 풀린다).
ROCKS_CLASS()
class ROCKS_UIWIDGET_API TextLabelWidget final : public TextLayoutWidget {
    ROCKS_GENERATED_BODY()
public:
    explicit TextLabelWidget(Allocator& allocator) noexcept;
    Result<void> SetText(const Text& text) noexcept;
    const Text& GetText() const noexcept;
    Result<void> SetFontSize(float size) noexcept;
    // 보이는 마지막 줄의 끝에 같은 글꼴의 말줄임표를 표시한다. 접근성에는 원문을 제공한다.
    Result<void> SetEllipsis(bool enabled) noexcept;
    Result<void> SetTint(LinearColor tint) noexcept;
    LinearColor Tint() const noexcept;
    void ReleaseElements() noexcept override;

protected:
    Result<SharedPtr<Element>> BuildElement(ObjectRegistry& objects) noexcept override;

private:
    Result<void> Shape(TextLabel& label, const Text& text, float size) const noexcept;
    ROCKS_PROPERTY(ReadOnly, Name = "text", Notify, Edit, Category = "Content", MultiLine)
    Text text_;
    ROCKS_PROPERTY(ReadOnly, Name = "fontSize", Notify, Edit, Category = "Appearance", Min = 0,
                   ExclusiveMin)
    float fontSize_ = 16;
    ROCKS_PROPERTY(Name = "tint", Edit, Category = "Appearance", DisplayName = "Color And Opacity")
    LinearColor tint_{1, 1, 1, 1};
    ROCKS_PROPERTY(ReadOnly, Name = "ellipsis", Notify, Edit, Category = "Clipping", Advanced,
                   Help = "Ends text that does not fit with an ellipsis instead of cutting it off.")
    bool ellipsis_ = false;
    ROCKS_NATIVE() Allocator& allocator_;
    ROCKS_NATIVE() SharedPtr<TextShaper> shaper_;
};

} // namespace rocks::ui
