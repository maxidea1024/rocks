#pragma once

#include <Core/Math/Rotator.h>
#include <UiFramework/Controls/VectorInputBox.h>

namespace rocks::ui {

// 회전 입력 성분 수다(Roll·Pitch·Yaw).
inline constexpr uint32 RotatorComponentCount = 3;
// 성분 번호다(Docs/Design/UiToolkit 34.2절 — UE SNumericRotatorInputBox 축 순서: X Roll, Y Pitch,
// Z Yaw).
inline constexpr uint32 RotatorRollComponent = 0;
inline constexpr uint32 RotatorPitchComponent = 1;
inline constexpr uint32 RotatorYawComponent = 2;
// 회전 입력 기본값이다(UE SRotatorInputBox.h — AllowSpin true, SpinDelta 1, LinearDeltaSensitivity
// 1).
inline constexpr bool RotatorAllowSpinDefault = true;
inline constexpr double RotatorSpinDelta = 1.0;
inline constexpr int32 RotatorLinearDeltaSensitivity = 1;

// 회전 입력 설정이다(34.2절).
struct RotatorInputOptions {
    // 칸 안 좁은 축 색 막대다(UE bColorAxisLabels — 기본 false; 디테일 패널·변환 입력은 켠다).
    bool colorAxisLabels = false;
    bool allowSpin = RotatorAllowSpinDefault;
    // 성분 토글을 보인다(UE DisplayToggle).
    bool displayToggle = false;
    // 칸 표시 순서다(성분 번호 0–2의 순열 — UE Swizzle의 앞 셋, 넷째 값은 쓰지 않는다).
    uint32 swizzle[RotatorComponentCount] = {0, 1, 2};
    // 도(°) 단위를 보인다(UE 디테일 패널 TNumericUnitTypeInterface(Degrees)).
    bool displayUnits = true;
};

// 회전 입력이다(Docs/Design/UiToolkit 34.2절 — UE SNumericRotatorInputBox<T>). VectorInputBox 성분
// 셋을 UE 순서(Roll·Pitch·Yaw)로 두고, 이름은 툴팁 접두("Roll: 값"), 칸 안은 colorAxisLabels일 때
// 축 색 막대(X 빨강·Y 초록·Z 파랑)다. 값은 Rotator<double>(pitch·yaw·roll — Core 수학, UE 회전
// 규칙)로 주고받는다. 성분을 비우면(Optional 없음) 여러 값이 섞인 것이고 "Multiple Values"를 보인다
// — 그때는 회전 콜백을 부르지 않고 성분 콜백만 부른다(섞인 값을 0으로 채우지 않는다).
//
// 사용 예:
//   auto box = SharedPtr<RotatorInputBox>::TryMake(allocator, allocator, shaper, platform);
//   (void)box.Value()->Initialize(fontSize, {.colorAxisLabels = true});
//   (void)box.Value()->SetRotator(Rotator<double>(0.0, 90.0, 0.0));
//   box.Value()->SetOnRotatorCommitted(Delegate<void(const Rotator<double>&,
//   SpinCommitReason)>::...);
class ROCKS_UIFRAMEWORK_API RotatorInputBox final : public Element {
    ROCKS_UI_ELEMENT(RotatorInputBox, Element)

public:
    RotatorInputBox(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept;

    // 한 번만 부른다(두 번째는 AlreadyExists). swizzle이 0–2의 순열이 아니거나 글꼴 크기가 잘못되면
    // InvalidArgument다.
    Result<void> Initialize(float fontSize, const RotatorInputOptions& options = {}) noexcept;

    // 안의 벡터 입력이다(Initialize 전에는 null).
    VectorInputBox* Vector() const noexcept;

    // 세 성분을 준다(섞임 없음).
    Result<void> SetRotator(const Rotator<double>& rotator) noexcept;
    // 세 성분이 모두 정해져 있으면 그 회전이다(아니면 빈 값).
    Optional<Rotator<double>> GetRotator() const noexcept;
    // 성분 하나를 준다(비우면 섞인 값). 번호가 범위 밖이면 InvalidArgument다.
    Result<void> SetComponent(uint32 component, Optional<double> value) noexcept;
    Optional<double> GetComponent(uint32 component) const noexcept;

    // 슬라이더 범위를 정한다 — UE처럼 값 범위도 같이 정한다(글자 입력도 잘린다 — SRotatorInputBox.h
    // 187–190행). 값 범위만 따로 넓히려면 그 뒤 SetValueRange를 부른다(정한 순서대로 마지막이
    // 이긴다).
    Result<void> SetSliderRange(Optional<double> minimum, Optional<double> maximum) noexcept;
    // 세 성분의 값 범위만 정한다(글자 입력·끌기가 이 범위로 잘린다 — 빈 값은 그쪽 끝 없음). 최소가
    // 최대보다 크거나 비유한이면 InvalidArgument이고 그대로다. Initialize 전이면 NotReady다.
    Result<void> SetValueRange(Optional<double> minimum, Optional<double> maximum) noexcept;
    // 도(°) 단위 표시를 켜고 끈다.
    Result<void> SetDisplayUnits(bool display) noexcept;

    // 세 성분이 모두 정해졌을 때만 부른다.
    void SetOnRotatorChanged(Delegate<void(const Rotator<double>&)>&& callback) noexcept;
    void SetOnRotatorCommitted(
        Delegate<void(const Rotator<double>&, SpinCommitReason)>&& callback) noexcept;
    // 성분마다 부른다(UE OnRoll/Pitch/YawChanged·Committed — 번호는 Rotator*Component).
    void SetOnComponentChanged(Delegate<void(uint32, double)>&& callback) noexcept;
    void
    SetOnComponentCommitted(Delegate<void(uint32, double, SpinCommitReason)>&& callback) noexcept;
    // 끌기 시작·끝이다(UE OnBeginSliderMovement·OnEndSliderMovement).
    void SetOnBeginSliderMovement(Delegate<void(uint32)>&& callback) noexcept;
    void SetOnEndSliderMovement(Delegate<void(uint32, double)>&& callback) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    void HandleChanged(uint32 component, double value) noexcept;
    void HandleCommitted(uint32 component, double value, SpinCommitReason reason) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    SharedPtr<VectorInputBox> vector_;
    Delegate<void(const Rotator<double>&)> rotatorChanged_;
    Delegate<void(const Rotator<double>&, SpinCommitReason)> rotatorCommitted_;
    Delegate<void(uint32, double)> componentChanged_;
    Delegate<void(uint32, double, SpinCommitReason)> componentCommitted_;
    Delegate<void(uint32)> beginSlider_;
    Delegate<void(uint32, double)> endSlider_;
};

} // namespace rocks::ui
