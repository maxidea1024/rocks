#pragma once

#include <UiFramework/Layout/StackPanel.h>
#include <UiCore/SlotPlacement.h>

namespace rocks::ui {

// forceNewLine이 켜져 있으면 현재 항목부터 새 줄을 시작한다. 한도보다 임계값이 크면
// 항목 하나가 한 줄을 차지한다. 두 설정을 함께 지정하면 명시적인 새 줄 시작이 우선한다.
struct ROCKS_UIFRAMEWORK_API WrapSlot {
    bool forceNewLine = false;
    bool fillEmptySpace = false;
    float fillLineWhenSizeLessThan = 0;
    SlotPlacement placement{};
    // 켜면 줄보다 긴 항목을 줄 길이로 줄인다(UE SWrapBox에는 없다 — 긴 항목은 한도 밖으로 넘친다).
    // 줄일 수 있는 내용에 쓴다: 말줄임하는 글, 채움 칸이 있는 상자. SetUseAllottedSize를 켠
    // WrapStack이면 폭이 정해진 자리(채움 칸)에 둔다. 내용 폭을 따르는 자리에서는 원하는 폭이 지난
    // 할당 폭을 넘지 않아, 한 번 좁아지면 스스로 넓어지지 못한다.
    // 예: 좁은 패널의 체크 상자 줄 — TryAddSlot(check, {.shrinksToLine = true}).
    bool shrinksToLine = false;

    bool IsValid() const noexcept;
};

// 주축의 한도에 맞춰 자식을 여러 줄로 배치한다. 한 줄의 교차축 크기는 가장 큰 자식을 따른다.
class ROCKS_UIFRAMEWORK_API WrapStack : public Element {
    ROCKS_UI_ELEMENT(WrapStack, Element)

public:
    explicit WrapStack(Allocator& allocator,
                       StackDirection direction = StackDirection::Horizontal) noexcept;

    Result<void> TryAddSlot(const SharedPtr<Element>& child, WrapSlot slot) noexcept;
    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    Result<void> SetSlot(Element& child, const WrapSlot& slot) noexcept;
    bool RemoveChild(Element& child) noexcept override;

    Result<void> SetPreferredExtent(float extent) noexcept;
    Result<void> SetSpacing(Vec2 spacing) noexcept;
    void SetUseAllottedSize(bool enabled) noexcept;

    // 줄 정렬이다(UE SWrapBox HAlign, 기본 Start). 가로 Wrap에만 쓴다. End·Center는 줄 시작을
    // 할당 폭 기준으로 옮기고(정수로 내림), Fill은 줄의 slot 폭을 간격을 뺀 비율로 늘려 할당 폭을
    // 채운다. 예: 도구 단추 줄을 가운데 모으기 — SetLineAlignment(StackAlignment::Center).
    void SetLineAlignment(StackAlignment alignment) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    // 배치된 폭으로 줄을 나누면(SetUseAllottedSize) width에서 나눈 크기다.
    Vec2 MeasureForWidth(float width) noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

protected:
    // UE SWrapBox는 slot 자리만 뒤집고 slot 안 정렬은 늘 왼쪽→오른쪽이다(47.3.2절).
    FlowDirection SlotFlowDirection() const noexcept override;

private:
    struct Line {
        usize end;
        usize last;
        // 간격을 포함한 주축 길이다. 마지막 자식이 빈 자리 채움이면 한도다.
        double length;
        float breadth;
        // 줄 안 간격의 합이다.
        double gaps;
    };

    // 줄 길이 한도 limit으로 나눈 전체 크기다.
    Vec2 MeasureLines(float limit) const noexcept;
    Line MeasureLine(usize begin, float limit) const noexcept;

    Array<WrapSlot> slots_;
    StackDirection direction_;
    Vec2 spacing_{};
    float preferredExtent_ = 100;
    float allottedExtent_ = 0;
    bool hasAllottedExtent_ = false;
    bool useAllottedSize_ = false;
    StackAlignment lineAlignment_ = StackAlignment::Start;
};

} // namespace rocks::ui
