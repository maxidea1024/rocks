#pragma once

#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <ToolElements/Inputs/TransformRow.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/RotatorInputBox.h>
#include <UiFramework/Controls/VectorInputBox.h>

namespace rocks::ui {

class Frame;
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
inline constexpr TextLiteral TransformLockToolTip =
    Loc("ToolElements.TransformInput.LockToolTip",
        "When locked, all axis values scale together so the object maintains its proportions in "
        "all directions.");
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
    // 위치 단위(cm) 기호 표시다(UE bDisplayUnitsOnComponentTransforms 기본 false). 꺼도 "1m"
    // 입력은 받는다(24.4절 단위 숨김 — UE는 받지 않는다). 회전 °는 늘 보인다.
    bool displayLocationUnits = false;
    // 값 칸이 받은 폭을 채운다(디테일 격자 — 다른 행의 값 칸과 오른쪽 끝을 맞춘다, Rocks
    // 개선 35.11). 끄면 UE처럼 성분 125 × 3 고정이다(TransformInputBox).
    bool fillWidth = false;
    // 배율 잠금 버튼을 값 칸 안 오른쪽에 둔다. 끄면 만들기만 하고 ScaleLock()으로 내준다(디테일
    // 격자는 UE처럼 이름 칸에 둔다 — ComponentTransformDetails 249–268행).
    bool embedScaleLock = true;
    // 배율 잠금일 때 다른 축을 비율로 맞춘다(Docs/Design/UiToolkit 34.3절 개정 5). 끄면 잠금 버튼은
    // 상태·아이콘·알림만 바꾸고 성분 콜백은 사용자가 바꾼 성분 하나만 부른다 — 값 하나가 대상
    // 여럿을 대표해 호출자가 대상마다 비율을 맞출 때 끈다(RocksStrata 29장 ST6d2c2).
    bool constrainScale = true;
};

// 변환 행 하나의 값 칸이다(Docs/Design/UiToolkit 34.3·35.6절): 위치·배율은 VectorInputBox 3, 회전은
// RotatorInputBox, 배율 행은 오른쪽에 잠금 버튼(비율 고정)을 둔다. 디테일 격자는 이 요소를 행마다
// 값 칸으로 쓰고, TransformInputBox는 이름 칸·되돌리기와 함께 세 줄로 놓는다.
//
// 배율 잠금(UE 디테일 패널 방식 — VectorInputBox ConstrainVector): 끄는 동안은 끌기 시작 때의
// 비율을 잡아 두고 다른 축을 그 비율로 맞춘다(값이 0을 지나도 비율을 잃지 않는다 — UE
// SliderScaleRatio 1588–1640행). 글자 확정은 새 값 / 옛 값 비율을 다른 축에 곱한다(1863–1865행). 옛
// 값이 TransformScaleRatioEpsilon 이하이면 다른 축을 고치지 않는다. 비율로 바뀐 다른 축도 성분
// 콜백을 부른다(사용자가 바꾼 성분 먼저, 나머지는 번호 순서 — 같은 사유). 회전 행의 콜백은
// RotatorInputBox 콜백으로 잇는다(Rotator()로 꺼낸 상자의 Rotator 콜백도 그대로 쓸 수 있다).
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

    // 성분 하나를 준다(비우면 섞인 값 — 콜백은 부르지 않는다). 번호가 범위 밖이면 InvalidArgument,
    // Initialize 전이면 NotReady, 비유한 값은 칸의 오류다. 칸은 형식·범위로 맞춘다.
    Result<void> SetComponent(uint32 component, Optional<double> value) noexcept;
    // 칸이 지금 가진 성분이다(섞인 값·범위 밖 번호는 빈 값).
    Optional<double> GetComponent(uint32 component) const noexcept;
    // 실행 중 스핀 허용이다(대상이 여럿이면 끈다 — Docs/Design/UiToolkit 34.3절). 스핀 없이 만든
    // 행(allowSpin false)에 켜기는 Unsupported다.
    Result<void> SetAllowSpin(bool allow) noexcept;

    // 배율 잠금이다(배율 행만 — 다른 행은 Unsupported). 저장은 호출자 몫이다(설정 키
    // TransformInput.PreserveScaleRatio — UE SelectionDetails.PreserveScaleRatio).
    Result<void> SetPreserveScaleRatio(bool preserve) noexcept;
    bool IsPreserveScaleRatio() const noexcept;
    // 배율 잠금 버튼이다(배율 행만 — 다른 행은 빈 값). embedScaleLock이 거짓이면 호출자가 놓는다(이
    // 값 요소보다 오래 쓰지 않는다 — 누름이 이 요소의 비율 고정을 바꾼다).
    SharedPtr<CheckBox> ScaleLock() const noexcept;
    void SetOnPreserveScaleRatioChanged(Delegate<void(bool)>&& callback) noexcept;

    // 사용자 입력(끌기·글자) 콜백이다 — 성분 번호와 칸이 맞춘 값. 배율 잠금이면 비율로 바뀐 다른
    // 축도 부른다. 코드가 준 값(SetComponent)은 부르지 않는다. 잡은 대상은 이 요소보다 오래 살아야
    // 한다.
    void SetOnComponentChanged(Delegate<void(uint32, double)>&& callback) noexcept;
    void
    SetOnComponentCommitted(Delegate<void(uint32, double, SpinCommitReason)>&& callback) noexcept;
    // 끌기 시작·끝이다(성분 번호, 끝은 마지막 값 — Transaction 묶음에 쓴다).
    void SetOnDragBegin(Delegate<void(uint32)>&& callback) noexcept;
    void SetOnDragEnd(Delegate<void(uint32, double)>&& callback) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    Result<void> BuildLock() noexcept;
    void Constrain(uint32 component, Span<const double> previous, Span<double> next) noexcept;
    void WireRotator() noexcept;
    void WireVector() noexcept;
    void BeginDrag(uint32 component) noexcept;
    // 비율 고정으로 바뀐 다른 축을 알린다(reason이 비면 Changed).
    void ReportConstrained(Span<const double> values, Optional<SpinCommitReason> reason) noexcept;
    void SetLockIcon(bool locked) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    TransformRow row_ = TransformRow::Location;
    SharedPtr<VectorInputBox> vector_;
    SharedPtr<RotatorInputBox> rotator_;
    SharedPtr<CheckBox> lock_;
    SharedPtr<Frame> lockIcon_;
    SharedPtr<Element> content_;
    bool preserve_ = false;
    // 잠금일 때 다른 축을 비율로 맞추는지다(TransformRowOptions::constrainScale).
    bool constrainScale_ = true;
    // 끌기 시작 때의 성분 값이다(비율 고정 기준 — 끄는 동안만 유효).
    bool dragging_ = false;
    double dragStart_[TransformComponentCount] = {};
    // 마지막 Constrain이 다른 축을 바꾼 성분이다(알림 뒤 비운다).
    Optional<uint32> constrained_{};
    Delegate<void(bool)> preserveChanged_;
    Delegate<void(uint32, double)> changed_;
    Delegate<void(uint32, double, SpinCommitReason)> committed_;
    Delegate<void(uint32)> dragBegin_;
    Delegate<void(uint32, double)> dragEnd_;
};

} // namespace rocks::ui
