#pragma once

#include <UiCore/Element.h>
#include <UiCore/FocusCause.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/SpinCommitReason.h>
#include <UiFramework/Controls/TextCommitReason.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Numeric/NumericUnitFormat.h>

namespace rocks::ui {

class EditableText;
class TextShaper;

// 배수 키 기본값이다(UE SSpinBox — Shift ×10·Ctrl ×0.1·Shift+Alt ×100·Ctrl+Alt ×0.01).
inline constexpr float SpinShiftMultiplier = 10.0f;
inline constexpr float SpinCtrlMultiplier = 0.1f;
inline constexpr float SpinShiftAltMultiplier = 100.0f;
inline constexpr float SpinCtrlAltMultiplier = 0.01f;
// 스핀 상자 스타일 기본 이름이다(UE "SpinBox").
inline constexpr StringView SpinBoxStyleName = "SpinBox";
// 숫자 칸 스핀 스타일 이름이다(UE SNumericEntryBox "NumericEntrySpinBox").
inline constexpr StringView NumericEntrySpinBoxStyleName = "NumericEntrySpinBox";

// 숫자 입력(스핀 상자)이다(UE SSpinBox — Docs/Design/UiToolkit 24.5절). 칸 안을 좌우로 끌면 값이
// 바뀌고(끄는 동안 커서를 숨기고 놓으면 되돌린다 — 23.5절), 끌지 않고 놓으면 글자 모드로 들어가
// 수식·단위를 칠 수 있다. 슬라이더 범위가 있으면 값 비율만큼 채움 막대를 그린다. 위아래 키는 한
// 단계, 글자 모드 초점에서 휠도 바꾼다. 값은 double이고 형식(NumericKind)이 반올림·범위를 정한다.
//
// 자식은 편집 텍스트 하나다: 표시 모드는 읽기 전용·HitTestInvisible·표시 글자, 글자 모드는 편집
// 가능· 초점·전체 선택. SetOnChanged는 사용자 조작과 끌기 중 값마다, SetOnCommitted는 확정마다
// 온다. SetValue는 모델이 보낸 값이라 알리지 않는다.
//
// 사용 예:
//   auto spin = SharedPtr<SpinBox>::TryMake(allocator, allocator, shaper, platform);
//   (void)spin.Value()->Initialize(NormalFont.size);
//   (void)spin.Value()->SetSliderRange(0.0, 100.0);
//   spin.Value()->SetOnCommitted(Delegate<void(double, SpinCommitReason)>::CreateLambda(
//       [](double value, SpinCommitReason) noexcept { Apply(value); }));
class ROCKS_UIFRAMEWORK_API SpinBox final : public Element {
    ROCKS_UI_ELEMENT(SpinBox, Element)

public:
    // 표시·편집 글자를 바꾸는 delegate다. 글자를 쓰고 true면 그 글자, false면 기본 글자다(UE
    // OnGetDisplayValue·OnEditEditableText).
    using TextOverride = Delegate<bool(double value, String& out)>;

    SpinBox(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept;
    ~SpinBox() noexcept override;

    // 편집기 자식을 만들고 지금 값을 보인다. 한 번만 부른다. 실패면(할당·셰이퍼 없음) 그 오류다.
    Result<void> Initialize(float fontSize) noexcept;

    // 모델 값을 반영한다(형식으로 반올림·값 범위로 자른다, 알리지 않는다). 유한하지 않으면
    // InvalidArgument다.
    Result<void> SetValue(double value) noexcept;
    // 치던 글자를 버리고 지금 값을 보인다(글자 모드와 초점은 그대로이고 전체를 선택한다). 고치던
    // 값이 밖에서 바뀌었을 때 SetValue 뒤에 부른다 — 부르지 않으면 초점을 잃을 때 옛 글자가
    // 확정된다. 값·확정 알림은 보내지 않는다. Initialize 전이면 NotReady다.
    Result<void> RevertText() noexcept;
    double Value() const noexcept;
    // 숫자 형식이다. 값 범위·슬라이더 범위와 실효 범위가 뒤집히면(예: UInt8에 최대 -10)
    // InvalidArgument이고 형식은 그대로다.
    Result<void> SetNumericKind(NumericKind kind) noexcept;
    NumericKind GetNumericKind() const noexcept;
    // 값 범위다(비어 있으면 형식 범위 — UE MinValue·MaxValue). 최소 > 최대·비유한이면
    // InvalidArgument. 비운 쪽은 형식 범위, 비운 슬라이더 끝은 값 범위를 따르는데, 그렇게 채운
    // 실효 값 범위·슬라이더 범위가 뒤집혀도 InvalidArgument다(24.5절).
    Result<void> SetValueRange(Optional<double> minimum, Optional<double> maximum) noexcept;
    // 슬라이더 범위다(비어 있으면 값 범위를 따른다 — UE MinSliderValue·MaxSliderValue). 양쪽 끝이
    // 슬라이더나 값 범위로 정해지면 채움 막대를 그린다(UE bUnlimitedSpinRange는 값 범위 둘 다 또는
    // 슬라이더 범위 둘 다일 때만 — 최소 값 + 최대 슬라이더 같은 섞인 조합도 막대를 그리는 Rocks
    // 보강, 24.5절). 실효 범위가 뒤집히면 InvalidArgument다.
    Result<void> SetSliderRange(Optional<double> minimum, Optional<double> maximum) noexcept;
    // 한 단계(0이면 맞추지 않음 — UE Delta)다. 음수·비유한이면 InvalidArgument다.
    Result<void> SetDelta(double delta) noexcept;
    // 글자 입력 확정도 Delta에 맞춘다(UE AlwaysUsesDeltaSnap).
    void SetAlwaysUsesDeltaSnap(bool enabled) noexcept;
    // 소수 자리(UE MinFractionalDigits·MaxFractionalDigits — 기본 1·6)다. 범위 밖이면
    // InvalidArgument.
    Result<void> SetFractionalDigits(int32 minimum, int32 maximum) noexcept;
    void SetSliderEnabled(bool enabled) noexcept;
    // 배수 키다(Shift·Ctrl·Shift+Alt·Ctrl+Alt). 0 이하·비유한이면 InvalidArgument다.
    Result<void> SetMultipliers(float shift, float ctrl, float shiftAlt, float ctrlAlt) noexcept;
    // 범위가 없을 때 Delta로 끄는 감도(px당 Delta^지수 — UE LinearDeltaSensitivity, 0이면 끔)다.
    void SetLinearDeltaSensitivity(int32 pixels) noexcept;
    // 슬라이더 지수와 중립값(UE SliderExponent·SliderExponentNeutralValue)이다. 0 이하·비유한이면
    // InvalidArgument다.
    Result<void> SetSliderExponent(float exponent, Optional<double> neutral = {}) noexcept;
    void SetWheelEnabled(bool enabled) noexcept;
    // 휠 한 칸이다(비어 있으면 기본 단계 — UE WheelStep).
    void SetWheelStep(Optional<double> step) noexcept;
    // 글자를 칠 때마다 숫자면 값을 알린다(UE BroadcastValueChangesPerKey).
    void SetBroadcastValueChangesPerKey(bool enabled) noexcept;
    Result<void> SetMinDesiredWidth(float width) noexcept;
    // 글자 칸 왼쪽 시작의 최소값이다(칸 왼쪽 끝에서 잰 값 — 기본 0). 글자는 스타일 여백과 이 값 중
    // 큰 곳에서 시작한다. 칸 위에 겹친 레이블(벡터 입력 칸 축 막대 — Docs/Design/UiToolkit
    // 52.4절)과 글자 사이를 띄울 때 쓴다. 음수·비유한이면 InvalidArgument다.
    //   spin->SetLeadingInset(10.0f);
    Result<void> SetLeadingInset(float inset) noexcept;
    // 칸의 단위다(24.4절 — 표시 "100 cm", 입력 "1m").
    // 설정이 IsNumericUnitOptionsValid가 아니면(고정 표시 단위 비호환, 단위 숨김 규칙 위반)
    // InvalidArgument이고 그대로다.
    Result<void> SetUnits(const NumericUnitOptions& units) noexcept;
    void SetClearKeyboardFocusOnCommit(bool enabled) noexcept;
    void SetSelectAllTextOnCommit(bool enabled) noexcept;
    void SetRevertTextOnEscape(bool enabled) noexcept;
    void SetDisplayTextOverride(TextOverride&& callback) noexcept;
    void SetEditTextOverride(TextOverride&& callback) noexcept;
    // 스타일이다. 부르지 않으면 활성 앱 스타일의 스타일 이름(기본 "SpinBox", 없으면
    // DefaultSpinBoxStyle)을 따른다.
    void SetSpinBoxStyle(const SpinBoxStyle& style) noexcept;
    // 따를 앱 스타일 이름이다(UE SNumericEntryBox의 "NumericEntrySpinBox"처럼 — 명시 스타일이
    // 아니라 테마를 따른다). 이름은 복사해 쥔다. 빈 이름은 SpinBoxStyleName이다. 다음 측정에서 새
    // 이름으로 찾는다(명시 스타일이 있으면 그것이 이긴다). 할당 실패는 OutOfMemory다.
    Result<void> SetSpinBoxStyleName(StringView name) noexcept;
    const SpinBoxStyle& GetSpinBoxStyle() const noexcept;

    void SetOnChanged(Delegate<void(double)>&& callback) noexcept;
    void SetOnCommitted(Delegate<void(double, SpinCommitReason)>&& callback) noexcept;
    void SetOnDragBegin(Delegate<void()>&& callback) noexcept;
    void SetOnDragEnd(Delegate<void(double)>&& callback) noexcept;
    // 끌기를 그만둘 때(Esc·capture 잃음) 부른다. 되돌린 값의 확정(Spin)과 끌기 끝은 이 뒤에 온다:
    // 놓은 것과 그만둔 것을 가려야 하는 쪽이 쓴다.
    void SetOnDragCanceled(Delegate<void()>&& callback) noexcept;
    // 동적 슬라이더 범위다(24.8a절 — UE SupportDynamicSliderMaxValue·MinValue, 기본 끔). 켠 쪽
    // 끝은 값이 넘으면 넓어지고, 값이 그 끝에 있을 때 Alt+끌기로 옮길 수 있다. 그쪽 슬라이더 범위가
    // 정해져 있을 때만 움직인다.
    void SetDynamicSliderRange(bool maximum, bool minimum) noexcept;
    // 끝이 바뀐 뒤 새 끝과 최대 쪽인지를 받는다(UE OnDynamicSliderMaxValueChanged·Min…).
    void SetOnDynamicSliderRangeChanged(Delegate<void(double, bool)>&& callback) noexcept;

    // 글자 모드인지·끄는 중인지다.
    bool IsEditing() const noexcept;
    bool IsDragging() const noexcept;
    // 채움 막대 비율(0–1, 지수 반영)이다. 범위가 없으면 비어 있다(시험·진단).
    Optional<float> FillFraction() const noexcept;
    // 편집기 자식이다(Initialize 전에는 nullptr).
    EditableText* Editor() const noexcept;

    AccessibleRole GetAccessibleRole() const noexcept override;
    // 수 값이다. SetNumber는 글자로 넣고 확정한 것과 같다(끄는 중이면 하지 않는다).
    Result<void> GetAccessibleValue(AccessibleValue& value) const noexcept override;
    AccessibleActions GetAccessibleActions() const noexcept override;
    bool PerformAccessibleAction(AccessibleAction action,
                                 const AccessibleArgument& argument) noexcept override;
    bool SupportsKeyboardFocus() const noexcept override;
    void OnFocusReceived(uint32 user) noexcept override;
    // 글자 모드의 위·아래 키를 편집기보다 먼저 받는다(한 줄 편집기는 위·아래를 navigation으로
    // 바꿔 스핀 상자까지 올라오지 않는다 — UE는 처리되지 않은 키가 SSpinBox로 올라온다).
    bool OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                           KeyChord chord) noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    // 포인터가 위에 있는지다(올림 바탕·채움).
    bool IsHovered() const noexcept;
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

private:
    void ApplyStyles(const UiHostServices& host) noexcept override;
    void ApplyStyle(const SpinBoxStyle& style) noexcept;

    double MinValue() const noexcept;
    double MaxValue() const noexcept;
    double MinSliderValue() const noexcept;
    double MaxSliderValue() const noexcept;
    bool IsSpinRangeUnlimited() const noexcept;
    // 기본 단계(범위 ≤ 10이면 0.1, 아니면 1) × 배수다(UE GetDefaultStepSize).
    double DefaultStep(float multiplier) const noexcept;
    float Multiplier(bool shift, bool control, bool alt) const noexcept;
    NumericFormatOptions FormatOptions() const noexcept;
    // 글자 칸 왼쪽 시작이다(스타일 여백과 앞쪽 inset 중 큰 값).
    float TextLeft() const noexcept;

    enum class CommitMethod : uint8 {
        Spin,
        SpinMultiplier,
        ArrowKey,
        TypeIn,
        Code
    };

    // UE CommitValue: 범위로 자르고, Spin·ArrowKey(·AlwaysUsesDeltaSnap)는 Delta에 맞춘다.
    void CommitValue(double value, double spinValue, CommitMethod method,
                     Optional<SpinCommitReason> committed) noexcept;
    // 지금 모드에서 보일 글을 text에 쓴다.
    // 지금 모드에서 value를 보이는 글이다.
    Result<void> WriteText(double value, String& text) const noexcept;
    Result<void> RefreshText() noexcept;
    void EnterTextMode(uint32 user, FocusCause cause) noexcept;
    void ExitTextMode() noexcept;
    // 편집기를 접근성 트리에 넣거나 뺀다. 표시 모드에서는 스핀 상자가 값을 읽히므로 뺀다.
    void SetEditorAccessible(bool accessible) noexcept;
    void HandleTextChanged(StringView text) noexcept;
    void HandleTextCommitted(StringView text, TextCommitReason reason) noexcept;
    void ResetDrag() noexcept;
    // 끄는 중이었으면 끌기 전 값으로 되돌리고 committed(Spin)·dragEnd로 짝을 맞춘다(Esc·취소·
    // capture 잃음 — UE CancelMouseCapture). 끌기 상태를 지운다.
    void CancelDrag() noexcept;
    // 위·아래 키 한 단계다(Delta, 없으면 기본 단계 × 배수 — UE OnKeyDown 676–693행). 글자
    // 모드였으면 표시 모드로 돌아가며 초점을 스핀 상자로 되돌린다.
    void StepByArrow(bool up, const KeyChord& chord, uint32 user) noexcept;
    // 글자 모드를 끝낼 때 편집기가 쥔 초점을 스핀 상자로 되돌린다(글자 모드로 다시 들어가지
    // 않는다).
    void ReclaimFocusFromEditor(uint32 user) noexcept;
    bool ToLocalDelta(const PointerEvent& event, float& dx) noexcept;
    // 값이 켠 쪽 슬라이더 끝을 넘으면 그 끝을 값으로 넓힌다(24.8a절).
    void GrowSliderRange(double value) noexcept;
    // 켠 쪽 끝을 amount만큼 옮긴다(Alt+끌기). 최대는 최소 아래로, 최소는 최대 위로 가지 않는다.
    void MoveSliderEnd(bool maximum, double amount) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    SharedPtr<EditableText> editor_;
    SpinBoxStyle style_ = DefaultSpinBoxStyle();
    bool styleExplicit_ = false;
    // 비면 SpinBoxStyleName이다.
    String styleName_;

    NumericKind kind_ = NumericKind::Double;
    double value_ = 0;
    // 끄는 동안의 값이다(Delta에 맞추기 전 — UE InternalValue).
    double internal_ = 0;
    Optional<double> minValue_{};
    Optional<double> maxValue_{};
    Optional<double> minSlider_{};
    Optional<double> maxSlider_{};
    double delta_ = 0;
    bool alwaysSnap_ = false;
    int32 minDigits_ = DefaultMinNumericFractionalDigits;
    int32 maxDigits_ = DefaultMaxNumericFractionalDigits;
    bool sliderEnabled_ = true;
    float shiftMultiplier_ = SpinShiftMultiplier;
    float ctrlMultiplier_ = SpinCtrlMultiplier;
    float shiftAltMultiplier_ = SpinShiftAltMultiplier;
    float ctrlAltMultiplier_ = SpinCtrlAltMultiplier;
    int32 linearSensitivity_ = 0;
    float exponent_ = 1;
    Optional<double> neutral_{};
    bool wheelEnabled_ = true;
    Optional<double> wheelStep_{};
    bool perKey_ = false;
    float minDesiredWidth_ = 0;
    float leadingInset_ = 0;
    NumericUnitOptions units_{};
    bool clearFocusOnCommit_ = false;
    TextOverride displayText_;
    TextOverride editText_;

    Delegate<void(double)> changed_;
    Delegate<void(double, SpinCommitReason)> committed_;
    Delegate<void()> beginDrag_;
    Delegate<void(double)> endDrag_;
    Delegate<void()> cancelDrag_;
    bool dynamicMax_ = false;
    bool dynamicMin_ = false;
    Delegate<void(double, bool)> dynamicChanged_;

    // 끌기 상태다(UE PointerDraggingSliderIndex·DistanceDragged·PreDragValue).
    bool tracking_ = false;
    bool dragging_ = false;
    bool editing_ = false;
    // 글자 모드에서 휠을 처음 돌리기 전의 값이다. 확정하거나 되돌리면 빈다.
    Optional<double> wheelBase_{};
    bool filtering_ = false;
    // 편집기에서 초점을 되찾는 중이다(OnFocusReceived가 글자 모드로 들어가지 않는다).
    bool reclaimingFocus_ = false;
    bool hovered_ = false;
    PointerSource source_ = PointerSource::Mouse;
    uint32 user_ = 0;
    uint32 pointer_ = 0;
    float distance_ = 0;
    float lastX_ = 0;
    double preDrag_ = 0;
    // 초점을 받은 사용자다(확정 때 초점 지우기).
    uint32 focusUserForCommit_ = 0;
};

} // namespace rocks::ui
