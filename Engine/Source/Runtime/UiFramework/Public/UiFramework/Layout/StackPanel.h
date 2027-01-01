#pragma once

#include <UiCore/Declarative.h>
#include <UiCore/StackLayout.h>

namespace rocks::ui {

enum class StackDirection : uint8 {
    Horizontal,
    Vertical
};

inline constexpr StackSlot Auto{};
constexpr StackSlot Fill(float weight) noexcept {
    return {.rule = StackSizeRule::Fill, .weight = weight};
}

// 자식을 한 축으로 배치한다. Auto와 FillContent의 기준 크기는 자식의 측정 결과다.
class ROCKS_UIFRAMEWORK_API StackPanel : public Element {
    ROCKS_UI_ELEMENT(StackPanel, Element)

public:
    struct SlotArgs {
        StackSlot size = Auto;
        float padding = 0;
        StackAlignment align = StackAlignment::Fill;
        ElementChild content{};
    };
    struct Args {
        Span<const SlotArgs> slots{};
        bool allowShrink = true;
        ElementArgs common{};
    };

    // Auto 슬롯은 자식의 측정 크기를 쓰고 Fill 슬롯은 남은 공간을 가중치로 나눈다.
    // padding은 네 변의 추가 여백이다. slots가 가리키는 배열은 Build 호출까지 유효해야 한다.
    Result<void> Construct(const Args& args) noexcept;

    StackPanel(Allocator& allocator, StackDirection direction) noexcept;

    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;

    bool RemoveChild(Element& child) noexcept override;

    // 자식과 슬롯을 함께 추가한다. 실패하면 두 배열 모두 기존 상태를 유지한다.
    Result<void> TryAddSlot(const SharedPtr<Element>& child, const StackSlot& slot) noexcept;

    // 표시 중인 자식의 순서와 입력 상태를 유지하면서 새 배치 값을 적용한다.
    Result<void> SetSlotLayout(const Element& child, const StackSlot& slot) noexcept;
    // 자식 칸의 네 변 여백(before·after·crossBefore·crossAfter)을 padding으로 바꾼다(테마 값을 다시
    // 넣는 부품 — Docs/Design/UiToolkit 42.2절 재적용 패턴). 자식이 아니면 NotFound,
    // 음수·비유한이면 InvalidArgument다.
    Result<void> SetSlotPadding(const Element& child, float padding) noexcept;
    // 자식 칸 앞(주축 before) 간격만 바꾼다(테마 간격을 다시 넣는 부품 — 42.2절 재적용 패턴, 앞
    // 자식과의 간격). 자식이 아니면 NotFound, 음수·비유한이면 InvalidArgument다.
    Result<void> SetSlotBefore(const Element& child, float before) noexcept;
    // 자식 칸의 지금 배치 값이다(자식이 아니면 nullptr — 한 변만 바꿔 SetSlotLayout으로 다시 넣는
    // 부품). 다음 칸 변경까지 유효하다.
    const StackSlot* FindSlotLayout(const Element& child) const noexcept;

    bool RemoveSlot(Element& child) noexcept;

    // 접히지 않은 자식 사이에만 주축 간격을 넣는다.
    Result<void> SetSpacing(float spacing) noexcept;
    // 지금 주축 간격이다(테마 간격을 넣은 부품의 시험 — 42.7절).
    float GetSpacing() const noexcept;
    void SetDirection(StackDirection direction) noexcept;

    // 축소를 끄면 가변 슬롯들의 기준 크기 합을 배분할 공간의 하한으로 삼는다.
    void SetAllowShrink(bool allowShrink) noexcept;

    Result<void> Arrange(const Geometry& geometry) noexcept override;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    // 세로 쌓기는 자식마다 같은 폭으로 측정해 높이를 더한다. 가로 쌓기는 배치와 같은 규칙으로 폭을
    // 나눈다. Auto 칸은 원하는 크기이고 나머지는 나눠 받은 폭에서 잰다.
    Vec2 MeasureForWidth(float width) noexcept override;

private:
    // 가로 쌓기를 width에 놓을 때의 크기다.
    Vec2 MeasureRow(float width) noexcept;

    Allocator& allocator_;
    Array<StackSlot> slots_;
    StackDirection direction_;
    float spacing_ = 0;
    bool allowShrink_ = true;
};

} // namespace rocks::ui
