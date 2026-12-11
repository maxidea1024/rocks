#pragma once

#include <UiFramework/Text/RichText/RichText.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiWidget/Text/RichTextStyle.h>
#include <UiWidget/Text/TextLayoutWidget.h>

namespace rocks::ui {

// 퀘스트 설명이나 아이템 툴팁처럼 문장 안에서 색·글꼴·이미지를 섞을 때 쓴다(Docs/Design/UiToolkit
// 27.11절 — UE URichTextBlock). UiFramework RichText를 감싼다: 마크업 문법·데코레이터·기본 스타일
// 집합(Bold·Italic·Code 등)은 RichText 규칙 그대로다. SetStyles에 등록한 이름은 <rarity>…</> 또는
// <rarity>…</rarity>로 참조한다(스타일 색은 위젯 tint를 곱한 색이 레이블 색 대신이다).
// <img id="coin"/> 같은 객체 태그는 SetDecorators에 연결한 데코레이터(RichTextImageDecorator 등 —
// 등록 순서로 본다)가 해석한다. 링크 <a href=…>는 RichText 기본 규칙이다. selectable을 켜면 읽기
// 전용 선택·복사가 되고 클립보드는 WidgetTree의 Platform이다. 글자가 있으면 WidgetTree의 셰이퍼가
// 필요하다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API RichTextBlockWidget final : public TextLayoutWidget {
    ROCKS_GENERATED_BODY()

public:
    explicit RichTextBlockWidget(Allocator& allocator) noexcept;

    const Text& GetText() const noexcept;
    Result<void> SetText(const Text& markup) noexcept;
    Result<void> SetStyles(Span<const RichTextStyle> styles) noexcept;
    // 앱 데코레이터 목록을 바꾼다(RichText 기본 데코레이터보다 먼저, 등록 순서로 본다). 빈
    // 포인터는 InvalidArgument다.
    Result<void> SetDecorators(Span<const SharedPtr<RichTextDecorator>> decorators) noexcept;
    // 읽기 전용 선택·복사를 켜고 끈다(Docs/Design/UiToolkit 27.8절).
    Result<void> SetSelectable(bool selectable) noexcept;
    bool IsSelectable() const noexcept;
    Result<void> SetFontSize(float size) noexcept;
    // 보이는 마지막 줄의 끝에 같은 글꼴의 말줄임표를 표시한다(여러 줄 끝 — TextOverflow
    // MultiLineEnd). 접근성에는 원문을 제공한다.
    Result<void> SetEllipsis(bool enabled) noexcept;
    Result<void> SetTint(LinearColor tint) noexcept;
    // 로캘 또는 데코레이터 자원이 바뀌었을 때 다시 평가한다. 실패하면 기존 표시를 유지한다.
    Result<void> RefreshText() noexcept;
    void ReleaseElements() noexcept override;

protected:
    Result<SharedPtr<Element>> BuildElement(ObjectRegistry& objects) noexcept override;
    // 글자 레이블은 RichText의 자식이다.
    TextLabel& ResolveTextLabel(Element& element) const noexcept override;

private:
    // 위젯 스타일을 RichText 스타일 집합(기본 집합 + 위젯 스타일)과 데코레이터로 옮긴다.
    Result<void> Apply(RichText& rich, Span<const RichTextStyle> styles,
                       Span<const SharedPtr<RichTextDecorator>> decorators) const noexcept;

    ROCKS_PROPERTY(ReadOnly, Name = "text", Notify, Edit, Category = "Content", MultiLine)
    Text text_;
    ROCKS_PROPERTY(ReadOnly, Name = "fontSize", Notify, Edit, Category = "Appearance", Min = 0,
                   ExclusiveMin)
    float fontSize_ = 16;
    ROCKS_PROPERTY(Name = "tint", Edit, Category = "Appearance", DisplayName = "Color And Opacity")
    LinearColor tint_{1, 1, 1, 1};
    ROCKS_PROPERTY(ReadOnly, Name = "styles", Edit, Category = "Appearance",
                   DisplayName = "Text Styles", ElementTitle = "name",
                   Help = "Named styles the text can apply to spans.")
    Array<RichTextStyle> styles_;
    ROCKS_PROPERTY(ReadOnly, Name = "ellipsis", Notify, Edit, Category = "Clipping", Advanced,
                   Help = "Ends text that does not fit with an ellipsis instead of cutting it off.")
    bool ellipsis_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "selectable", Notify, Edit, Category = "Behavior",
                   Help = "Lets the user select and copy the text.")
    bool selectable_ = false;
    ROCKS_NATIVE() Allocator& allocator_;
    ROCKS_NATIVE() Array<SharedPtr<RichTextDecorator>> decorators_;
    ROCKS_NATIVE() SharedPtr<TextShaper> shaper_;
};

} // namespace rocks::ui
