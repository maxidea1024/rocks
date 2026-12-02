#pragma once

#include <Core/Delegate.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks::ui {

class Button;
class Frame;
class RolloutBox;
class SizeBox;
class TextLabel;
class TextShaper;

// 펼침 영역 값이다(UE SExpandableArea — SExpandableArea.cpp: 머리 여백 (4, 2), 본문 여백 1, 화살표
// 뒤 3, 제목 SmallBold, 테두리 "ExpandableArea.Border" = RB(Panel, 4) (StarshipCoreStyle.cpp 581–
// 586행), 펼침 0.1초(RolloutAnimationSeconds — SlateTypes.cpp 420행) CubicOut·접힘 CubicIn).
inline constexpr Vec4 ExpandableHeaderPadding{4, 2, 4, 2};
inline constexpr Vec4 ExpandableBodyPadding{1, 1, 1, 1};
inline constexpr float ExpandableArrowGap = 3;
inline constexpr float ExpandableCornerRadius = 4;
inline constexpr double ExpandableRolloutSeconds = 0.1;

// 펼침 영역이다(Docs/Design/UiToolkit 31.6절 — UE SExpandableArea): 머리(NoBorder 버튼 — 화살표 +
// 제목 또는 머리 내용)와 본문. 머리 누름(Space·Enter 포함)은 애니메이션으로 펼치고 접는다(UE
// SetExpanded_Animated — 펼침 0.1초 CubicOut, 접힘 CubicIn, animate를 끄면 바로). SetExpanded는
// UE처럼 바로 바꾼다(JumpToEnd·JumpToStart). 접히면 본문은 Collapsed이고 본문 안 초점은 머리로
// 옮긴다. UE처럼 프로그램 변경도 OnExpansionChanged를 부른다(notify = false로 끈다 — UMG 위젯은
// 끈다). 최대 높이는 위젯 전체(머리 포함) 원하는 높이를 자른다(UE MaxHeight). 본문 brush를 따로
// 주면 머리만 테두리 brush를 쓴다(UE bBodyDiffers). 자식 0은 머리 버튼, 1은 본문(펼침 상자)이다.
//
// 사용 예:
//   auto area = SharedPtr<ExpandableArea>::TryMake(allocator, allocator, shaper);
//   (void)area.Value()->Initialize({.title = "Transform", .body = transformRows});
class ROCKS_UIFRAMEWORK_API ExpandableArea final : public Element {
    ROCKS_UI_ELEMENT(ExpandableArea, Element)

public:
    struct Args {
        // 제목이다(머리 내용이 있으면 쓰지 않는다 — 제목에는 셰이퍼가 있어야 한다).
        StringView title{};
        SharedPtr<Element> header{};
        SharedPtr<Element> body{};
        bool initiallyCollapsed = false;
        bool animate = true;
        // 0이면 한도 없음이다.
        float maxHeight = 0;
        float minWidth = 0;
        // 테두리 brush(기본 RB(Panel, 4))와 본문 brush(주면 머리만 테두리)다.
        Optional<StyleBrush> border{};
        Optional<StyleBrush> bodyBrush{};
        // 0이면 SmallFontSize(SmallBold)다.
        float fontSize = 0;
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

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    AccessibleState GetAccessibleState() const noexcept override;

private:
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
    StyleBrush border_;
    bool bodyDiffers_ = false;
    bool expanded_ = true;
    bool animate_ = true;
    float maxHeight_ = 0;
    float minWidth_ = 0;
    ExpansionHandler onChanged_;
};

} // namespace rocks::ui
