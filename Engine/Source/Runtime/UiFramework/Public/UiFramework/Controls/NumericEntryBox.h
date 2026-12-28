#pragma once

#include <Localization/Loc.h>
#include <UiFramework/Controls/SpinBox.h>

namespace rocks::ui {

class CheckBox;
class EditableTextBox;

// 숫자 입력 칸 레이블 자리다(UE SNumericEntryBox::ELabelLocation).
enum class NumericLabelLocation : uint8 {
    // 칸 왼쪽 별도 칸이다(글자 레이블에 알맞다 — UE 기본).
    Outside,
    // 칸 위 왼쪽에 겹친다(색 막대 같은 글자 없는 레이블 — 스핀이면 스핀 위).
    Inside
};

// 레이블 여백 기본값(UE LabelPadding (3, 0))과 토글 여백(UE TogglePadding (1, 0, 1, 0))이다.
// 미정 값 글자다(UE DefaultUndeterminedString "---").
inline constexpr TextLiteral NumericUndeterminedText = Invariant("---");
// MakeNarrowColorLabel 막대 폭이다(UE NarrowDecorator 2×16의 폭).
inline constexpr float NumericNarrowColorLabelWidth = 2.0f;

// 숫자 입력 칸이다(UE SNumericEntryBox — Docs/Design/UiToolkit 24.6절). 값은 Optional이고, 비어
// 있으면 편집 텍스트 상자에 미정 글자("---")를 보인다. AllowSpin이면 값이 있을 때 스핀
// 상자(끌기·글자 모드)가 보인다. 레이블(바깥·안쪽)과 활성 토글을 둘 수 있다. 툴팁은 앞말 + 값(+
// 범위)이다.
//
// 사용 예:
//   auto box = SharedPtr<NumericEntryBox>::TryMake(allocator, allocator, shaper, platform);
//   (void)box.Value()->Initialize(NormalFontSize, /*allowSpin*/ true);
//   auto label = NumericEntryBox::MakeNarrowColorLabel(allocator, AxisColorX);
//   (void)box.Value()->SetLabel(label.Value(), NumericLabelLocation::Inside);
//   box.Value()->SetOnValueCommitted(Delegate<void(double, SpinCommitReason)>::CreateLambda(...));
class ROCKS_UIFRAMEWORK_API NumericEntryBox final : public Element {
    ROCKS_UI_ELEMENT(NumericEntryBox, Element)

public:
    NumericEntryBox(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept;
    ~NumericEntryBox() noexcept override;

    // 칸을 만든다(스핀은 allowSpin일 때만). 한 번만 부른다.
    Result<void> Initialize(float fontSize, bool allowSpin) noexcept;

    // 값(비어 있으면 미정)이다. 형식으로 반올림하고 값 범위로 자른다. 비유한이면 InvalidArgument다.
    Result<void> SetValue(Optional<double> value) noexcept;
    Optional<double> Value() const noexcept;
    // 치던 글자를 버리고 지금 값을 보인다(초점은 그대로다). 고치던 값이 밖에서 바뀌었을 때 부른다 —
    // 부르지 않으면 초점을 잃을 때 옛 글자가 확정된다. 값·확정 알림은 보내지 않는다.
    Result<void> RevertText() noexcept;
    // 값이 없을 때 상자에 보이는 문구다(창의 언어로 풀어 채운다). 무효 Text면 InvalidArgument다.
    Result<void> SetUndeterminedText(const Text& text) noexcept;
    // 레이블(빈 포인터면 뗀다)이다. 여백을 주지 않으면 테마 키 "NumericEntry.LabelPadding"(UE
    // (3, 0) — Docs/Design/UiToolkit 42장)을 따른다. 여백이 음수·비유한이면 InvalidArgument다.
    Result<void> SetLabel(const SharedPtr<Element>& label, NumericLabelLocation location,
                          Optional<Vec4> padding = {}) noexcept;
    // 레이블 여백만 바꾼다(빈 값이면 테마를 따른다). 음수·비유한이면 InvalidArgument다.
    Result<void> SetLabelPadding(Optional<Vec4> padding) noexcept;
    // 스핀·글자 칸의 글자 왼쪽 시작 최소값이다(칸 왼쪽 끝에서 잰 값 — 기본 0). 안쪽 레이블 뒤로
    // 글자를 띄울 때 쓴다(벡터 입력 칸 축 막대 — Docs/Design/UiToolkit 52.4절). Initialize
    // 전이면 NotReady, 음수·비유한이면 InvalidArgument다.
    //   (void)entry->SetFieldLeadingInset(padding.x + NumericNarrowColorLabelWidth + gap);
    Result<void> SetFieldLeadingInset(float inset) noexcept;
    // 활성 토글을 보이거나 숨긴다(UE DisplayToggle·ToggleChecked). 끄면 칸이 비활성이다.
    Result<void> SetToggle(bool display, bool checked) noexcept;
    bool IsToggleChecked() const noexcept;
    void SetOnToggleChanged(Delegate<void(bool)>&& callback) noexcept;
    // 툴팁 앞말이다("X: " — UE ToolTipTextFormat, 툴팁을 만들 때 창의 언어로 푼다). 빈 문구면
    // 값만 보인다.
    Result<void> SetToolTipPrefix(const Text& prefix) noexcept;
    const Text& ToolTipPrefix() const noexcept;

    // 스핀·상자에 함께 넘기는 설정이다(24.6절).
    // 숫자 형식이다. 값 범위와 실효 범위가 뒤집히면 InvalidArgument이고 그대로다(SpinBox와 같다).
    Result<void> SetNumericKind(NumericKind kind) noexcept;
    Result<void> SetValueRange(Optional<double> minimum, Optional<double> maximum) noexcept;
    Result<void> SetSliderRange(Optional<double> minimum, Optional<double> maximum) noexcept;
    Result<void> SetDelta(double delta) noexcept;
    Result<void> SetFractionalDigits(int32 minimum, int32 maximum) noexcept;
    // 설정이 IsNumericUnitOptionsValid가 아니면(고정 표시 단위 비호환, 단위 숨김 규칙 위반)
    // InvalidArgument이고 그대로다.
    Result<void> SetUnits(const NumericUnitOptions& units) noexcept;
    // 동적 슬라이더 범위를 스핀으로 넘긴다(24.8a절 — 스핀이 없으면 아무것도 하지 않는다).
    void SetDynamicSliderRange(bool maximum, bool minimum) noexcept;
    void SetOnDynamicSliderRangeChanged(Delegate<void(double, bool)>&& callback) noexcept;

    // 실행 중 스핀 허용이다(UE AllowSpin 속성 — 대상이 여럿이 되면 끈다, Docs/Design/UiToolkit
    // 34.3절). 끄면 값이 있어도 글자 상자를 보인다. Initialize에서 스핀을 만들지 않은 칸에 켜기는
    // Unsupported, Initialize 전은 NotReady다.
    Result<void> SetAllowSpin(bool allow) noexcept;
    bool IsSpinAllowed() const noexcept;

    // 스핀 상자(Initialize에서 allowSpin이 아니었으면 nullptr — SetAllowSpin(false)로 숨겨도
    // 있다)와 편집 텍스트 상자다(Initialize 전에는 nullptr).
    SpinBox* Spin() const noexcept;
    EditableTextBox* TextBox() const noexcept;
    CheckBox* Toggle() const noexcept;

    void SetOnValueChanged(Delegate<void(double)>&& callback) noexcept;
    void SetOnValueCommitted(Delegate<void(double, SpinCommitReason)>&& callback) noexcept;
    // 미정 값에 친 글자를 그대로 받는다(UE OnUndeterminedValueCommitted). 처리했으면 참을
    // 돌려준다. 없거나 거짓이면 읽어 값으로 확정한다(Widget 층은 구독이 없을 때 거짓).
    void
    SetOnUndeterminedCommitted(Delegate<bool(StringView, SpinCommitReason)>&& callback) noexcept;
    // 미정 값에서 치는 글자를 그대로 받는다(UE OnUndeterminedValueChanged). 처리했으면 참을
    // 돌려주고 그때는 valueChanged를 내지 않는다. 없거나 거짓이면 읽어 valueChanged를 낸다.
    void SetOnUndeterminedChanged(Delegate<bool(StringView)>&& callback) noexcept;
    void SetOnDragBegin(Delegate<void()>&& callback) noexcept;
    void SetOnDragEnd(Delegate<void(double)>&& callback) noexcept;

    // 글자 레이블이다: 둥근 바탕 위 글자(창의 언어를 따른다), 여백 (1, 0, 6, 0), hit 투명(UE
    // BuildLabel). 셰이퍼가 없거나 text가 무효면 InvalidArgument다.
    static Result<SharedPtr<Element>> MakeLabel(Allocator& allocator,
                                                const SharedPtr<TextShaper>& shaper,
                                                const Text& text, float fontSize,
                                                ColorRef foreground, ColorRef background) noexcept;
    // 폭 2 세로 색 막대다(UE BuildNarrowColorLabel).
    static Result<SharedPtr<Element>> MakeNarrowColorLabel(Allocator& allocator,
                                                           LinearColor color) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

protected:
    void ApplyStyles(const UiHostServices& host) noexcept override;
    // 값이 없으면 미정 문구를 그 창의 언어로 다시 채운다(Docs/Design/Localization 9.2b절).
    void ApplyTextContext(const UiHostServices& host) noexcept override;

private:
    // text를 그 창의 언어로 out에 푼다(무효면 빈 글자). 해석 실패는 ResolveDisplayText가 로그와
    // 원문 패턴을 남기므로 성공이다 — 메모리 부족만 오류다.
    Result<void> ResolveShownText(const Text& text, String& out) const noexcept;

    void SyncFieldVisibility() noexcept;
    Result<void> RefreshText() noexcept;
    Result<void> WriteShownText() noexcept;
    void HandleTextChanged(StringView text) noexcept;
    void HandleTextCommitted(StringView text, TextCommitReason reason) noexcept;
    Result<SharedPtr<Element>> BuildToolTip() noexcept;
    NumericFormatOptions FormatOptions() const noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    float fontSize_ = 0;
    SharedPtr<SpinBox> spin_;
    SharedPtr<EditableTextBox> text_;
    SharedPtr<CheckBox> toggle_;
    SharedPtr<Element> label_;
    NumericLabelLocation labelLocation_ = NumericLabelLocation::Outside;
    // 쓰는 레이블 여백(명시 값 또는 테마 값)과 명시 값이다.
    Vec4 labelPadding_ = DefaultMetricValue(NumericEntryLabelPaddingMetric);
    Optional<Vec4> labelPaddingExplicit_{};
    Vec4 togglePadding_ = DefaultMetricValue(NumericEntryTogglePaddingMetric);
    Optional<double> value_{};
    // 확정을 받은 쪽이 값을 비웠다. 스핀 칸은 확정 뒤에 바뀐 값을 한 번 더 알린다.
    bool clearedOnCommit_ = false;
    Text undetermined_;
    Text toolTipPrefix_;
    NumericKind kind_ = NumericKind::Double;
    Optional<double> minValue_{};
    Optional<double> maxValue_{};
    int32 minDigits_ = DefaultMinNumericFractionalDigits;
    int32 maxDigits_ = DefaultMaxNumericFractionalDigits;
    NumericUnitOptions units_{};
    bool filling_ = false;
    bool spinAllowed_ = true;

    Delegate<void(double)> changed_;
    Delegate<void(double, SpinCommitReason)> committed_;
    Delegate<bool(StringView, SpinCommitReason)> undeterminedCommitted_;
    Delegate<bool(StringView)> undeterminedChanged_;
    Delegate<void()> beginDrag_;
    Delegate<void(double)> endDrag_;
    Delegate<void(bool)> toggled_;
};

} // namespace rocks::ui
