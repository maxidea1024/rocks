#pragma once

#include <UiCore/Element.h>
#include <UiCore/SlotPlacement.h>

namespace rocks::ui {

enum class FitMode : uint8 {
    None,
    Fill,
    Fit,
    FitWidth,
    FitHeight,
    Cover,
    User
};

enum class FitDirection : uint8 {
    Both,
    ShrinkOnly,
    GrowOnly
};

// 자식 하나를 할당 영역에 맞춘다. Fit과 Cover는 자식의 종횡비를 유지한다. User 배율에는 방향
// 제한(FitDirection)을 쓰지 않는다(UE SScaleBox UserSpecified와 같다).
//
// 주의: FitWidth·FitHeight는 다른 축에 지난 배율을 곱한 크기를 원한다. 이런 FitBox를 서로
// 안에 겹치거나 원하는 크기를 그대로 할당하는 부모 안에 두면 배치마다 배율이 되먹임되어 크기가
// 계속 커질 수 있다(UE도 같다). 바깥 크기가 고정된 자리에 둔다.
class ROCKS_UIFRAMEWORK_API FitBox : public Element {
    ROCKS_UI_ELEMENT(FitBox, Element)

public:
    explicit FitBox(Allocator& allocator) noexcept;

    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    void SetFit(FitMode mode, FitDirection direction = FitDirection::Both) noexcept;

    Result<void> SetUserScale(float scale) noexcept;

    // 참이면 계산한 배율을 부모 배치 배율(창 DPI·앱 배율·바깥 배율)로 나눠, 자식의 절대 배율이
    // 바깥 배율과 관계없게 한다(UE SScaleBox IgnoreInheritedScale). 모든 방식에 적용된다: None과
    // Fill도 배율 1을 나눠 1/부모 배율이 된다. 예: 창 DPI 2에서 User 배율 2인 자식도 물리 픽셀로
    // 2배다.
    void SetIgnoreInheritedScale(bool ignore) noexcept;

    // 0은 시작, 0.5는 중앙, 1은 끝이다. 넘친 내용에도 같은 정렬을 적용한다. 축별 Fill은 끈다.
    Result<void> SetAlignment(Vec2 alignment) noexcept;

    // UE SScaleBox HAlign·VAlign과 같은 축별 정렬이다. Start·Center·End는 연속 정렬 0·0.5·1과
    // 같다. Fill이면 그 축은 자식에게 "할당 크기 / 배율"을 주고 위치는 0이다(배율은 그대로라
    // 자식이 영역을 꽉 채운다). FitMode::Fill에서는 정렬을 쓰지 않는다. 예: 가로는 채우고 세로는
    // 가운데 — SetAlignment(StackAlignment::Fill, StackAlignment::Center).
    void SetAlignment(StackAlignment horizontal, StackAlignment vertical) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    // 자식 원하는 크기에 곱해 이 상자의 원하는 크기를 만드는 축별 배율이다. layoutScale은 측정
    // 때의 부모 배치 배율이다(배율 무시가 켜졌으면 이것으로 나눈다).
    Vec2 DesiredFactor(float layoutScale) const noexcept;

    float userScale_ = 1;
    FitMode mode_ = FitMode::Fit;
    FitDirection direction_ = FitDirection::Both;
    Vec2 alignment_{0.5f, 0.5f};
    bool fillHorizontal_ = false;
    bool fillVertical_ = false;
    bool ignoreInheritedScale_ = false;
    // FitWidth·FitHeight가 지난 배치에서 정한 배율이다(0은 아직 없음). 원하는 크기의 다른 축에
    // 곱한다(UE SScaleBox::ComputeDesiredSize — 한 축만 맞추면 다른 축은 늘어난 크기를 원한다).
    float measuredFitScale_ = 0;
    // 마지막 측정이 원하는 크기에 곱한 배율이다(0은 아직 없음). 배치는 이 값으로 원하는 크기를 자연
    // 크기로 되돌린다 — 배치 중 measuredFitScale_가 바뀌어도 다시 측정하기 전의 배치가 같은 값을
    // 쓴다(측정은 const라 mutable).
    mutable Vec2 measuredFactor_{};
};

} // namespace rocks::ui
