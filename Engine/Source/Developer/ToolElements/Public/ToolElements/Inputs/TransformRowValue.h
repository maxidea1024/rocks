#pragma once

#include <Core/Math/MathUtility.h>
#include <ToolElements/Inputs/TransformRow.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/RotatorInputBox.h>
#include <UiFramework/Controls/VectorInputBox.h>

namespace rocks::ui {

class TextShaper;

// 변환 입력 값(UE ComponentTransformDetails — Docs/Design/UiToolkit 34.3절 상수 표)이다.
// 값 칸 폭은 성분 125 × 3(최소 = 최대 — 506–507·570–571·629–630행).
inline constexpr float TransformValueWidth = 375.0f;
// 스핀 델타다(471–475행 — 위치 1, 회전 1, 배율 0.0025).
inline constexpr double TransformLocationSpinDelta = 1.0;
inline constexpr double TransformRotationSpinDelta = 1.0;
inline constexpr double TransformScaleSpinDelta = 0.0025;
// 배율 잠금 버튼 왼쪽 여백이다(250–268행 — 투명 체크 상자, 아이콘 Lock·Unlock).
inline constexpr float TransformLockPaddingLeft = 4.0f;
inline constexpr StringView TransformLockToolTip =
    "When locked, all axis values scale together so the object maintains its proportions in all "
    "directions.";
// 비율 고정에서 옛 값이 이 크기 이하이면 다른 축을 고치지 않는다(UE KINDA_SMALL_NUMBER — SAdvanced
// 1351–1369행).
inline constexpr double TransformScaleRatioEpsilon = 1.0e-4;

// 변환 행 하나의 값 입력 설정이다.
struct TransformRowOptions {
    float fontSize = 0;
    // 칸 안 축 색 막대다(디테일 패널은 켠다 — ComponentTransformDetails 585행).
    bool colorAxisLabels = true;
    // 끌기 스핀이다(대상이 여럿이면 끈다 — UE 528·573·653행).
    bool allowSpin = true;
    // 위치 단위(cm) 표시다(UE bDisplayUnitsOnComponentTransforms 기본 false). 회전 °는 늘 보인다.
    bool displayLocationUnits = false;
};

// 변환 행 하나의 값 칸이다(Docs/Design/UiToolkit 34.3·35.6절): 위치·배율은 VectorInputBox 3, 회전은
// RotatorInputBox, 배율 행은 오른쪽에 잠금 버튼(비율 고정)을 둔다. 디테일 격자는 이 요소를 행마다
// 값 칸으로 쓰고, TransformInputBox는 이름 칸·되돌리기와 함께 세 줄로 놓는다.
//
// 배율 잠금(UE 디테일 패널 방식 — VectorInputBox ConstrainVector): 끄는 동안은 끌기 시작 때의
// 비율을 잡아 두고 다른 축을 그 비율로 맞춘다(값이 0을 지나도 비율을 잃지 않는다 — UE
// SliderScaleRatio 1588–1640행). 글자 확정은 새 값 / 옛 값 비율을 다른 축에 곱한다(1863–1865행). 옛
// 값이 TransformScaleRatioEpsilon 이하이면 다른 축을 고치지 않는다.
class ROCKS_TOOLELEMENTS_API TransformRowValue final : public Element {
    ROCKS_UI_ELEMENT(TransformRowValue, Element)

public:
    TransformRowValue(Allocator& allocator, SharedPtr<TextShaper> shaper,
                      Platform platform) noexcept;

    // 한 번만 부른다(두 번째는 AlreadyExists). 행이 잘못되거나 글꼴 크기가 잘못되면
    // InvalidArgument다.
    Result<void> Initialize(TransformRow row, const TransformRowOptions& options) noexcept;

    TransformRow Row() const noexcept;
    // 성분 입력 상자다(회전 행은 RotatorInputBox 안의 상자).
    VectorInputBox* Vector() const noexcept;
    RotatorInputBox* Rotator() const noexcept;

    Result<void> SetComponent(uint32 component, Optional<double> value) noexcept;
    Optional<double> GetComponent(uint32 component) const noexcept;

    // 배율 잠금이다(배율 행만 — 다른 행은 Unsupported). 저장은 호출자 몫이다(설정 키
    // TransformInput.PreserveScaleRatio — UE SelectionDetails.PreserveScaleRatio).
    Result<void> SetPreserveScaleRatio(bool preserve) noexcept;
    bool IsPreserveScaleRatio() const noexcept;
    void SetOnPreserveScaleRatioChanged(Delegate<void(bool)>&& callback) noexcept;

    void SetOnComponentChanged(Delegate<void(uint32, double)>&& callback) noexcept;
    void
    SetOnComponentCommitted(Delegate<void(uint32, double, SpinCommitReason)>&& callback) noexcept;
    void SetOnDragBegin(Delegate<void(uint32)>&& callback) noexcept;
    void SetOnDragEnd(Delegate<void(uint32, double)>&& callback) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    Result<void> BuildLock() noexcept;
    void Constrain(uint32 component, Span<const double> previous, Span<double> next) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    TransformRow row_ = TransformRow::Location;
    SharedPtr<VectorInputBox> vector_;
    SharedPtr<RotatorInputBox> rotator_;
    SharedPtr<CheckBox> lock_;
    SharedPtr<Element> content_;
    bool preserve_ = false;
    // 끌기 시작 때의 성분 값이다(비율 고정 기준 — 끄는 동안만 유효).
    bool dragging_ = false;
    double dragStart_[TransformComponentCount] = {};
    Delegate<void(bool)> preserveChanged_;
    Delegate<void(uint32, double)> changed_;
    Delegate<void(uint32, double, SpinCommitReason)> committed_;
    Delegate<void(uint32)> dragBegin_;
    Delegate<void(uint32, double)> dragEnd_;
};

} // namespace rocks::ui
