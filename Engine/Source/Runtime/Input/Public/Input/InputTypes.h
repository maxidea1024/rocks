#pragma once

#include <Base/Types.h>

// 입력 장치의 키·버튼·축 식별자다. 값은 실행 중 식별용이며 저장 형식(키 바인딩 파일 등)에 숫자를
// 그대로 쓰지 않는다. 저장이 필요하면 이름(KeyName)으로 기록한다.
namespace rocks::input {

// 창의 클라이언트 영역 중 운영체제에 이동 및 최대화를 맡길 부분을 나타낸다.
// UI가 점마다 돌려주는 창 영역이다(UE EWindowZone — GenericApplicationMessageHandler.h 81행).
// Caption은 끌어 옮기는 제목 영역, 창 버튼 셋과 SystemMenu(앱 아이콘 — 누르면 OS 시스템 메뉴)는
// 직접 그린 창 테두리(WindowFrame::Custom)에서 쓴다. 전체 화면에서 제목 줄은 Client다(끌어 옮기지
// 않고, 두 번 누르기는 제목 줄 위젯이 받아 창 모드로 돌린다 — UE SWindowTitleBarArea,
// Docs/Design/UiToolkit 19.2절). 크기 조절 가장자리는 창 계층이 판정한다. Popup은 창 안에 그린
// 팝업(메뉴·콤보·툴팁) 위 client 지점이다 — 직접 그린 창의 크기 조절 가장자리보다 앞선다(창 끝에
// 붙은 메뉴 항목을 눌러도 크기 조절이 시작되지 않는다, Docs/Design/UiToolkit 9.1절 UW7c R6).
enum class WindowRegion : uint8 {
    Client,
    Caption,
    MinimizeButton,
    MaximizeButton,
    CloseButton,
    SystemMenu,
    Popup
};

// 키보드 키다. 문자 배치(QWERTY·AZERTY)와 무관한 물리 위치 기준이다. 예: Key::W는 US 배열의 W
// 자리이며 프랑스 배열에서는 Z가 찍히는 키다. 입력된 문자가 필요하면 InputEventType::Text를 쓴다.
enum class Key : uint8 {
    None,
    A,
    B,
    C,
    D,
    E,
    F,
    G,
    H,
    I,
    J,
    K,
    L,
    M,
    N,
    O,
    P,
    Q,
    R,
    S,
    T,
    U,
    V,
    W,
    X,
    Y,
    Z,
    Digit0,
    Digit1,
    Digit2,
    Digit3,
    Digit4,
    Digit5,
    Digit6,
    Digit7,
    Digit8,
    Digit9,
    F1,
    F2,
    F3,
    F4,
    F5,
    F6,
    F7,
    F8,
    F9,
    F10,
    F11,
    F12,
    Escape,
    Enter,
    Tab,
    Backspace,
    Space,
    Insert,
    Delete,
    Home,
    End,
    PageUp,
    PageDown,
    Left,
    Right,
    Up,
    Down,
    LeftShift,
    RightShift,
    LeftControl,
    RightControl,
    LeftAlt,
    RightAlt,
    LeftSuper,
    RightSuper,
    Minus,
    Equals,
    LeftBracket,
    RightBracket,
    Backslash,
    Semicolon,
    Apostrophe,
    Comma,
    Period,
    Slash,
    Grave,
    CapsLock,
    Numpad0,
    Numpad1,
    Numpad2,
    Numpad3,
    Numpad4,
    Numpad5,
    Numpad6,
    Numpad7,
    Numpad8,
    Numpad9,
    NumpadAdd,
    NumpadSubtract,
    NumpadMultiply,
    NumpadDivide,
    NumpadDecimal,
    NumpadEnter,
    // 모바일 뒤로 가기(Android AKEYCODE_BACK, UE EKeys::Android_Back). 앱을 끝내지 않고 키
    // 이벤트로만 온다(Docs/Design/TouchInput.ko.md 4.2절).
    Back,
    // Pause 키다(UE EKeys::Pause — Win64 VK_PAUSE, Android AKEYCODE_BREAK, iOS HID 0x48, Mac은
    // 없다). 앞 값이 바뀌지 않게 끝에 둔다(Docs/Design/RocksStrata 35.14절 1).
    Pause,
    Count
};

enum class MouseButton : uint8 {
    Left,
    Right,
    Middle,
    X1,
    X2,
    Count
};

// 크기 조절 방향은 포인터를 움직이는 축을 뜻한다.
enum class MouseCursor : uint8 {
    Arrow,
    ResizeHorizontal,
    ResizeVertical,
    Text,
    Hand,
    Crosshair,
    Move,
    ResizeNorthWestSouthEast,
    ResizeNorthEastSouthWest,
    Unavailable,
    Wait,
    // 스포이드다(UE EMouseCursor::EyeDropper — Docs/Design/UiToolkit 25.2절). 표준 OS 커서가 없어
    // 창에 그림을 등록해야 한다(Window::SetCursorImages). 없으면 Crosshair로 보인다.
    EyeDropper
};

// 마지막 커서 값이다(범위 검사).
inline constexpr MouseCursor LastMouseCursor = MouseCursor::EyeDropper;

// 게임패드 버튼이다. 얼굴 버튼은 제조사 표기(A/B, ×/○) 대신 위치(South·East·West·North)로 부른다.
// Xbox 배치에서 South=A, East=B, West=X, North=Y다.
enum class GamepadButton : uint8 {
    South,
    East,
    West,
    North,
    LeftShoulder,
    RightShoulder,
    Back,
    Start,
    LeftThumb,
    RightThumb,
    DPadUp,
    DPadDown,
    DPadLeft,
    DPadRight,
    Count
};

// 게임패드 축이다. 스틱은 [-1, 1](오른쪽·위가 +), 트리거는 [0, 1]이다.
enum class GamepadAxis : uint8 {
    LeftX,
    LeftY,
    RightX,
    RightY,
    LeftTrigger,
    RightTrigger,
    Count
};

// 동시에 다루는 게임패드 수다(XInput 사용자 슬롯 수와 같다).
inline constexpr uint32 MaxGamepads = 4;

// 동시에 추적하는 손가락 수다(UE ETouchIndex::Touch1–Touch10 — Docs/Design/TouchInput.ko.md 3.2절
// TD1). 손가락 번호는 0..MaxTouches-1이다.
inline constexpr uint32 MaxTouches = 10;

// 마우스 커서의 포인터 번호다(UE ETouchIndex::CursorPointerIndex). UI 포인터 이벤트가 마우스와
// 손가락을 한 번호 공간에서 가를 때 쓴다. 손가락 번호와 겹치지 않는다.
inline constexpr uint32 MousePointerIndex = MaxTouches;

inline constexpr uint32 KeyCount = static_cast<uint32>(Key::Count);
inline constexpr uint32 MouseButtonCount = static_cast<uint32>(MouseButton::Count);
inline constexpr uint32 GamepadButtonCount = static_cast<uint32>(GamepadButton::Count);
inline constexpr uint32 GamepadAxisCount = static_cast<uint32>(GamepadAxis::Count);

// 키의 영문 이름이다(예: "W", "LeftShift", "Numpad5"). 진단·저장용이며 지역화하지 않는다. 범위 밖
// 값은 "Unknown"이다. 반환 문자열은 정적 수명이다.
ROCKS_INPUT_API const char* KeyName(Key key) noexcept;

} // namespace rocks::input
