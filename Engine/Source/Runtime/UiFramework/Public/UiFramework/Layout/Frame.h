#pragma once

#include <Core/Math/Vector4.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <UiCore/Declarative.h>
#include <UiCore/StackLayout.h>
#include <UiCore/Styles/GlassStyle.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks::ui {

// 배경 사각형을 그리는 Element다. 자식 배치는 호출자가 지정한다.
class ROCKS_UIFRAMEWORK_API Frame : public Element {
    ROCKS_UI_ELEMENT(Frame, Element)

public:
    struct Args {
        ElementChild content{};
        Bindable<LinearColor> color{LinearColor{1, 1, 1, 1}};
        Brush brush{};
        Vec4 padding{};
        Bindable<Vec2> desiredSize{};
        // 여백 안 내용 정렬이다(UE SBorder HAlign·VAlign). 비우면 지금 정렬(기본 Fill)을 둔다.
        Optional<StackAlignment> horizontalAlignment{};
        Optional<StackAlignment> verticalAlignment{};
        ElementArgs common{};
    };

    // 한 자식의 배경과 안쪽 여백을 설정한다. color는 다시 그리기만, desiredSize는
    // 레이아웃 측정까지 무효화한다. 고정값과 Bind로 만든 getter를 같은 필드에 쓸 수 있다.
    Result<void> Construct(Args&& args) noexcept;

    explicit Frame(Allocator& allocator) noexcept;

    // Frame은 하나의 내용만 가진다.
    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;

    void SetColor(LinearColor color) noexcept;
    void BindColor(Bindable<LinearColor> source) noexcept;

    // 풀린 brush다. StyleBrush 바탕(SetStyleBrush)을 지운다.
    Result<void> SetBrush(const Brush& brush) noexcept;
    const Brush& GetBrush() const noexcept;
    // 테마로 푸는 바탕이다(UE SBorder BorderImage — Docs/Design/UiToolkit 23.2절). 그릴 때마다 지금
    // 테마·전경색 문맥으로 풀므로 테마를 바꿔도 따라간다. color는 그대로 tint로 곱한다. 칠하지 않는
    // 그릇으로 쓰려면 StyleBrush::None()을 준다 — 기본 brush(Brush{})는 흰 사각형을 그린다. 기본
    // 테마로 풀리지 않는 brush는 InvalidArgument다.
    //
    // 사용 예:
    //   (void)frame->SetStyleBrush(DefaultComboButtonStyle().menuBorder);
    Result<void> SetStyleBrush(const StyleBrush& brush) noexcept;
    const Optional<StyleBrush>& GetStyleBrush() const noexcept;

    // 바탕을 유리로 그린다(Docs/Design/UiToolkit 43.11절). 뒤에 그려진 화면이 흐려져 비치고,
    // brush의 채움 색은 style의 색조 비율(tint.a)만큼만 섞인다. 모서리·그림자·외곽선은 brush의 것
    // 그대로다. 비우면 brush를 그대로 그린다. OnPaint를 다시 정의한 파생 요소(Button 등)는 따르지
    // 않는다. 오류: 잘못된 스타일 InvalidArgument(그대로다), 할당 실패.
    //
    // 채움과 외곽선이 있는 상자(Color, RoundedBox)를 위한 것이다. 그림이나 머티리얼 brush의 그림은
    // 그리지 않는다.
    //
    // 사용 예(떠 있는 입력 칸):
    //   GlassStyle glass;
    //   glass.tint.a = 0.7f;
    //   (void)frame->SetStyleBrush(StyleBrush::RoundedBox(ThemeSlot::Panel, 12));
    //   (void)frame->SetGlass(glass);
    Result<void> SetGlass(const Optional<GlassStyle>& style) noexcept;
    // 유리로 그리면 그 스타일, 아니면 nullptr이다.
    const GlassStyle* GetGlass() const noexcept;

    LinearColor GetColor() const noexcept;

    void SetDesiredSize(Vec2 size) noexcept;
    void BindDesiredSize(Bindable<Vec2> source) noexcept;
    // 지금 desiredSize 값(원하는 크기의 축별 최소 — 0이면 그 축은 내용·여백으로 정한다)이다.
    // 파생 Element가 호출자가 정한 축을 알 때 쓴다(ProgressBar 바닥 크기).
    Vec2 GetDesiredSizeMinimum() const noexcept;

    // x/y/z/w는 각각 왼쪽·위·오른쪽·아래 여백이다.
    Result<void> SetPadding(Vec4 padding) noexcept;
    Vec4 GetPadding() const noexcept;

    // 여백 안에서 내용을 놓는 정렬이다(UE SBorder HAlign·VAlign). 기본은 가로·세로 모두 Fill이다.
    // Fill이 아닌 축은 내용의 원하는 크기(여백 안 크기를 넘지 않게)로 놓는다. 예: 버튼이 글자
    // 줄보다 높을 때 글자를 세로 가운데에 두려면 SetContentAlignment(Fill, Center).
    void SetContentAlignment(StackAlignment horizontal, StackAlignment vertical) noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Vec2 MeasureForWidth(float width) noexcept override;

    Result<void> Arrange(const Geometry& geometry) noexcept override;

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

private:
    Allocator& allocator_;
    Brush brush_;
    Optional<StyleBrush> styleBrush_;
    // 쓰는 요소가 드물어 따로 둔다.
    UniquePtr<GlassStyle> glass_;
    ElementAttribute<LinearColor, InvalidateReason::Paint> color_;
    ElementAttribute<Vec2, InvalidateReason::Layout> desiredSize_;
    Vec4 padding_{};
    StackAlignment horizontal_ = StackAlignment::Fill;
    StackAlignment vertical_ = StackAlignment::Fill;
};

} // namespace rocks::ui
