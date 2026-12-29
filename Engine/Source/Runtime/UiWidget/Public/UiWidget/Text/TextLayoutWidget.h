#pragma once

#include <UiFramework/Text/TextLabel.h>
#include <UiWidget/Core/Widget.h>
#include <UiWidget/Text/WidgetTextJustify.h>
#include <UiWidget/Text/WidgetTextWrapPolicy.h>

namespace rocks::ui {

// 일반 본문, 서식 있는 본문, 편집 컨트롤이 공유하는 문단 배치 설정이다.
// 너비는 DPI 적용 전의 논리 단위다. 셰이핑이 끝난 뒤에도 줄바꿈과 가로 정렬을 바꿀 수 있다.
ROCKS_CLASS(Abstract)
class ROCKS_UIWIDGET_API TextLayoutWidget : public Widget {
    ROCKS_GENERATED_BODY()
public:
    // 0이면 고정 너비 제한을 해제한다. 자동 줄바꿈과 함께 쓰면 더 좁은 폭을 따른다.
    Result<void> SetWrapWidth(float width) noexcept;
    float WrapWidth() const noexcept;
    // 부모가 할당한 너비가 바뀌면 새 너비에 맞춰 줄을 나눈다.
    Result<void> SetAutoWrapText(bool enabled) noexcept;
    bool AutoWrapText() const noexcept;
    // 긴 단어의 중간에서 줄바꿈을 허용할지 결정한다. 합성 문자 한 덩어리는 항상 한 줄에 남긴다.
    Result<void> SetWrapPolicy(text::TextWrapPolicy policy) noexcept;
    text::TextWrapPolicy WrapPolicy() const noexcept;
    // 정렬은 각 줄에 적용하며 셰이퍼가 정한 문단 방향과 글자 순서를 유지한다.
    Result<void> SetJustification(text::TextAlignment alignment) noexcept;
    text::TextAlignment Justification() const noexcept;

    // 왼쪽·위·오른쪽·아래 여백이다. 줄바꿈 너비와 정렬 기준은 여백 안쪽 공간을 따른다.
    Result<void> SetMargin(Vec4 margin) noexcept;
    Vec4 Margin() const noexcept;
    // 내용이 짧아져도 부모 측정에 제시할 최소 너비다. 줄을 나누는 폭은 바꾸지 않는다.
    Result<void> SetMinDesiredWidth(float width) noexcept;
    // 1은 셰이퍼의 기본 줄 높이다. 마지막 줄 옵션을 끄면 마지막 줄 아래에는 추가 간격을 두지
    // 않는다.
    Result<void> SetLineHeightPercentage(float scale) noexcept;
    Result<void> SetApplyLineHeightToBottomLine(bool enabled) noexcept;
    // 그림자는 기존 글리프 아틀라스와 투명도를 사용한다. 알파 0이면 그리기를 생략한다.
    Result<void> SetTextShadow(Vec2 offset, LinearColor color) noexcept;
    // 글자 외곽선이다(UE FSlateFontInfo::OutlineSettings — Docs/Design/UiToolkit 45.2절 11항).
    // 위젯은 값 색을 보관하므로 색은 지정 색(ColorRef::Specified)이어야 한다. 테마 색이거나 두께가
    // 0–MaxFontOutlineSize 밖이면 InvalidArgument다.
    //
    // 사용 예:
    //   (void)score->SetTextOutline({.size = 2, .applyToDropShadows = true});
    Result<void> SetTextOutline(const FontOutline& outline) noexcept;
    FontOutline TextOutline() const noexcept;
    void SetTextDecoration(bool underline, bool strikeThrough) noexcept;
    // 글꼴 에셋을 아직 읽는 중이라 글자를 보이지 않는지다(Docs/Design/UiToolkit 53.21.4절).
    // 준비되면 스스로 보인다. Element가 없으면 거짓이다.
    //
    // 사용 예(글자가 보일 때까지 화면을 가린다):
    //   if (!title.IsTextPending()) { OpenCurtain(); }
    bool IsTextPending() const noexcept;

protected:
    // 편집 컨트롤처럼 루트가 글자 요소를 감싸는 경우 내부 레이블을 반환한다.
    virtual TextLabel& ResolveTextLabel(Element& element) const noexcept;
    Result<void> ApplyTextLayout(TextLabel& label) const noexcept;

private:
    Result<void> SetLayout(float width, text::TextAlignment alignment, bool automatic,
                           text::TextWrapPolicy policy) noexcept;

    Result<void> SetParagraph(const text::ParagraphMetrics& metrics) noexcept;
    ROCKS_PROPERTY(ReadOnly, Name = "minDesiredWidth", Edit, Category = "Appearance", Min = 0)
    float minDesiredWidth_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "margin", Edit, Category = "Appearance", Advanced, Min = 0)
    Vec4 margin_{};
    ROCKS_PROPERTY(ReadOnly, Name = "lineHeightPercentage", Edit, Category = "Appearance", Advanced,
                   Min = 0, ExclusiveMin)
    float lineHeightPercentage_ = 1;
    ROCKS_PROPERTY(ReadOnly, Name = "applyLineHeightToBottomLine", Edit, Category = "Appearance",
                   Advanced)
    bool applyLineHeightToBottomLine_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "shadowOffset", Edit, Category = "Appearance")
    Vec2 shadowOffset_{};
    ROCKS_PROPERTY(ReadOnly, Name = "shadowColor", Edit, Category = "Appearance")
    LinearColor shadowColor_{0, 0, 0, 0};
    ROCKS_PROPERTY(ReadOnly, Name = "outlineSize", Edit, Category = "Appearance|Outline", Min = 0)
    float outlineSize_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "outlineColor", Edit, Category = "Appearance|Outline",
                   EnableIf = "outlineSize > 0")
    LinearColor outlineColor_{0, 0, 0, 1};
    ROCKS_PROPERTY(ReadOnly, Name = "outlineMitered", Edit, Category = "Appearance|Outline",
                   DisplayName = "Mitered Corners", EnableIf = "outlineSize > 0")
    bool outlineMitered_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "outlineSeparateFillAlpha", Edit,
                   Category = "Appearance|Outline", DisplayName = "Separate Fill Alpha",
                   EnableIf = "outlineSize > 0")
    bool outlineSeparateFillAlpha_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "outlineApplyToDropShadows", Edit,
                   Category = "Appearance|Outline", DisplayName = "Apply Outline To Drop Shadows",
                   EnableIf = "outlineSize > 0")
    bool outlineApplyToDropShadows_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "underline", Edit, Category = "Appearance")
    bool underline_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "strikeThrough", Edit, Category = "Appearance")
    bool strikeThrough_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "justification", Edit, Category = "Appearance")
    WidgetTextJustify justification_ = WidgetTextJustify::Left;
    ROCKS_PROPERTY(ReadOnly, Name = "wrapPolicy", Edit, Category = "Wrapping", Advanced,
                   DisplayName = "Wrapping Policy")
    WidgetTextWrapPolicy wrapPolicy_ = WidgetTextWrapPolicy::WordOrCluster;
    ROCKS_PROPERTY(ReadOnly, Name = "autoWrapText", Edit, Category = "Wrapping")
    bool autoWrapText_ = false;
    // 자동 줄바꿈이 켜져 있어도 0이 아니면 상한으로 남는다(UE CalculateWrappingWidth와 같다).
    ROCKS_PROPERTY(ReadOnly, Name = "wrapWidth", Edit, Category = "Wrapping",
                   DisplayName = "Wrap Text At", Min = 0,
                   Help = "Wraps lines at this width; 0 means no fixed width. With Auto Wrap Text "
                          "on, the smaller of this and the available width wins.")
    float wrapWidth_ = 0;
};

} // namespace rocks::ui
