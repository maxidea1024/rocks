#pragma once

#include <UiCore/Styles/BoxShadow.h>
#include <UiFramework/Effects/ShadowBox.h>
#include <UiWidget/Core/ContentWidget.h>
#include <UiWidget/Effects/WidgetShadowShape.h>

namespace rocks::ui {

// 자식 하나 뒤에 그림자를 그리는 패널 위젯이다(UiFramework ShadowBox — Docs/Design/UiToolkit
// 45.6절 12항). UMG에는 대응이 없다(CSS box-shadow·drop-shadow). 모양은 Box(cornerRadius 둥근
// 상자)나 Content(자식 알파 — 글자·아이콘 모양)다. 위젯은 값 색을 보관하므로 그림자 색은 지정
// 색(ColorRef::Specified)이어야 한다.
//
// 사용 예(아이콘 모양 그림자):
//   (void)widget->SetShadow(ShadowElevationLow);
//   (void)widget->SetShape(ShadowShape::Content);
ROCKS_CLASS()
class ROCKS_UIWIDGET_API ShadowBoxWidget final : public ContentWidget {
    ROCKS_GENERATED_BODY()
public:
    explicit ShadowBoxWidget(Allocator& allocator) noexcept;

    // 그림자다. 값이 유한하지 않거나 blur가 음수이거나 색이 테마 색이면 InvalidArgument다. 모양이
    // Content이면 spread ≠ 0도 InvalidArgument다(drop-shadow에는 spread가 없다). 실패하면 위젯과
    // 요소 값은 그대로다.
    Result<void> SetShadow(const BoxShadow& shadow) noexcept;
    BoxShadow GetShadow() const noexcept;
    // 그림자 상자의 모서리 반경(왼쪽 위부터 시계 방향, Box만 쓴다)이다. 음수·유한하지 않으면
    // InvalidArgument이고 그대로다.
    Result<void> SetCornerRadius(Vec4 corners) noexcept;
    Vec4 GetCornerRadius() const noexcept;
    // 모양이다. 지금 그림자의 spread가 0이 아니면 Content는 InvalidArgument이고 그대로다.
    Result<void> SetShape(ShadowShape shape) noexcept;
    ShadowShape GetShape() const noexcept;

protected:
    TypeId SlotType() const noexcept override;
    Result<SharedPtr<Element>> CreatePanel(Allocator& allocator) noexcept override;
    // 손으로 고친 애셋의 잘못된 값은 요소 상태와 상관없이 같은 규칙으로 읽는다: 모르는 모양은 Box,
    // Content의 spread는 0이다. 그래도 요소가 거부하는 값(무효 그림자·반경)은 요소의 이전 값으로
    // 둔다. 잘못된 상태로 들어갈 때마다 Warning을 한 번 남긴다.
    void ApplyProperties(Element& element) noexcept override;

private:
    ROCKS_PROPERTY(Name = "shape", Edit, Category = "Appearance",
                   Help = "Box casts a rounded rectangle; Content casts the shape of the content.")
    WidgetShadowShape shape_ = WidgetShadowShape::Box;
    ROCKS_PROPERTY(Name = "shadowOffset", Edit, Category = "Appearance") Vec2 shadowOffset_ {};
    ROCKS_PROPERTY(Name = "shadowBlur", Edit, Category = "Appearance", Min = 0)
    float shadowBlur_ = 0;
    // Content 모양은 spread를 받지 않는다(SetShadow가 거부, ApplyProperties는 0으로 읽는다).
    ROCKS_PROPERTY(Name = "shadowSpread", Edit, Category = "Appearance",
                   EnableIf = "shape == WidgetShadowShape::Box",
                   Help = "Grows the box shadow; negative values shrink it.")
    float shadowSpread_ = 0;
    ROCKS_PROPERTY(Name = "shadowColor", Edit, Category = "Appearance")
    LinearColor shadowColor_{0, 0, 0, 0};
    ROCKS_PROPERTY(Name = "cornerRadius", Edit, Category = "Appearance", Min = 0,
                   EnableIf = "shape == WidgetShadowShape::Box")
    Vec4 cornerRadius_{};
    // 잘못된 애셋 값을 알렸는지다(위젯마다 한 번).
    ROCKS_NATIVE() bool invalidWarned_ = false;
};

} // namespace rocks::ui
