#pragma once

#include <Localization/Loc.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/VectorInputOptions.h>

namespace rocks::ui {

// 성분 칸의 미정 글자다(UE SVectorInputBox "Multiple Values").
inline constexpr TextLiteral VectorMultipleValuesText =
    Loc("UiFramework.VectorInputBox.MultipleValues", "Multiple Values");
// 성분 칸 끌기 기본값이다(UE SVectorInputBox SpinDelta·LinearDeltaSensitivity 기본 1).
inline constexpr double VectorDefaultSpinDelta = 1.0;
inline constexpr int32 VectorDefaultLinearDeltaSensitivity = 1;

// 벡터 입력이다(UE SNumericVectorInputBox — Docs/Design/UiToolkit 24.7절). 성분 2–4개마다 숫자 입력
// 칸을 가로로 같은 폭씩 둔다. 성분 값은 따로 비울 수 있고(여러 대상을 골라 값이 다름 — "Multiple
// Values"), 축 색 레이블·표시 순서·토글·비율 고정을 둘 수 있다. 사건은 성분 번호(swizzle과 무관)를
// 싣는다.
//
// 사용 예:
//   auto box = SharedPtr<VectorInputBox>::TryMake(allocator, allocator, shaper, platform);
//   (void)box.Value()->Initialize(NormalFontSize, {.allowSpin = true, .colorAxisLabels = true});
//   const double location[] = {0, 100, 50};
//   (void)box.Value()->SetVector(location);
//   box.Value()->SetOnVectorCommitted(
//       Delegate<void(Span<const double>, SpinCommitReason)>::CreateLambda(...));
class ROCKS_UIFRAMEWORK_API VectorInputBox final : public Element {
    ROCKS_UI_ELEMENT(VectorInputBox, Element)

public:
    // 비율 고정이다(UE FOnConstrainVector): 바뀐 성분 번호, 옛 벡터, 고칠 새 벡터(그 성분만 바뀜).
    using ConstrainVector =
        Delegate<void(uint32 component, Span<const double> previous, Span<double> next)>;

    VectorInputBox(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept;
    ~VectorInputBox() noexcept override;

    // 성분 칸을 만든다. 한 번만 부른다. 성분 수가 2–4가 아니거나 swizzle이 순열이 아니면
    // InvalidArgument다.
    Result<void> Initialize(float fontSize, const VectorInputOptions& options) noexcept;

    uint32 ComponentCount() const noexcept;
    // 성분 칸이다(성분 번호 — 범위 밖·Initialize 전이면 nullptr).
    NumericEntryBox* Entry(uint32 component) const noexcept;

    // 성분 값(비우면 미정)이다. 범위 밖 성분이면 InvalidArgument다.
    Result<void> SetComponent(uint32 component, Optional<double> value) noexcept;
    Optional<double> Component(uint32 component) const noexcept;
    // 모든 성분 값이다. 수가 성분 수와 다르면 InvalidArgument다.
    Result<void> SetVector(Span<const double> values) noexcept;
    // 모든 성분이 값이 있는지다.
    bool IsDetermined() const noexcept;

    // 성분 이름(툴팁 "X: " — 창의 언어를 따른다, 빈 문구면 앞말 없음)과 축 색(colorAxisLabels일
    // 때 막대)이다.
    Result<void> SetComponentName(uint32 component, const Text& name) noexcept;
    Result<void> SetComponentColor(uint32 component, LinearColor color) noexcept;
    LinearColor ComponentColor(uint32 component) const noexcept;

    // 범위다(성분별 — UE MinVector·MaxVector·MinSliderVector·MaxSliderVector).
    Result<void> SetValueRange(uint32 component, Optional<double> minimum,
                               Optional<double> maximum) noexcept;
    Result<void> SetSliderRange(uint32 component, Optional<double> minimum,
                                Optional<double> maximum) noexcept;
    // 모든 성분에 넘기는 설정이다(UE SpinDelta 기본 1·LinearDeltaSensitivity 기본 1).
    Result<void> SetSpinDelta(double delta) noexcept;
    // 모든 성분 칸의 실행 중 스핀 허용이다(NumericEntryBox::SetAllowSpin — 스핀 없이 만든 상자에
    // 켜기는 Unsupported).
    Result<void> SetAllowSpin(bool allow) noexcept;
    void SetLinearDeltaSensitivity(int32 pixels) noexcept;
    // 숫자 형식이다. 성분 칸 범위와 뒤집히면 그 칸의 오류(InvalidArgument)다.
    Result<void> SetNumericKind(NumericKind kind) noexcept;
    Result<void> SetFractionalDigits(int32 minimum, int32 maximum) noexcept;
    // 설정이 IsNumericUnitOptionsValid가 아니면(고정 표시 단위 비호환, 단위 숨김 규칙 위반)
    // InvalidArgument이고 그대로다.
    Result<void> SetUnits(const NumericUnitOptions& units) noexcept;

    // 성분 토글이다(displayToggle일 때 — 아니면 Unsupported).
    Result<void> SetComponentToggle(uint32 component, bool checked) noexcept;
    bool IsComponentToggleChecked(uint32 component) const noexcept;

    void SetOnComponentChanged(Delegate<void(uint32, double)>&& callback) noexcept;
    void
    SetOnComponentCommitted(Delegate<void(uint32, double, SpinCommitReason)>&& callback) noexcept;
    void SetOnDragBegin(Delegate<void(uint32)>&& callback) noexcept;
    void SetOnDragEnd(Delegate<void(uint32, double)>&& callback) noexcept;
    void SetOnToggleChanged(Delegate<void(uint32, bool)>&& callback) noexcept;
    // 모든 성분이 값이 있을 때 성분 사건 뒤에 부른다(UE OnVectorChanged·OnVectorCommitted).
    void SetOnVectorChanged(Delegate<void(Span<const double>)>&& callback) noexcept;
    void
    SetOnVectorCommitted(Delegate<void(Span<const double>, SpinCommitReason)>&& callback) noexcept;
    // 비율 고정이다. 모든 성분이 값이 있을 때만 부른다.
    void SetConstrain(ConstrainVector&& callback) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

protected:
    // 색 막대 레이블 여백(테마 키 "VectorInputBox.LabelPadding")을 칸마다 다시 넣는다.
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    Result<void> BuildEntry(uint32 component) noexcept;
    Result<void> RefreshLabel(uint32 component) noexcept;
    // 성분 하나가 바뀌었다(확정이면 reason이 있다). 비율 고정을 적용하고 사건을 낸다.
    void HandleComponent(uint32 component, double value,
                         Optional<SpinCommitReason> reason) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    float fontSize_ = 0;
    VectorInputOptions options_{};
    SharedPtr<NumericEntryBox> entries_[MaxVectorComponents];
    Text names_[MaxVectorComponents];
    LinearColor colors_[MaxVectorComponents];
    // 마지막으로 알린(또는 정한) 성분 값이다 — 비율 고정의 옛 벡터다.
    Optional<double> values_[MaxVectorComponents];

    Delegate<void(uint32, double)> changed_;
    Delegate<void(uint32, double, SpinCommitReason)> committed_;
    Delegate<void(uint32)> beginDrag_;
    Delegate<void(uint32, double)> endDrag_;
    Delegate<void(uint32, bool)> toggled_;
    Delegate<void(Span<const double>)> vectorChanged_;
    Delegate<void(Span<const double>, SpinCommitReason)> vectorCommitted_;
    ConstrainVector constrain_;
};

} // namespace rocks::ui
