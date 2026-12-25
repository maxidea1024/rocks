#pragma once

#include <UiCore/ElementAttribute.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckState.h>

namespace rocks::ui {

// 활성화할 때 체크 상태를 바꾸고 변경된 값을 통지한다. 모양은 CheckBoxStyle(UE "Checkbox")이다.
// 체크 상자 형식은 왼쪽에 상자, 그 오른쪽에 내용(레이블)을 둔다. 토글 형식(UE
// "ToggleButtonCheckbox")은 상태 이미지를 바탕으로 그리고 내용을 여백 안에 둔다. 라디오는 체크 상자
// 형식의 "RadioButton" 스타일이고, 묶음(하나만 체크)은 호출자가 상태 delegate로 만든다(UE와 같다 —
// Docs/Design/UiToolkit 23.3절). 버튼 스타일은 쓰지 않는다.
//
// 사용 예:
//   auto check = SharedPtr<CheckBox>::TryMake(allocator, allocator);
//   check.Value()->AddLabel(label);                    // 상자 오른쪽 레이블
//   check.Value()->SetOnChanged(Delegate<void(CheckState)>::CreateLambda(...));
// SetThemeCheckBoxStyle 대체 스타일을 내주는 함수다(ButtonStyleSource와 같은 규칙).
using CheckBoxStyleSource = const CheckBoxStyle& (*)() noexcept;

// 체크 상자와 그 글자 레이블의 사이다(CheckBox::AddLabel).
inline constexpr float CheckBoxLabelGap = 4.0f;

class ROCKS_UIFRAMEWORK_API CheckBox : public Button {
    ROCKS_UI_ELEMENT(CheckBox, Button)

public:
    AccessibleRole GetAccessibleRole() const noexcept override;
    AccessibleState GetAccessibleState() const noexcept override;
    AccessibleActions GetAccessibleActions() const noexcept override;
    explicit CheckBox(Allocator& allocator) noexcept;

    // 상자 크기·여백이 음수·비유한이거나 색이 잘못되면 InvalidArgument다. 명시 스타일이다 —
    // 부르지 않으면 활성 앱 스타일의 "Checkbox"(없으면 DefaultCheckBoxStyle)다(20.11절).
    Result<void> SetCheckBoxStyle(const CheckBoxStyle& style) noexcept;
    // 활성 앱 스타일의 name 체크 상자 항목을 따르게 한다(Button::SetThemeStyle과 같은 규칙 —
    // Docs/Design/UiToolkit 42.7절 UWS3c2, 예: SetThemeCheckBoxStyle(TransparentCheckBoxStyleName,
    // DefaultTransparentCheckBoxStyle)). 붙지 않았거나 활성 집합에 없으면 fallback()이다. name은
    // 복사한다. SetCheckBoxStyle을 부르면 이름을 지운다.
    // 오류: name이 비거나 fallback이 null이거나 찾은 값이 그릴 수 없으면 InvalidArgument, 이름 복사
    // 실패는 그 오류 — 실패하면 아무것도 바뀌지 않는다.
    Result<void> SetThemeCheckBoxStyle(StringView name, CheckBoxStyleSource fallback) noexcept;
    const CheckBoxStyle& GetCheckBoxStyle() const noexcept;
    ColorRef GetForegroundColor() const noexcept override;

    // 글자 레이블을 상자 오른쪽에 CheckBoxLabelGap만큼 띄워 넣는다(그냥 TryAddChild하면 글자가
    // 상자에 붙는다). 레이블은 누름을 받지 않는다 — 글자를 눌러도 체크가 바뀐다. 오류: null
    // InvalidArgument, TryAddChild 오류.
    //
    // 사용 예:
    //   auto label = MakePlainLabel(allocator, shaper, Text(ApplyToAllText), NormalFontSize);
    //   if (label) { (void)check->AddLabel(label.Value()); }
    Result<void> AddLabel(const SharedPtr<Element>& label) noexcept;

    CheckState GetState() const noexcept;
    // 상태를 준다. 묶음(BindState)이 있으면 푼다. Count 같은 잘못된 값이면 InvalidArgument다.
    Result<void> SetState(CheckState state) noexcept;
    // 상태를 묶는다(Docs/Design/UiToolkit 32.3절 — UE SCheckBox IsChecked 속성). getter는 속성 갱신
    // 단계에서 평가되고 바뀌면 다시 그린다. 묶인 동안 누르면 상태를 직접 바꾸지 않고 바뀔 값으로
    // OnChanged만 부른다 — 모델이 바뀌면 getter가 따라온다(UE와 같다). getter가 잘못된 값(Count)을
    // 돌려주면 Indeterminate로 그리고 Error 로그를 남긴다. 빈 delegate면 풀고 지금 값을 유지한다.
    // 툴바 토글이 CommandList::IsChecked를 묶는 데 쓴다.
    //
    // 사용 예:
    //   check->BindState(Delegate<CheckState()>::CreateLambda([&commands, id]() noexcept {
    //       return commands.IsChecked(id) ? CheckState::Checked : CheckState::Unchecked; }));
    void BindState(Delegate<CheckState()>&& getter) noexcept;
    void SetOnChanged(Delegate<void(CheckState)>&& callback) noexcept;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

protected:
    void OnActivated() noexcept override;

private:
    void ApplyStyles(const UiHostServices& host) noexcept override;
    Result<void> ApplyCheckBoxStyle(const CheckBoxStyle& style) noexcept;
    // 지금 상태(해제·체크·미정 × 보통·올림·눌림)의 상태 이미지다.
    const StyleBrush& CurrentStateImage() const noexcept;
    // 형식에 맞게 Button 파생 형식 여백을 맞춘다(체크 상자: 상자 오른쪽, 토글: 사방 여백 — 호출자
    // 내용 여백과 따로 들어 Construct가 덮지 않는다).
    void UpdateBoxPadding() noexcept;

    CheckBoxStyle checkStyle_ = DefaultCheckBoxStyle();
    bool checkStyleExplicit_ = false;
    // SetThemeCheckBoxStyle 이름(복사본)과 대체 스타일이다(대체가 null이면 "Checkbox"·명시 규칙).
    Allocator& checkThemeAllocator_;
    String checkThemeName_;
    CheckBoxStyleSource checkThemeFallback_ = nullptr;
    // 묶음 getter 값을 거른다(잘못된 값은 Indeterminate, 처음 한 번 Error 로그).
    CheckState EvaluateBoundState() noexcept;

    ElementAttribute<CheckState, InvalidateReason::Paint> state_;
    Delegate<CheckState()> stateGetter_;
    bool invalidStateLogged_ = false;
    Delegate<void(CheckState)> onChanged_;
};

} // namespace rocks::ui
