#pragma once

#include <Core/Delegate.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/ExpandableAreaStyle.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks::ui {

class Button;
class Frame;
class RolloutBox;
class SizeBox;
class StackPanel;
class TextLabel;
class TextShaper;

// 펼침 영역이다(Docs/Design/UiToolkit 31.6절 — UE SExpandableArea): 머리(NoBorder 버튼 — 화살표 +
// 제목 또는 머리 내용)와 본문. 머리 누름(Space·Enter 포함)은 애니메이션으로 펼치고 접는다(UE
// SetExpanded_Animated — 펼침 0.1초 CubicOut, 접힘 CubicIn, animate를 끄면 바로). SetExpanded는
// UE처럼 바로 바꾼다(JumpToEnd·JumpToStart). 접히면 본문은 Collapsed이고 본문 안 초점은 머리로
// 옮긴다. UE처럼 프로그램 변경도 OnExpansionChanged를 부른다(notify = false로 끈다 — UMG 위젯은
// 끈다). 최대 높이는 위젯 전체(머리 포함) 원하는 높이를 자른다(UE MaxHeight). 본문 brush를 따로
// 주면 머리만 테두리 brush를 쓴다(UE bBodyDiffers). 자식 0은 머리 버튼, 1은 본문(펼침 상자)이다.
// 여백·화살표 뒤 간격·테두리·펼침 시간은 ExpandableAreaStyle(31.10절)이다 — SetStyle로 주지 않으면
// 활성 앱 스타일 "ExpandableArea"(없으면 DefaultExpandableAreaStyle)다. Args::border는 스타일
// 테두리보다 앞선다.
//
// 사용 예:
//   auto area = SharedPtr<ExpandableArea>::TryMake(allocator, allocator, shaper);
//   (void)area.Value()->Initialize({.title = Loc("Details.Transform", "Transform"),
//                                   .body = transformRows});
class ROCKS_UIFRAMEWORK_API ExpandableArea final : public Element {
    ROCKS_UI_ELEMENT(ExpandableArea, Element)

public:
    struct Args {
        // 제목이다(창의 언어를 따른다. 머리 내용이 있으면 쓰지 않는다 — 제목에는 셰이퍼가 있어야
        // 한다).
        Text title{};
        SharedPtr<Element> header{};
        SharedPtr<Element> body{};
        bool initiallyCollapsed = false;
        bool animate = true;
        // 0이면 한도 없음이다.
        float maxHeight = 0;
        float minWidth = 0;
        // 테두리 brush(주면 스타일 테두리 대신 — 스타일 기본 RB(Panel, 4))와 본문 brush(주면 머리만
        // 테두리)다.
        Optional<StyleBrush> border{};
        Optional<StyleBrush> bodyBrush{};
        // 0이면 SmallFontSize(SmallBold)다.
        float fontSize = 0;
        // 본문이 머리 아래 남은 높이를 모두 쓴다(UE SExpandableArea 본문 칸의 FillHeight). 끄면
        // 본문은 제 높이를 지킨다. 트리나 목록처럼 스스로 스크롤하는 본문을 분할 막대 칸에 둘 때
        // 켠다.
        bool fillBody = false;
    };
    using ExpansionHandler = Delegate<void(bool)>;

    // shaper는 제목을 쓸 때만 필요하다(nullptr 가능).
    ExpandableArea(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~ExpandableArea() noexcept override;

    // 한 번만 부른다(AlreadyExists). 제목이 있는데 셰이퍼가 없거나, 최대 높이·최소 폭·글꼴 크기가
    // 음수·비유한이면 InvalidArgument, 셰이핑·할당 실패는 그 오류다.
    Result<void> Initialize(Args&& args) noexcept;
    // 머리·본문 내용을 바꾼다(빈 포인터는 비우기). Initialize 전이면 NotReady다.
    Result<void> SetHeaderContent(SharedPtr<Element> content) noexcept;
    Result<void> SetBodyContent(SharedPtr<Element> content) noexcept;
    // 내용을 담는 칸이다(UMG 위젯이 자식을 붙인다 — Initialize 전이면 nullptr).
    SizeBox* HeaderSlot() const noexcept;
    SizeBox* BodySlot() const noexcept;
    // 바로 바꾼다(애니메이션 없음 — UE SExpandableArea::SetExpanded).
    void SetExpanded(bool expanded, bool notify = true) noexcept;
    bool IsExpanded() const noexcept;
    void SetOnExpansionChanged(ExpansionHandler&& handler) noexcept;
    Button* HeaderButton() const noexcept;
    RolloutBox* Rollout() const noexcept;
    // 지금 테두리 brush다(Args::border가 있으면 그것, 없으면 스타일 border).
    const StyleBrush& Border() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    // 머리와 펼친 본문을 그 폭에서 잰다. 최대 높이와 최소 폭은 원하는 크기와 같이 적용한다.
    Vec2 MeasureForWidth(float width) noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    AccessibleState GetAccessibleState() const noexcept override;
    // 명시 스타일이다(앱 스타일보다 앞선다). 여백·간격·시간이 음수·비유한이면 InvalidArgument다.
    Result<void> SetStyle(const ExpandableAreaStyle& style) noexcept;
    const ExpandableAreaStyle& GetStyle() const noexcept;

protected:
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    // 머리와 본문의 크기로 전체 크기를 정한다.
    Vec2 CombinedSize(Vec2 head, Vec2 body) const noexcept;
    // 스타일을 바꾼다(명시 표시는 건드리지 않는다 — 만든 뒤면 머리·본문·화살표 칸에도 적용).
    Result<void> ApplyExpandableStyle(const ExpandableAreaStyle& style) noexcept;
    Result<void> ApplyArrow() noexcept;
    void ChangeExpansion(bool expanded, bool notify, bool animate) noexcept;
    void MoveFocusOutOfBody() noexcept;
    Result<void> ReplaceContent(SizeBox& slot, SharedPtr<Element> content) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<Button> header_;
    SharedPtr<Frame> arrow_;
    SharedPtr<SizeBox> headerSlot_;
    SharedPtr<RolloutBox> rollout_;
    SharedPtr<Frame> bodyFrame_;
    SharedPtr<SizeBox> bodySlot_;
    SharedPtr<StackPanel> row_;
    StyleBrush border_;
    Optional<StyleBrush> borderOverride_{};
    // 멤버 기본값이 기본 스타일이다(DefaultExpandableAreaStyle과 같다).
    ExpandableAreaStyle style_{};
    bool styleExplicit_ = false;
    bool bodyDiffers_ = false;
    bool fillBody_ = false;
    bool expanded_ = true;
    bool animate_ = true;
    float maxHeight_ = 0;
    float minWidth_ = 0;
    ExpansionHandler onChanged_;
};

} // namespace rocks::ui
