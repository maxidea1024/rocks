#pragma once

#include <Core/Delegate.h>
#include <UiCore/Element.h>
#include <UiFramework/Layout/RolloutEasing.h>

namespace rocks::ui {

class UiTimer;

// 펼침 배율 상자다(Docs/Design/UiToolkit 31.2절 — UE SBorder ContentScale·DesiredSizeScale 대응):
// 자식 하나의 원하는 높이에 세로 배율(0..1)을 곱하고, 넘치는 부분은 자른다(자식은 늘 제 원하는
// 높이로 배치된다 — UE처럼 눌러 그리지 않는다). 배율 애니메이션은 Application 프레임 타이머로
// 진행해 주입 시계로 시험이 결정적이다. 트리에 붙지 않았거나 Application이 없으면 끝값으로 바로
// 간다. InlineErrorText·ErrorHint·ExpandableArea가 함께 쓴다.
//
// 사용 예:
//   auto rollout = SharedPtr<RolloutBox>::TryMake(allocator, allocator);
//   (void)rollout.Value()->TryAddChild(body);
//   rollout.Value()->AnimateTo(1.0f, 0.15, RolloutEasing::CubicOut);
class ROCKS_UIFRAMEWORK_API RolloutBox final : public Element {
    ROCKS_UI_ELEMENT(RolloutBox, Element)

public:
    explicit RolloutBox(Allocator& allocator) noexcept;
    ~RolloutBox() noexcept override;

    // 자식은 하나다(둘째는 AlreadyExists).
    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    // 지금 배율이다(0..1).
    float Scale() const noexcept;
    // 배율을 바로 정한다(진행 중인 애니메이션은 멈춘다). 0..1로 자른다 — 비유한이면 무시하고 경고
    // 로그를 남긴다.
    void SetScale(float scale) noexcept;
    // 지금 배율에서 target까지 seconds초 동안 easing으로 움직인다. seconds ≤ 0이거나 비유한이면
    // 바로 끝값이다. target은 0..1로 자른다.
    void AnimateTo(float target, double seconds, RolloutEasing easing) noexcept;
    bool IsAnimating() const noexcept;
    // AnimateTo가 끝값에 닿으면 부른다(애니메이션 없이 바로 끝나도 — 접힘 뒤 자식 접기 등).
    // SetScale은 부르지 않는다.
    void SetOnFinished(Delegate<void()>&& callback) noexcept;
    // 켜면 자식을 받은 영역에 꼭 맞춰 놓는다(기본은 끔 — 자식이 더 높으면 제 높이를 지키고 넘친
    // 부분이 잘린다). 스스로 스크롤하는 목록처럼 받은 높이를 알아야 하는 자식에 쓴다.
    void SetFillAllotted(bool fill) noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    // 자식을 그 폭에서 잰 높이에 배율을 곱한다(Docs/Design/UiToolkit 20.19절).
    Vec2 MeasureForWidth(float width) noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    void Step(double delta) noexcept;
    void Apply(float scale) noexcept;

    float scale_ = 1.0f;
    float from_ = 1.0f;
    float target_ = 1.0f;
    double duration_ = 0;
    double elapsed_ = 0;
    bool fillAllotted_ = false;
    RolloutEasing easing_ = RolloutEasing::Linear;
    Delegate<void()> onFinished_;
    SharedPtr<UiTimer> timer_;
};

} // namespace rocks::ui
