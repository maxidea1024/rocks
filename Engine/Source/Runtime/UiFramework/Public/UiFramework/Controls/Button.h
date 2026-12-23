#pragma once

#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <UiCore/FocusCause.h>
#include <UiCore/Style.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

// 포인터를 눌렀다 버튼 안에서 놓으면 클릭을 통지한다.
// 포인터 활성 방식이다(UE EButtonClickMethod — Docs/Design/UiToolkit 20.15절).
enum class ButtonClickMethod : uint8 {
    // 누르면 capture하고, 버튼 위에서 떼면 활성한다(기본).
    DownAndUp,
    // 누를 때 활성한다. capture하지 않고 커서가 떠나면 눌림을 푼다 — 여는 버튼에서 누른 채 끌어
    // 메뉴 항목 위에서 떼면 그 항목이 뗌을 받는다.
    Down,
    // 뗄 때 활성한다. 누르지 않았어도 마우스가 hover 중(터치는 기하 안)이면 활성한다(메뉴 항목).
    Up,
    // 누른 자리에서 거의 움직이지 않고 떼면 활성한다. 마우스는 capture하지 않는다.
    Precise
};
enum class ButtonPressMethod : uint8 {
    DownAndUp,
    Down,
    Up
};

// 상태별 모양은 ButtonStyle이 정한다(UE SButton·FButtonStyle, UiToolkit 9.1절 UW3c). 기본은 UE 5.8
// 에디터 핵심 스타일 "Button"이다.
//
// 사용 예:
//   Make<Button>({.content = Label("Apply"), .style = PrimaryButtonStyle(), .onClicked = apply});
// SetThemeStyle 대체 스타일을 내주는 함수다(예: SimpleButtonStyle — 내장 기본 스타일처럼 프로그램
// 끝까지 사는 값을 돌려준다. 함수로 받아 임시값·지역 복사본을 넘기지 못하게 한다).
using ButtonStyleSource = const ButtonStyle& (*)() noexcept;

// SetThemeStyle이 찾은 항목의 여백을 어떻게 쓰는지다. Zero는 보통·눌림 여백을 0으로 둔다(바탕·
// 전경색만 테마를 따르고 여백은 내용 여백만 — 예: 초기화 아이콘 단추, 필터 칩 바탕).
enum class ButtonThemePadding : uint8 {
    Keep,
    Zero
};

class ROCKS_UIFRAMEWORK_API Button : public Frame {
    ROCKS_UI_ELEMENT(Button, Frame)

public:
    AccessibleRole GetAccessibleRole() const noexcept override;
    // 기본은 Invoke다. 파생이 Toggle이나 Select를 받으면 GetAccessibleActions만 고치면 된다 —
    // 셋 다 키보드로 누른 것과 같다(Docs/Design/UiToolkit 53.14.3절).
    AccessibleActions GetAccessibleActions() const noexcept override;
    bool PerformAccessibleAction(AccessibleAction action,
                                 const AccessibleArgument& argument) noexcept override;
    // 바탕이 강조색(Primary 계열)이면 흰 외곽선을 쓴다.
    const StyleBrush* FocusOutlineBrush() const noexcept override;
    struct Args {
        ElementChild content{};
        // 값을 복사한다. 상태별 brush·여백·전경색을 담는다. 비우면 활성 앱 스타일의
        // "Button"이다(20.11절).
        Optional<ButtonStyle> style{};
        // brush 색에 곱한다(UE ButtonColorAndOpacity). 기본 흰색은 스타일 색 그대로다.
        Bindable<LinearColor> color{LinearColor{1, 1, 1, 1}};
        // 자식 전경색이다. 없으면 스타일의 상태별 전경색이다(UE ForegroundColor = UseStyle).
        Optional<ColorRef> foregroundColor{};
        // 스타일의 보통·눌림 여백에 더한다(UE ContentPadding·GetCombinedPadding).
        Vec4 contentPadding{};
        // 여백 안 내용 정렬이다(UE SButton HAlign·VAlign, 기본 Fill). 비우면 지금 정렬을 둔다.
        Optional<StackAlignment> horizontalAlignment{};
        Optional<StackAlignment> verticalAlignment{};
        ElementArgs common{};
        Delegate<void()> onClicked{};
        ButtonClickMethod clickMethod = ButtonClickMethod::DownAndUp;
        ButtonClickMethod touchMethod = ButtonClickMethod::DownAndUp;
        ButtonPressMethod pressMethod = ButtonPressMethod::DownAndUp;
        bool focusable = true;
        Delegate<void()> onPressed{}, onReleased{}, onHovered{}, onUnhovered{};
    };

    // content에 레이블 또는 아이콘 트리를 넣고 onClicked에 동작을 연결한다.
    // 마우스 클릭과 포커스 상태의 키보드 활성화는 같은 콜백을 실행한다.
    Result<void> Construct(Args&& args) noexcept;

    explicit Button(Allocator& allocator) noexcept;

    void SetOnClicked(Delegate<void()>&& callback) noexcept;

    // 눌림과 놓임은 클릭 성립과 별개다. 포커스나 캡처를 잃어도 눌린 상태는 해제한다.
    void SetOnPressed(Delegate<void()>&& callback) noexcept;
    void SetOnReleased(Delegate<void()>&& callback) noexcept;
    void SetOnHovered(Delegate<void()>&& callback) noexcept;
    void SetOnUnhovered(Delegate<void()>&& callback) noexcept;
    Result<void> SetInputMethods(ButtonClickMethod click, ButtonClickMethod touch,
                                 ButtonPressMethod press) noexcept;
    void SetFocusable(bool enabled) noexcept;
    // 여백이 음수·비유한이거나 brush·색이 그릴 수 없는 값이면 InvalidArgument다.
    // 명시 스타일이다. 부르지 않으면 활성 앱 스타일의 "Button"(없으면
    // DefaultButtonStyle)다(20.11절).
    Result<void> SetStyle(const ButtonStyle& style) noexcept;
    // 활성 앱 스타일의 name 항목을 따르게 한다(Docs/Design/UiToolkit 42.7절 UWS3c1·UWS3c2 — 예:
    // SetThemeStyle(SimpleButtonStyleName, SimpleButtonStyle)). 붙지 않았거나 활성 집합에 없으면
    // fallback()이다. 붙은 뒤 테마가 바뀌면 다시 찾는다. padding이 Zero면 찾은 항목의 보통·눌림
    // 여백을 0으로 둔다. name은 복사한다. SetStyle을 부르면 이 이름을 지운다.
    // 오류: name이 비거나 fallback이 null이거나 찾은 값(Zero 적용 뒤)이 그릴 수 없으면
    // InvalidArgument, 이름 복사 실패는 그 오류(OutOfMemory 등) — 실패하면 아무것도 바뀌지 않는다.
    // 파생이 ApplyStyles를 재정의하면 Button::ApplyStyles를 불러야 테마 변경을 따른다.
    Result<void> SetThemeStyle(StringView name, ButtonStyleSource fallback,
                               ButtonThemePadding padding = ButtonThemePadding::Keep) noexcept;
    static bool IsValidStyle(const ButtonStyle& style) noexcept;
    const ButtonStyle& GetStyle() const noexcept;
    // 호출자 내용 여백이다(스타일 여백·파생 형식 여백에 더한다 — Construct의 contentPadding도
    // 이것이다).
    Result<void> SetContentPadding(Vec4 padding) noexcept;
    Vec4 GetContentPadding() const noexcept;
    // 파생 형식이 정한 여백이다(체크 상자의 상자 자리·토글 여백 — 기본 0).
    Vec4 GetDerivedPadding() const noexcept;
    bool IsHovered() const noexcept;
    // 올림(hovered) 모양으로 그릴지다. 기본은 IsHovered()이고, 메뉴 항목처럼 하위 메뉴가 열린 동안
    // 강조를 유지해야 하는 버튼이 넓힌다.
    virtual bool IsHighlighted() const noexcept;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    bool IsPressed() const noexcept;
    // 마지막 활성화(누름·키 확인)를 한 사용자다(Docs/Design/UiToolkit 26.6절 — 활성화 콜백 안에서
    // 그 사용자에게 초점·메뉴를 줄 때 쓴다). 아직 활성화된 적 없으면 0이다.
    uint32 ActivatingUser() const noexcept;
    // 마지막 활성화의 입력이다(누름은 Pointer, 키 확인은 Navigation — 활성화 콜백이 초점을 옮길
    // 때 외곽선 여부를 정한다). 아직 활성화된 적 없으면 Pointer다.
    FocusCause ActivatingCause() const noexcept;

    // SetForegroundColor로 정하지 않았으면(ColorSource::Style) 상태별 스타일 전경색이다.
    ColorRef GetForegroundColor() const noexcept override;

    bool IsInteractable() const noexcept override;
    bool SupportsKeyboardFocus() const noexcept override;

    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;

    void OnKeyCancelled(uint32 userId, input::Key key) noexcept override;
    void OnFocusLost(uint32 userId) noexcept override;

    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;

    void OnPointerCaptureLost(PointerSource source, uint32 userId,
                              uint32 pointerId) noexcept override;

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

protected:
    LinearColor CurrentColor() const noexcept;

    // 지금 상태(비활성·눌림·올림·보통)의 스타일 brush다. disabled는 이 버튼이나 조상이
    // 비활성인지다.
    const StyleBrush& CurrentStyleBrush(bool disabled) const noexcept;
    ColorRef PaintForegroundColor(bool disabled) const noexcept override;

    // 사용자와 입력을 기억하고 OnActivated와 클릭 콜백을 부른다. 콜백이 이 버튼을 해제할 수 있으니
    // 부르는 쪽이 소유 참조를 쥔다.
    void Activate(uint32 user, FocusCause cause) noexcept;
    // 입력 방식과 무관하게 활성화될 때 호출한다.
    virtual void OnActivated() noexcept;
    // 앱 스타일 "Button"(SetThemeStyle을 불렀으면 그 이름)을 적용한다(명시 스타일이면 그대로
    // 둔다). 파생 버튼이 재정의하면 먼저 부른다 — 부르지 않으면 SetThemeStyle도 테마 변경을
    // 따르지 않는다(CheckBox는 체크 상자 스타일을 따로 골라 부르지 않는다).
    void ApplyStyles(const UiHostServices& host) noexcept override;
    // 파생 형식 여백을 정한다(스타일 여백·내용 여백과 따로 들어 호출자의 SetContentPadding·
    // Construct가 덮지 않는다). 유한하지 않거나 음수면 InvalidArgument다.
    Result<void> SetDerivedPadding(Vec4 padding) noexcept;

private:
    // 스타일을 바꾼다(명시 표시는 건드리지 않는다).
    Result<void> ApplyStyle(const ButtonStyle& style) noexcept;
    bool styleExplicit_ = false;
    // SetThemeStyle 이름(복사본)·대체 스타일·여백 규칙이다(대체가 null이면 "Button"·명시 스타일
    // 규칙).
    Allocator& themeAllocator_;
    String themeName_;
    ButtonStyleSource themeFallback_ = nullptr;
    ButtonThemePadding themePadding_ = ButtonThemePadding::Keep;
    // 찾은 항목에 padding 규칙을 적용한 스타일이다.
    static ButtonStyle ThemeVariant(const ButtonStyle& found, ButtonThemePadding padding) noexcept;
    void ReleasePointer() noexcept;
    // 눌림 상태가 바뀌면 스타일 여백 + 파생 형식 여백 + 내용 여백을 다시 정한다(UE UpdatePadding).
    void UpdatePadding() noexcept;

    Delegate<void()> onClicked_, onPressed_, onReleased_, onHovered_, onUnhovered_;
    ButtonClickMethod clickMethod_ = ButtonClickMethod::DownAndUp,
                      touchMethod_ = ButtonClickMethod::DownAndUp;
    ButtonPressMethod pressMethod_ = ButtonPressMethod::DownAndUp;
    ButtonClickMethod activeMethod_ = ButtonClickMethod::DownAndUp;
    ButtonPressMethod activePress_ = ButtonPressMethod::DownAndUp;
    Vec2 pressOrigin_{};
    uint32 activatingUser_ = 0;
    FocusCause activatingCause_ = FocusCause::Pointer;
    uint32 hoverCount_ = 0;
    bool focusable_ = true;
    ButtonStyle style_ = DefaultButtonStyle();
    Vec4 contentPadding_{};
    Vec4 derivedPadding_{};
    PointerSource pointerSource_ = PointerSource::Mouse;
    uint32 userId_ = 0;
    uint32 pointerId_ = 0;
    uint32 keyUserId_ = 0;
    input::Key pressedKey_ = input::Key::None;
    bool pressed_ = false;
    bool keyPressed_ = false;
};

} // namespace rocks::ui
