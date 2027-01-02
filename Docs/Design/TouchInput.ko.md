# 터치 입력 — 멀티터치·제스처·터치 조작·모바일 backend

개정 13 (2027-01-02, 5.5절 화면의 눌림 영역을 먼저 물음). 이전: 개정 12(2026-12-27, 4.2절 Android 입력 변환 세부 — 마우스 버튼·휠, 키 테이블, 문자, 패드 트리거, 취소 자리, TD38–TD49. TI5를 TI5a–TI5c로 나눔). 이전: 개정 11(2026-12-27, 5.4절 터치 hover와 이름 바꾸기 글자의 터치 누름 구현). 이전: 개정 10(2026-12-26, 5.3절 게임 UI를 숨기면 터치 조작도 숨음). 이전: 개정 9(2026-12-25, 5.5절 Actor·Component 포인터 이벤트 세부 — 화면 시점, 화면에서 World 찾기, 마우스와 터치를 한 이벤트로, TD33–TD37). 이전: 개정 8(2026-12-25, 5.3절 TI6c 기본 에셋 세부, TD31. TI6b 리뷰 반영 — 터치를 받는 플레이어만 띄움(TD32), 유실 뒤 누름의 주인, 에셋 고르기). 이전: 개정 7(2026-12-25, 5.3절 TI6b 구현 세부 — 그리기와 손가락 받기, 플레이어 연결, 게임으로 보내기, TD28–TD30), 개정 6(2026-12-25, 5.3절 TI6a 구현 세부 — 코드가 보는 값과 UE와 다른 점 목록, TD26·TD27), 개정 5(2026-12-25, TI4 구현 리뷰 반영 — 5.1절 손가락 고르기·Rotate 누적·Flick 조건, 5.2절 눌려 있던 키 무시와 UE와 다른 점, TD22–TD25). 이전: 개정 4(2026-12-25, 5.3절 가상 조이스틱 세부와 TI6 단계 나누기, TD20·TD21), 개정 3(2026-12-25, 5.2절 제스처 키 세부, 5.4절 구현 상태와 fallback 정리, TD17–TD19), 개정 2(2026-11-24, 개정 1에 UE 5.8 교차 검증 반영). 구현은 아래 6절 순서를 따른다.

## 1. 목적과 범위

엔진 1차 목표의 입력(마우스·키보드·게임패드)은 Sandbox까지 연결됐다(EngineRuntime 21.5절). 터치는 아직 코드도 설계도 없다.

- 전체 계획은 touch를 요구한다(EngineImplementationPlan 20.4절 "key/gamepad/touch").
- 입력 상세 계획 19.3절은 "터치·펜·tablet은 I2+ 확장 후보"라고만 적었다.
- mobile은 Android를 먼저 한다는 결정(PlatformLayer "모바일 플랫폼")이 있는데, Android 창·입력 backend가 없다. `PlatformWindow`는 Android에서 Unsupported를 돌려준다.

이 문서가 그 빈자리를 채운다.

- 이 문서는 입력 상세 계획 19.3절의 터치 문장과 "가짜 값을 생성하지 않는다" 규칙의 터치 압력 부분을 대체한다(압력은 지원 표지와 함께 둔다 — 3.1절). 그 문서는 500줄을 넘어 장별 분할 대상이고, 맡은 세션이 다음 수정 때 이 문서를 가리키게 고친다.
- 범위:
  - 멀티터치 이벤트와 상태, 손가락 번호 배정
  - OS backend(Windows 터치 화면·펜, Android)
  - 제스처 인식, 액션 매핑의 터치 소스
  - 터치 조작(가상 조이스틱), UI 터치 라우팅, Actor 터치 이벤트
- 범위 밖:
  - iOS(보류 결정)
  - 펜 기울기·지우개·hover
  - OS 수준 제스처 이벤트(TD12)
  - 접근성 터치 탐색

## 2. UE 5.8 기준

UE 5.8 소스(`C:\github\UnrealEngine`, 경로는 `Engine/Source` 기준)에서 확인했다.

| 층 | UE 5.8 | 내용 |
|---|---|---|
| OS → 앱 | `ApplicationCore/Public/GenericPlatform/GenericApplicationMessageHandler.h:378–414` | `OnTouchStarted(Window, Location, Force, TouchIndex, PlatformUserId, DeviceId)`·`OnTouchMoved`·`OnTouchEnded`·`OnTouchForceChanged`·`OnTouchFirstMove` |
| OS 제스처 | 같은 파일 `:157`, `:354` | `EGestureEvent`(Scroll·Magnify·Swipe·Rotate·LongPress·Pan·Tap·Flick)와 `OnTouchGesture`. 트랙패드나 OS 인식기가 보낸다 |
| 손가락 번호 | `InputCore/Classes/InputCoreTypes.h:254–274, 754` | `ETouchIndex::Touch1–Touch10`과 `CursorPointerIndex`, `EKeys::NUM_TOUCH_KEYS = 11`. `CursorPointerIndex`는 실제 마우스 커서의 포인터 번호다(`Slate/.../SlateApplicationBase.cpp:19`). 손가락과 겹치지 않게 따로 둔다 |
| Windows | `ApplicationCore/Private/Windows/WindowsApplication.cpp:73–85, 2386–2418, 3700, 3760` | `WM_POINTER*`가 기본이다(`UsePointerMessagesForTouch`·`UsePointerMessagesForPen` 모두 true). 터치(`PT_TOUCH`)와 펜(`PT_PEN`)을 모두 터치로 보내고, 압력은 항상 1.0이다. `WM_TOUCH`는 대체 경로다. `WM_POINTERCAPTURECHANGED`는 처리하지 않는다 |
| Android 진입 | `Programs/UnrealBuildTool/Platform/Android/UEDeployAndroid.cs:6057`, `Launch/Private/Android/LaunchAndroid.cpp:20` | UE 자체 Java 클래스 `GameActivity`(`NativeActivity` 상속)와 `android_native_app_glue`를 쓴다. AndroidX games-activity가 아니다 |
| Android 입력 | `LaunchAndroid.cpp:1193–1352`, `ApplicationCore/Private/Android/AndroidInputInterface.cpp:1200–1280` | `AInputEvent`·`AMotionEvent_*`를 읽는다. DOWN·POINTER_DOWN은 Began, MOVE는 Moved, UP·POINTER_UP·CANCEL·OUTSIDE는 Ended가 된다. `pointerId`를 그대로 TouchIndex로 쓰고, 압력은 1.0 고정이다 |
| Android 뒤로 가기 | `LaunchAndroid.cpp:232, 1436` | 기본적으로 Back 키를 소비하고 키 이벤트(`EKeys::Android_Back`)만 보낸다(`GAllowJavaBackButtonEvent = false`). 앱을 끝내지 않는다 |
| 게임 상태 | `Engine/Classes/GameFramework/PlayerInput.h:417–448, 900` | `UE::FTouchState{DeviceId, ViewportRelativeLocation, Pressure}`를 `NUM_TOUCH_KEYS`개 고정 배열로 둔다(`GetTouchStates`). 범위 밖 번호는 버린다(`PlayerInput.cpp:520`) |
| 제스처 인식 | `Engine/Private/GestureRecognizer.cpp`, `PlayerInput.cpp:2393–2399`, `Config/BaseInput.ini:15` | `bEnableGestureRecognizer`(기본 false)가 켜져 있을 때만 돈다. 결과는 `Gesture_Pinch`·`Gesture_Rotate`(`TouchStates[0]`·`[1]` 두 칸)와 `Gesture_Flick`(한 손가락, 0.25 s 안에 떼고 이동 거리 제곱이 10000 초과)이다. Pan·Tap·LongPress 키는 있지만 인식기가 만들지 않는다 |
| Pinch 세부 | `GestureRecognizer.cpp:37–65` | 두 손가락이 닿으면 바로 시작한다. 값은 거리 제곱 비율(`NewDistanceSq / AnchorDistanceSq`, 시작 1.0)이다. 10000은 두 점이 직전 pinch 점에서 100 px 넘게 벗어나면 기준 거리를 다시 잡는 임계다 |
| 액션 매핑 | `EKeys::Touch1–10`, `EKeys::Gesture_*` | 터치와 제스처를 키처럼 매핑에 쓴다(Enhanced Input도 같은 키) |
| Actor 터치 | `GameFramework/PlayerController.h:535–543`, `PlayerController.cpp:219` | `bEnableTouchEvents`(기본 true)·`bEnableTouchOverEvents`. 손가락 아래 Actor·Component에 터치 시작·끝·들어감·나감을 보낸다 |
| 터치 조작 | `GameFramework/TouchInterface.h`, `Slate/Private/Widgets/Input/SVirtualJoystick.cpp:75–96` | `UTouchInterface` 에셋은 컨트롤 목록과 공통 값으로 이루어진다. 공통 값은 활성·비활성 불투명도, 비활성까지 시간, 재중심 시간, 활성 지연, 시작 지연, 재중심 금지다. Slate `SVirtualJoystick`이 그린다. 위치·크기 값은 음수면 오른쪽·아래 가장자리 기준, 1 이하면 화면 비율, 1 초과면 DPI 배율을 곱한 픽셀이다 |
| 마우스 → 터치 흉내 | `UInputSettings::bUseMouseForTouch`(기본 false), `SlateApplication.cpp:5258–5265, 5994–5998` | 왼쪽 버튼을 손가락 0번(Touch1) 터치로 바꾸고, 그 버튼의 마우스 이벤트는 보내지 않는다 |
| 터치 → 마우스 fallback | `SlateApplication.cpp:905–929, 5369` | UI가 처리하지 않은 터치를 마우스로 다시 보낸다(`bTouchFallbackToMouse`, 기본 true) |

## 3. 이벤트와 상태 (Input 모듈)

### 3.1 이벤트

`input::InputEventType`에 셋을 더한다.

| 이벤트 | 필드 | 뜻 |
|---|---|---|
| `TouchBegan` | `touchIndex`·`x`·`y`·`force`·`hasForce` | 손가락(또는 펜)이 닿았다 |
| `TouchMoved` | `touchIndex`·`x`·`y`·`force`·`hasForce` | 위치나 압력이 바뀌었다. UE `OnTouchMoved`와 `OnTouchForceChanged`를 하나로 합쳤다(TD3) |
| `TouchEnded` | `touchIndex`·`x`·`y`·`cancelled` | 떨어졌다. OS가 취소한 경우 `cancelled = true`다. 취소 원인은 Android `ACTION_CANCEL`, Windows `POINTER_FLAG_CANCELED`·capture 상실, 포커스 상실, 큐 손실 복구다 |

- **좌표:** 마우스와 같은 창 client 영역의 물리 픽셀, 좌상단 원점이다. 논리 단위 변환은 입력 상세 계획 19.3절의 좌표 타입 규칙(PW2 DPI 배율)을 따른다.
  - Android 렌더 surface가 창과 크기가 다르면(해상도 배율), backend는 창 좌표를 그대로 넘긴다. viewport 좌표 변환은 view 쪽이 한다(UE `ScreenRect`와 같은 자리).
- **압력:** `force`는 0–1로 정규화한 값이다. OS가 압력을 주면 그 값을 쓰고 `hasForce = true`로 둔다. 주지 않으면 `force = 1.0`, `hasForce = false`다.
  - UE는 Windows·Android 모두 1.0 고정이다. Rocks는 값이 있으면 넘긴다(TD13).
  - 게임이 압력을 모르는 장치와 진짜 1.0을 가를 수 있게 지원 표지를 둔다.
- **창:** 다중 창(PW1·PW5)이 오기 전까지는 창 하나다. PW5가 이벤트에 창 표지를 더할 때 터치도 같은 표지를 쓴다. 터치는 시작한 창에 묶이며, 끝날 때까지 그 창이 받는다(OS 포인터 capture와 같다).
- **손가락 번호:** `touchIndex`는 OS 포인터 ID가 아니라 backend가 배정한 번호다(3.2절).

### 3.2 손가락 번호

- 번호는 0부터 `MaxTouches - 1`(= 9)까지 10개다(UE `Touch1–Touch10`). 마우스 커서의 포인터 번호는 `MousePointerIndex`(= 10, UE `CursorPointerIndex`)로 따로 둔다. UI 포인터 이벤트(5.4절)가 마우스와 손가락을 한 번호 공간에서 구분할 때 쓴다. 두 값 모두 이름 있는 상수다.
- 배정기는 backend(PlatformWindow) 소유다. OS 포인터 ID를 받으면 비어 있는 가장 작은 번호를 준다.
  - 끝난 번호는 그 프레임 동안 다시 주지 않는다. 배정기는 프레임 경계(`InputState::BeginFrame` 뒤 호스트가 부르는 `Window::EndInputFrame`)에서 번호를 되돌린다.
  - 그래서 한 프레임 안에서 같은 번호가 끝났다가 다시 시작하는 일이 없고, 시작 위치도 덮어쓰지 않는다.
- Windows 포인터 ID는 작은 수가 아니라서 표가 필요하다. Android `pointerId`는 이미 작은 수이지만 같은 배정기를 써서 플랫폼마다 규칙을 하나로 둔다(TD2).
- 빈 번호가 없을 때(11번째 손가락) 이벤트를 만들지 않고, 그 포인터가 끝날 때까지 무시한다. UE도 범위 밖 번호를 버린다. 버린 수는 배정기가 `Window::DroppedTouchCount()`로 센다.

### 3.3 프레임 상태

`InputState`가 손가락마다 다음 값을 들고 `BeginFrame`에서 갱신한다. edge 규칙은 지금의 마우스 버튼 규칙(InputState.cpp)과 같다.

| 질의 | 뜻 |
|---|---|
| `IsTouchDown(index)` | 지금 닿아 있다 |
| `WasTouchBegan(index)`·`WasTouchEnded(index)` | 이번 프레임에 시작했다 / 끝났다. 한 프레임에 시작과 끝이 모두 오면 둘 다 true이고, 상태는 끝난 것이다 |
| `WasTouchCancelled(index)` | 이번 프레임의 끝이 취소였다 |
| `TouchPosition(index)`·`TouchStartPosition(index)`·`TouchDelta(index)` | 현재 위치, 시작 위치, 이번 프레임 이동량 |
| `TouchForce(index)`·`TouchHasForce(index)` | 압력과 압력 지원 여부 |
| `TouchCount()` | 지금 닿아 있는 손가락 수 |

- **포커스 상실:** `FocusLost`와 일시 정지 복귀 규칙은 키와 같다. 포커스를 잃으면 모든 손가락이 `cancelled` 끝이 된다. 복귀할 때 과거 시작 edge는 다시 발사하지 않는다.
- **큐 손실 복구:** `InputQueue`가 한 프레임에 이벤트를 버렸으면(DroppedCount 증가) 그 프레임 `BeginFrame`이 닿아 있는 모든 손가락을 `cancelled` 끝으로 만든다(입력 상세 계획 18.3절의 NeedsResync·Cancelled 규칙). 그 뒤 시작 없이 오는 `TouchMoved`·`TouchEnded`는 무시한다. 다음 `TouchBegan`부터 다시 받는다(require-release). 이 규칙이 없으면 버려진 `TouchEnded` 때문에 손가락이 눌린 채 남는다.
- **고정 크기:** `PlayerController::PlayerInput()` 스냅숏이 이 상태를 그대로 복사하므로, Pawn·Controller 코드는 마우스와 같은 방식으로 읽는다. 터치 상태는 고정 배열이라 프레임 중 할당이 없다.
- **replay:** 터치 이벤트는 입력 상세 계획 I08 replay에 기록한다. 제스처는 터치 상태에서 결정적으로 다시 계산하므로 기록하지 않는다. I08 schema에 터치 열을 더한다.

### 3.4 마우스로 터치 흉내 (데스크톱 시험)

설정 `input.use_mouse_for_touch`(UE `bUseMouseForTouch`, 기본 false)를 켜면 왼쪽 버튼의 누름·이동·뗌이 손가락 0번 터치의 시작·이동·끝이 된다. 이때 그 버튼의 마우스 이벤트는 만들지 않는다. UE와 같고, 같은 입력을 게임이 두 번 처리하지 않게 하기 위해서다. 다른 버튼, 휠, 왼쪽 버튼을 누르지 않은 커서 이동은 마우스 이벤트로 남는다. 모바일 게임을 데스크톱 Tryout에서 시험하는 용도다.

## 4. OS backend (PlatformWindow)

### 4.1 Windows 터치 화면·펜

- `WM_POINTERDOWN`·`WM_POINTERUPDATE`·`WM_POINTERUP`를 받는다. `GetPointerType`이 `PT_TOUCH`나 `PT_PEN`이면 터치로 만들고 `DefWindowProc`에 넘기지 않는다. 그러면 OS가 마우스 메시지를 따로 만들지 않는다. UE 기본과 같다(펜 포함 — TD6).
- `PT_MOUSE`는 기존 `WM_MOUSE*` 경로를 쓴다.
- 좌표는 `ScreenToClient`로 client 픽셀로 바꾼다.
- 압력: 터치는 `GetPointerTouchInfo`의 `pressure`(0–1024, `TOUCH_MASK_PRESSURE`가 있을 때)를, 펜은 `GetPointerPenInfo`의 `pressure`(0–1024, `PEN_MASK_PRESSURE`가 있을 때)를 0–1로 나눈다. 없으면 `hasForce = false`다.
- 취소: `WM_POINTERUP`에 `POINTER_FLAG_CANCELED`가 있으면 취소 끝이다.
  - Rocks는 `WM_POINTERCAPTURECHANGED`도 그 포인터의 취소 끝으로 본다. UE는 이 메시지를 처리하지 않는다. capture를 잃은 포인터가 눌린 채 남지 않게 하려고 더했다.
- 검증: 이벤트 변환은 Win32 메시지 값을 직접 넣는 단위 시험으로 한다. 실제 터치 화면·펜은 사람이 확인하고, 장비가 없으면 NOT RUN으로 남긴다.

### 4.2 Android 창·입력

앱 진입, 창 신호, 스레드, 패드 슬롯과 진동은 [Android 실행 기반](AndroidPlatform.ko.md) 3–5절이 정한다. 이 절은 `AInputEvent`를 `input::InputEvent`로 바꾸는 규칙이다.

- **구조:** 규칙은 `PlatformWindow/Private/Common`의 순수 코드다(NDK 헤더 없이 값만 받는다 — iOS·macOS와 같다). `AndroidInputMapping`은 테이블과 판정 함수, `AndroidPointerConverter`는 터치와 마우스, `AndroidPadState`는 패드 한 개, `AndroidKeyConverter`는 키와 문자, `AndroidTextComposer`는 결합 악센트다. `AndroidWindow.cpp`는 NDK 함수와 JNI로 값을 꺼내 넘기기만 하고, Common이 적은 NDK 상수가 헤더와 같은지 `static_assert`로 확인한다.
- **소스 고르기:** 위에서부터 처음 맞는 줄이다.

  | 이벤트 | 소스 | 처리 |
  |---|---|---|
  | 키 | `MOUSE` | 소비하고 버린다. OS가 마우스 뒤로·앞으로 버튼을 `AKEYCODE_BACK`·`AKEYCODE_FORWARD`로 한 번 더 보낸다. 버튼은 모션 이벤트로 이미 왔다 |
  | 키 | `GAMEPAD`·`JOYSTICK` | 패드 버튼이면 패드로 간다. 아니면 아래 키 규칙이다 |
  | 키 | 그 밖 | 키와 문자 |
  | 모션 | `JOYSTICK` | 패드 축 |
  | 모션 | `MOUSE` | 마우스 |
  | 모션 | `CLASS_POINTER` 비트가 있는 그 밖(터치 화면, 펜) | 터치 |
  | 모션 | 그 밖(터치 패드, 트랙볼) | 처리하지 않는다. 좌표가 화면 자리가 아니다(TD41) |

- **터치:**
  - `ACTION_DOWN`·`ACTION_POINTER_DOWN`은 시작이다. `ACTION_DOWN`은 첫 손가락이므로, 끝을 받지 못한 손가락이 남아 있으면 먼저 마지막 자리의 취소로 끝낸다.
  - `ACTION_MOVE`는 그 이벤트의 모든 포인터 이동이다(history 샘플은 최신 값만 쓴다. UE와 같다).
  - `ACTION_UP`·`ACTION_POINTER_UP`은 끝이다. `FLAG_CANCELED`(API 33, 손바닥으로 판정)가 있으면 취소 끝이다.
  - 손가락은 장치 번호와 포인터 번호로 가른다. 포인터 번호는 장치마다 0부터다. 취소와 남은 손가락 정리는 그 장치의 손가락만이다.
  - `ACTION_CANCEL`은 그 장치의 모든 손가락의 취소 끝이다. 자리는 손가락마다 자기 포인터의 자리다. 이벤트에 그 포인터가 없으면 마지막으로 보낸 자리다.
  - `ACTION_OUTSIDE`는 시작이 없던 포인터이므로 무시한다(TD15). hover는 만들지 않는다(9절).
  - 압력은 `AMotionEvent_getPressure`를 0–1로 자른 값이다. 장치가 압력을 보고하지 않으면(`InputDevice` 축 범위가 없으면) `hasForce = false`다.
- **마우스:**
  - 버튼은 `AMotionEvent_getButtonState`를 지난 상태와 견주어 바뀐 것마다 누름이나 뗌 하나를 만든다(TD38). PRIMARY·SECONDARY·TERTIARY·BACK·FORWARD가 Left·Right·Middle·X1·X2다. 모든 마우스 모션 이벤트에서 견준다.
  - `ACTION_DOWN`인데 버튼 상태가 0이면 OS가 터치 패드 제스처로 만든 가상 손가락이다(TD46). 끝날 때까지 누름과 이동을 만들지 않는다. 손가락이 하나면 세로로 움직인 만큼 휠이다(64 픽셀에 한 칸, 아래로 가면 +). 둘 이상이면 버린다.
  - `ACTION_CANCEL`은 `CaptureLost`다(TD47). 눌린 버튼이 없으면 만들지 않는다.
  - `ACTION_HOVER_EXIT`의 자리는 이동으로 보내지 않는다.
  - 순서는 이동, 누름·뗌, 휠이다. 이벤트의 자리가 지난 자리와 같으면 이동을 만들지 않는다. 버튼과 휠에는 자리를 싣는다.
  - 누름의 `clickCount`는 왼쪽 버튼만 1과 2를 번갈아 센다(다른 플랫폼 창과 같다 — TD45). 앞 누름을 뗀 때부터 300 ms(`ViewConfiguration`의 두 번 누르기 시간) 안에, 앞 누름 자리에서 가로세로 16 픽셀 안에 다시 누르면 2다.
  - 휠은 `ACTION_SCROLL`의 `AXIS_VSCROLL`이다(칸 단위, 위로 +). 0이면 만들지 않는다. 가로 휠은 `InputEvent`에 없다.
  - 포커스를 잃으면 버튼 상태를 비운다(뗌은 `FocusLost`가 대신한다). OS는 누른 채인 마우스의 이동을 계속 보내므로, 그때 눌려 있던 버튼은 떼는 것이나 새 `ACTION_DOWN`을 볼 때까지 무시한다. 취소 뒤에도 같다.
  - 큐가 넘쳐 이벤트를 버렸으면 다음 마우스 이벤트가 자리를 다시 보낸다.
- **키:** `input::Key`는 물리 자리다(모든 플랫폼이 같다).
  - 문자 자리의 키(문자, 숫자, 문장 부호)는 스캔 코드(`AKeyEvent_getScanCode` — Linux `KEY_*`)로 정한다. 언어 자판이 키코드를 바꾸기 때문이다. 독일어 자판에서 US Y 자리의 키코드는 `AKEYCODE_Z`다(TD49). Z 왼쪽에 하나 더 있는 키(`KEY_102ND`)는 `Key`가 없어 문자만 넣는다(Windows와 같다).
  - 스캔 코드가 0이거나(화면 키보드, `adb shell input`) 문자 자리가 아니면 키코드로 정한다. Caps Lock과 Ctrl을 바꾸는 것 같은 OS 설정은 키코드에 있으므로 그 밖의 키는 늘 키코드다.
  - `AKEYCODE_*`를 물리 자리가 같은 `input::Key`로 바꾼다. 문자, 숫자, 문장 부호, F1–F12, 편집·방향, modifier(META는 Super), 숫자 패드 전부다. `AKEYCODE_BREAK`는 Pause다. 숫자 패드는 Num Lock과 상관없이 숫자 패드 키다(Windows와 같은 물리 자리). OS가 Num Lock이 꺼졌을 때 대신 보내는 방향 키는 오지 않는다. 테이블에 없고 문자도 없는 키는 처리하지 않아 OS가 받는다(볼륨, 전원).
- **문자:** 하드웨어 키보드를 누르면(반복 포함) `Text`를 만든다. 문자는 JNI `KeyCharacterMap.load(deviceId).get(keyCode, metaState)`로 묻는다(TD39).
  - 제어 문자(0x20 미만, 0x7F)는 만들지 않는다. Ctrl·Meta 조합은 OS 테이블이 0을 준다. 왼쪽 Alt 조합은 OS 테이블에 문자가 있어도 넣지 않는다(TD48).
  - 결합 악센트(`COMBINING_ACCENT` 비트)는 다음 문자까지 들고 있다가 `getDeadChar`로 합친다. 합쳐지지 않으면 악센트와 문자를 차례로 만든다(Windows와 같다). 포커스를 잃거나 다른 장치의 문자가 오면 버린다.
  - 키 테이블에 없어도 문자가 있으면(`AT`·`POUND`·`STAR`·`PLUS`) `Text`만 만들고 소비한다.
  - 화면 키보드와 조합 입력은 PW3(IME)이다.
- **게임패드:** 버튼 배치는 UE `AndroidGameControllerMapper`의 표준 배치다. `DPAD_CENTER`는 South, `MENU`는 Start, 패드가 보낸 `BACK`은 Back이다(TD42).
  - 트리거는 LTRIGGER·BRAKE와 RTRIGGER·GAS 가운데 큰 값이다. 그 축이 하나도 없는 장치는 `BUTTON_L2`·`BUTTON_R2`를 축 1로 본다(TD40). 축이 있는지는 장치를 앉힐 때 JNI로 한 번 묻는다. 묻지 못하면 있는 것으로 본다.
  - 방향 버튼은 키로 온 것과 HAT 축으로 온 것을 따로 들고 합친다. 키로 방향을 보내는 패드에서 스틱을 움직여도 누른 방향이 풀리지 않는다.
- **뒤로 가기:** `input::Key`에 `Back`을 더한다(UE `EKeys::Android_Back`). `AKEYCODE_BACK`은 기본적으로 소비하고 키 이벤트만 보내며, 앱을 끝내지 않는다. UE와 같다. 끝낼지는 게임이 정한다.
- **검증:** 변환은 값을 직접 넣는 단위 시험으로 한다(EngineTests — 모든 플랫폼에서 돈다). 이어서 에뮬레이터의 Sandbox APK에 `adb shell input`과 `uinput`(가상 마우스, 키보드, 패드)으로 넣어 게임 스레드까지 오는지 로그로 본다. Sandbox `--log-input`이 게임 스레드에 온 이벤트를 하나씩 로그로 남긴다(시험용 — 누른 문자도 남으므로 기본은 꺼짐). 실제 기기의 터치·압력은 사람이 확인하고, 기기가 없으면 NOT RUN으로 남긴다.

### 4.3 iOS 창·입력

변환 규칙은 [iOS 실행 기반](IosPlatform.ko.md) 6.3–6.5절이다. 요약:

- **터치:** `touchesBegan:`·`touchesMoved:`·`touchesEnded:`·`touchesCancelled:`를 `TouchIndexAllocator`(키는 `UITouch*`)로 번호를 매겨 3.1절 이벤트로 바꾼다. 위치는 `locationInView:` × `contentScaleFactor`(client 픽셀), 압력은 3D Touch가 있을 때만 `force / maximumPossibleForce`(TD13 — 없으면 `hasForce = false`).
- **하드웨어 키보드:** `pressesBegan:`·`pressesEnded:`의 `UIKey.keyCode`(HID usage)를 표(`Private/Common/IosInputMapping.cpp`, EngineTests `IosInputMapping_*`)로 `input::Key`에 대응하고, Command·Control 조합이 아닌 `characters`를 `Text`로 넣는다.
- **게임패드:** macOS와 같은 GameController 구현(`Private/Apple/AppleGamepad.mm`)이다.
- **검증(2026-12-06, iPhone 17 시뮬레이터):** 탭(touch 0 시작·끝, client 픽셀 = 점 × 3), 두 손가락 Pinch·Rotate 제스처, 하드웨어 키(Backspace·Enter·Up)가 Sandbox Pawn 로그까지 왔고, UiDemo 갤러리가 터치 스크롤된다. 게임패드는 이 Mac에 연결된 패드가 없어 실행 확인을 하지 못했다.

## 5. 게임 쪽 처리

### 5.1 제스처 인식

`Gameplay`의 `PlayerController`가 입력 스냅숏 다음에 `TouchGestureRecognizer`를 돌린다. UE `UPlayerInput`이 `FGestureRecognizer`를 부르는 자리와 같다. 설정 `input.enable_gesture_recognizer`(UE `bEnableGestureRecognizer`, 기본 false)가 켜져 있을 때만 돈다.

| 제스처 | 판정(수치는 UE와 같다) | 값 |
|---|---|---|
| Pinch | 손가락 둘이 닿으면 시작한다. 두 점이 직전 pinch 점에서 `PinchReanchorDistanceSquared`(UE 10000 px²)를 넘게 벗어나면 기준 거리를 다시 잡는다 | 기준 거리 제곱 대비 현재 거리 제곱의 비율(시작 1.0) |
| Rotate | Pinch와 같은 두 손가락 | 시작한 뒤 돌린 각의 합(도). 화면에서 시계 방향이 + |
| Flick | 손가락 하나. `FlickMaxSeconds`(UE 0.25 s) 안에 떼고, 이동 거리 제곱이 `FlickMinDistanceSquared`(UE 10000 px²)를 넘음 | 이동 방향 각(도), 뗀 프레임에 한 번 |

- **손가락 고르기(TD22):** 닿아 있는 손가락 가운데 번호가 작은 둘을 고르고, 둘 다 닿아 있는 동안 바꾸지 않는다. 하나가 떨어졌는데 다른 손가락이 남아 있으면 남은 손가락으로 바꾸고 제스처를 잇는다. 이때 기준 거리와 직전 각도를 새로 맞추므로 값이 튀지 않는다. UE는 닿은 수만 세고 위치는 늘 0번과 1번에서 읽는다. Rocks에서는 UI가 0번을 가진 채 게임이 1번과 2번을 받는 일이 흔해서(5.4절) 그대로 옮기면 틀린 값이 된다.
- **Rotate 누적(TD23):** 프레임마다 각도 차이를 (−180, 180]으로 접어 더한다. UE는 [0, 360)으로 접은 두 각도를 그대로 빼서, 0도를 지나면 값이 약 360만큼 튄다. 0도를 지나지 않으면 값이 같다.
- **Flick 조건(TD24):** 처음부터 끝까지 손가락 하나였고 취소되지 않은 터치만 Flick이 된다. 도중에 둘째 손가락이 닿으면 모두 뗄 때까지 Flick이 없다. OS가 취소한 터치와 포커스를 잃어 끝난 터치도 Flick이 아니다. 시작할 때 현재 위치를 시작 위치로 맞춘다. UE는 맞추지 않아서, 앞 제스처와 떨어진 곳을 짧게 탭하면 앞 위치와의 차이로 Flick이 나온다.
- 임계값은 모두 이름 있는 상수이다.
- 거리 임계는 UE처럼 픽셀 단위라 기기 DPI에 따라 체감이 다르다. Rocks는 PW2 DPI 배율이 생기면 임계에 그 배율을 곱한다(TD14). 그 전에는 배율 1.0이다.
- 제스처는 시작·진행·끝 단계를 가진 값이다. `PlayerController`에서 질의하고(`Gesture(TouchGesture::Pinch)`), 액션 매핑의 소스가 된다(5.2절).
- Tap·LongPress·Pan은 인식기에 넣지 않는다. 터치 소스와 매핑 trigger(Tap·Hold)로 만든다. UE 인식기도 이 셋을 만들지 않는다.
- 시험: 고정 delta 프레임과 합성 이벤트 열로 golden 시험한다. 판정이 프레임 수와 고정 delta로 정해지므로 시간에 기대지 않는다.

### 5.2 액션 매핑의 터치 소스

입력 상세 계획 I05–I07(액션·trigger·context·rebind, Enhanced Input 구조 — ComponentCatalog CD7·CR21)에 다음 소스를 더한다.

- **손가락 키** `InputKey::FromTouch(0–9)`: 디지털 값(닿음)과 2D 값(위치)이다. 저장 이름은 UE `EKeys`와 같은 `Touch1`–`Touch10`이다(InputActions IAD4 — 키 이름은 업계 공용 식별자). 구현돼 있다(CR21 IA1).
- **제스처 키** `InputKey::FromGesture(TouchGesture)`: 종류는 `InputKeyKind::Gesture`, 1D 축 값이다. 저장 이름은 `Gesture_Pinch`·`Gesture_Rotate`·`Gesture_Flick`이다.
  - UE의 `Gesture_Pan`·`Gesture_Tap`·`Gesture_LongPress`는 UE 인식기도 만들지 않으므로 키를 두지 않는다. 그 이름은 `ParseInputKey`가 `NotFound`를 낸다.
  - 값은 그 플레이어의 `TouchGestureRecognizer`에서 읽는다. `ActionEvalContext::gestures`로 넘기고, 인식이 꺼져 있으면 null이라 늘 빈 표본이다.
  - 표본: `down`은 진행 중, `pressed`는 이번 프레임에 시작, `released`는 이번 프레임에 끝이다. 원시값은 진행 중이거나 이번에 시작했으면 제스처 값, 아니면 0이다.
  - 끝난 제스처의 값은 0이다(TD17). 그래서 액션이 다음 평가에 Completed로 끝난다. UE `InputGesture`는 `RawValue`에 마지막 값을 남겨 Enhanced Input 액션이 계속 작동한다.
  - 정확히 오른쪽(0도) Flick은 키 값이 360이다(TD18). 0이면 축 액션이 작동하지 않는다. `PlayerController::Gesture`의 값은 그대로 0이다.
  - Pinch·Rotate 액션은 손가락을 뗀 그 평가에 Completed가 된다. Flick은 한 프레임에 시작하고 끝나므로 그 평가에 작동하고, 다음 평가에 Completed가 된다.
  - Boolean 액션은 손가락 키처럼 `down || pressed`의 1·0을 쓴다. 그래서 Rotate의 시작 값 0에서도 작동한다. UE는 원시값이 0이 아닌지를 보므로 Rotate가 0인 동안 작동하지 않는다(TD25).
  - 컨텍스트를 바꿀 때의 "눌려 있던 키 무시"([입력 액션](InputActions/04-Evaluation.ko.md) 4.2절 6)는 Pinch·Rotate에도 건다. UE도 모든 키에 `bDown`을 세우므로(`UPlayerInput::ProcessNonAxesKeys`) 새 Boolean 바인딩은 손가락을 뗄 때까지 무시된다. Flick은 눌려 있는 기간이 없어 걸리지 않는다. UE의 Flick은 놓임 이벤트가 없어 `bDown`이 참으로 남고 그 뒤 새 바인딩이 계속 무시되는데, 이것은 따르지 않는다.
  - 리바인딩의 같은 종류 판정(UE `bMatchBasicKeyTypes`)에 제스처 여부를 더한다. 화면의 장치 판정(`IsKeyForScreenDevice`)에서는 터치 장치의 키다. UE는 제스처 키를 키보드·마우스 쪽으로 센다(`IsTouch`가 아니고 패드 키도 아니어서). 손가락으로만 만들 수 있는 입력이라 Rocks는 터치로 본다.
- UI가 처리한 터치는 게임 소스가 받지 않는다(5.4절). 그래서 제스처 인식도 게임 몫의 손가락만 본다.

### 5.3 터치 조작 (가상 조이스틱)

화면에 그린 스틱과 버튼을 손가락으로 눌러 게임패드처럼 쓰는 기능이다. UE `UTouchInterface`(에셋)와 `SVirtualJoystick`(위젯)에 해당한다.

**에셋 `TouchControlsAsset`**(UiScreens 모듈). `InputIconSet`과 같은 자리이고, 그림은 강한 참조라 에셋과 함께 상주한다.

| 필드 | UE | 뜻 |
|---|---|---|
| `controls` | `Controls` | 컨트롤 목록(`TouchControl`) |
| `activeOpacity`·`inactiveOpacity` | 같은 이름 | 조작 중과 쉬는 중의 불투명도(기본 1.0·0.1) |
| `timeUntilDeactiveMs` | `TimeUntilDeactive` | 손을 뗀 뒤 불투명도를 내리기까지(기본 500) |
| `timeUntilResetMs` | `TimeUntilReset` | 그 뒤 제자리로 돌아가기까지(기본 2000, 0이면 돌아가지 않는다) |
| `activationDelayMs` | `ActivationDelay` | 닿고 나서 조작이 시작되기까지(기본 0) |
| `startupDelayMs` | `StartupDelay` | 처음 보이기까지(기본 0) |
| `preventRecenter` | `bPreventRecenter` | 누른 자리로 중심을 옮기지 않는다. UE처럼 늘 조작 중으로 보고 불투명도를 내리지 않는다. 그래서 `startupDelayMs`도 듣지 않는다 |

`TouchControl` 하나의 필드는 `treatAsButton`, `thumbImage`(UE `Image1`)·`backgroundImage`(`Image2`), `center`·`visualSize`·`thumbSize`·`interactionSize`, `inputScale`(기본 1·1), `mainKey`·`altKey`다. 키는 `InputKeyIcon`처럼 저장 이름 문자열이다.

- **위치와 크기 값**: 음수면 오른쪽·아래 가장자리 기준이다. 절댓값 1 이하면 화면에 대한 비율이고, 1을 넘으면 길이다. 길이에는 배율 `max(너비, 높이) / 1024`를 곱한다(너비·높이는 UI 단위). UE `ResolveRelativePosition`·`GetScaleFactor`와 같다.
- **키**: 게임패드 버튼, 게임패드 1D 축, 키보드 키를 받는다. 비었으면 UE처럼 첫 컨트롤은 왼쪽 스틱, 나머지는 오른쪽 스틱이다. 마우스·터치·제스처·2D 스틱 키와 모르는 이름은 `Diagnose`가 알리고, 실행 때는 Warning 뒤 그 키를 보내지 않는다. 진단은 그 밖에 닿을 수 없는 컨트롤(상호작용 크기 0), 값이 늘 0인 스틱(배경 크기 0), 쓰이지 않는 `altKey`(버튼), `mainKey`가 빈 버튼을 알린다. `inputScale`이 (0, 0)이면 UE처럼 (1, 1)로 본다.

**동작 `VirtualJoystickState`**(UiScreens). 그리기와 입력 장치 없이 시험하는 순수 계산이다. 입력은 화면 크기, 손가락 사건(번호·위치), 흐른 시간이고, 출력은 컨트롤마다 그릴 자리와 불투명도, 보낼 키 값이다. UE `SVirtualJoystick`과 같은 규칙이다.

1. 손가락이 쓰이지 않는 컨트롤의 상호작용 상자에 닿으면 그 컨트롤이 손가락을 잡는다. 목록 앞이 먼저다. 누른 자리를 화면 안으로 밀어 넣은 곳이 새 중심이다(`preventRecenter`면 그대로).
2. 엄지는 중심에서 손가락까지의 벡터를 배경 크기의 타원 안으로 자른 자리다. 엄지 상자도 화면 안으로 밀어 넣는다.
3. 스틱 값은 엄지 자리를 반지름으로 나누고 원을 정사각형으로 편 것에 `inputScale`을 곱한 값이다. 세로는 위가 양수다.
4. 축이 아닌 키는 버튼이다. `treatAsButton`이면 잡은 동안 눌림이고, 스틱의 키면 값이 0이 아닌 동안 눌림이다. `treatAsButton`이면 `altKey`를 보내지 않는다. `treatAsButton`인데 `mainKey`가 축(예: 트리거)이면 잡은 동안 `inputScale.x`를 보낸다(TD26).
5. 손을 떼면 엄지가 중심으로 돌아오고 값 0과 버튼 놓음이 한 번 나간다.
6. `activationDelayMs`가 있으면 그 시간이 지나야 1–4를 시작한다. 그 전에 떼면 아무것도 보내지 않는다. 기다리는 동안 움직인 것은 보지 않고 처음 누른 자리에서 시작한다(UE와 같다).
7. 불투명도는 목표값에 초당 3의 비율로 다가간다. 시간이 길어도 목표를 넘지 않는다(UE는 비율이 1을 넘으면 지나친다 — TD21). 닿는 순간 목표도 조작 중 값이 된다. UE는 목표를 프레임 끝에 바꿔서 첫 프레임에 한 번 어두워진다.

같은 키를 여러 컨트롤이 보내면 버튼은 하나라도 눌려 있으면 눌림이고, 축은 잡혀 있는 컨트롤 가운데 목록 뒤의 값이다. 놓인 컨트롤은 다른 컨트롤이 잡고 있는 키를 지우지 않는다.

UE와 다르게 하는 점:

- 화면 크기가 바뀌면 배율이 같아도 다시 배치한다(UE는 배율이나 디스플레이 구성이 바뀔 때만). 잡혀 있는 엄지는 새 배경 크기에 비례해 옮기고, 눌러서 옮긴 중심은 손가락에 맞춰 둔다. 그래서 보내는 값이 그대로이고 다음 이동에도 튀지 않는다.
- 손가락 취소와 capture 상실, 숨기기는 손을 뗀 것으로 친다. 아직 보내지 않은 짧은 누름(TD27)도 버린다.
- 지연 중에 게임으로 간 손가락은 그 끝까지 게임에도 간다(5.4절 누름의 주인 — UE는 시작만 게임에 가고 끝은 가지 않는다).
- 지연 중에는 버튼 누름도 보내지 않는다. UE는 지연 중에도 `treatAsButton`의 누름을 바로 보낸다.
- 한 프레임 안에 눌렀다 뗀 버튼도 한 프레임 동안 눌림으로 보낸다(TD27). 한 프레임 안에 놓았다가 다시 누른 버튼은 놓음과 누름을 같은 프레임에 보낸다(UE는 다음 프레임에 다시 누른다).
- `mainKey`가 빈 버튼은 아무것도 보내지 않고 진단이 알린다(UE는 기본 스틱의 가로 값을 보낸다).
- 놓인 컨트롤이 0과 놓음을 보내 다른 컨트롤의 값을 지우는 일이 없다(위 문단).

**구현 형태.** `VirtualJoystickState::SetControls(컨트롤, 설정)`·`SetSize`로 배치하고, `TouchBegan`·`TouchMoved`·`TouchEnded`·`TouchCancelled`·`ReleaseAll`이 손가락 사건이다. 셋은 이 컨트롤이 그 사건을 가졌는지를 돌려준다. 프레임마다 `Advance(초)`를 부른 뒤 `TakeOutput()`으로 지금 보낼 값 전체(`VirtualJoystickOutput` — 패드 버튼·축·덮을 축 묶음, 키보드 키 집합)를 받는다. 값은 변화가 아니라 상태다. 놓음은 받는 쪽이 지난 값과 비교해 보낸다. 그릴 자리는 `Shape(번호)`, 불투명도는 `Opacity()`다. 에셋은 `TouchControlsAsset::BuildControls`·`JoystickSettings`가 이 값으로 바꾼다.

**그리기와 손가락 받기 `VirtualJoystickElement`**(UiScreens). 플레이어 화면을 채우는 Element다. 키보드 focus를 받지 않는다.

- **닿는 곳:** 자신은 맞지 않고(`SelfHitTestInvisible`), 컨트롤마다 상호작용 상자 크기의 빈 자식을 하나 두어 그 상자만 맞는다. UE 위젯은 화면 전체가 맞아서 그 아래 월드 위젯이 입력을 받지 못한다. Rocks는 상자 밖이 그대로 지나간다. 상자 안에서는 처리하지 않은 입력이 게임으로는 가지만 아래 월드 위젯으로는 가지 않는다.
- **손가락:** 자식에서 올라온 사건을 이 Element가 `VirtualJoystickState`에 넘긴다. 잡으면 처리하고 그 손가락을 capture한다. 시작 지연 중인 손가락은 처리하지 않은 것으로 답하되 capture는 한다. 그래야 상자 밖으로 끌고 나가도 이동과 끝이 온다. capture 상실은 취소다.
- **마우스:** 받지 않고 지나보낸다. `input.use_mouse_for_touch`가 켜져 있으면 왼쪽 단추를 손가락 하나로 받는다(TD28).
- **그림:** 컨트롤마다 배경, 엄지 순서의 `Image` 자식이다. 비어 있는 그림은 만들지 않는다. 텍스처와 머티리얼을 읽는 일은 `Image`의 에셋 brush가 맡는다. 불투명도는 이 Element의 렌더 불투명도 하나로 준다.
- **시간:** 스스로 흐르지 않는다. 프레임마다 `Advance(초)`를 부르고, 자리가 바뀌었을 때만 다시 배치한다.

**플레이어 연결 `PlayerTouchControls`**(UiWorld의 LocalPlayer Subsystem — UE `APlayerController`의 `CreateTouchInterface`·`ActivateTouchInterface`·`SetVirtualJoystickVisibility`).

- 보이는 조건은 UE `ShouldDisplayTouchInterface`와 같다: 터치 플랫폼(Android·iOS)이거나, `input.always_show_touch_controls`가 참이거나, 마우스를 터치로 쓰는 중이다(`InputState::IsMouseTouchEmulation`). UE는 PC를 만들 때 한 번 보지만 Rocks는 프레임마다 본다. 그래서 실행 중에 설정을 바꿔도 따른다. 조건이 거짓이 되면 떼고 에셋도 놓는다.
- 손가락 사건은 첫 LocalPlayer의 것이므로 터치 조작도 첫 플레이어에게만 띄운다(TD32). 다른 플레이어가 고른 에셋과 보임은 기억해 두고, 그 플레이어가 첫째가 되면 띄운다.
- 처음 보일 때 `input.default_touch_controls`의 에셋을 비동기로 읽어 붙인다. 값은 패키지 경로이고, 비었으면 붙이지 않는다. 경로가 바뀌면 새 에셋으로 바꾼다. 에셋 매니저는 `GameViewportUiSubsystem::InputAssets`다.
- `Activate(AssetId)`는 다른 에셋으로 바꾸고, 빈 id는 끈다. `ActivateDefault()`는 설정의 에셋으로 되돌린다. 새 에셋을 읽는 동안은 앞 컨트롤이 남고, 준비된 프레임에 바뀌면서 잡고 있던 것을 모두 놓는다. 끄면 바로 놓는다(UE는 끌 때 `FlushPressedKeys`). 앞 읽기가 실패했거나 진행 중이어도 끌 수 있다. 이미 떠 있는 에셋으로 되돌리면 다시 읽지 않고 잡고 있던 것도 그대로다. 다른 것을 고르면 진행 중인 앞 읽기는 버린다.
- 읽지 못하면 Error를 한 번 남기고 앞 컨트롤을 그대로 둔다. 없던 상태면 없는 채로 있는다. 붙일 때 `Diagnose` 결과는 Warning이다.
- 이 상태는 LocalPlayer와 함께 산다. 그래서 맵을 옮겨도 고른 에셋과 보임이 남는다. UE는 PC마다 새로 만들어 기본 에셋으로 돌아간다.
- `SetVisible(보임)`은 숨기거나 보인다. 숨긴 동안에는 손가락을 받지 않고, 잡고 있던 것은 놓는다. 다시 보이면 불투명도가 목표값에서 시작한다.
- 게임 UI를 숨기면(`PlayerController::SetGameUiHidden` — 스크린샷, 디버그 화면) 터치 조작도 `SetVisible(false)`와 같이 숨는다. `IsVisible`은 바뀌지 않고, UI를 다시 보이면 앞의 보임으로 돌아온다.
- 화면의 자리는 `GameViewportUi`가 플레이어마다 하나씩 든다(`EnsureTouchControls`). viewport를 떼었다 붙이면 새 Element에 다시 넣는다.
- 다른 UI 위젯보다 아래, 월드 위젯과 디버그 글자보다 위에 둔다. UE는 붙인 순서라 메뉴를 나중에 붙이면 메뉴가 위인데, 그 결과와 같다.

**엔진 기본 에셋 `/Engine/Input/DefaultTouchControls`**(TI6c — UE `/Engine/MobileResources/HUD/DefaultVirtualJoysticks`). `input.default_touch_controls`의 기본값이다. UE `BaseInput.ini`도 기본 에셋을 가리키고 `bAlwaysShowTouchInterface`는 끈다.

- 스틱 둘이다. 키는 비워 두므로 왼쪽이 왼쪽 스틱, 오른쪽이 오른쪽 스틱이다. 나머지 설정은 에셋의 기본값이다.

  | 컨트롤 | `center` | `visualSize` | `thumbSize` | `interactionSize` |
  |---|---|---|---|---|
  | 왼쪽 | (170, −150) | (200, 200) | (90, 90) | (300, 300) |
  | 오른쪽 | (−170, −150) | (200, 200) | (90, 90) | (300, 300) |

- 세로로 든 화면에서는 두 상호작용 상자가 가운데에서 조금 겹친다. 겹친 곳은 목록 앞인 왼쪽이 받는다.
- 그림은 자체 제작한 흰 원 둘이다: `/Engine/Input/TouchStickBackground`(512, 옅은 면과 테두리)와 `/Engine/Input/TouchStickThumb`(256). 그라데이션이 없다. 소스는 `Engine/SourceArt/Input/`이고 텍스처 그룹은 UI다.
- **쿠킹:** `Engine/Config/EngineContent.json5`의 `requiredAssets`에 넣어 늘 담는다(TD31). 그림은 Hard 참조라 함께 든다. 게임이 설정을 다른 에셋으로 바꾸면 그 에셋은 게임의 `CookSettings` `alwaysCook`에 넣는다.
- 형식 판이 올라 다시 만들 때는 같은 id로 만든다(`asset-import`·`asset-new`의 `--asset-id`). id는 `EngineContent.json5`에 있다.
- Strata의 새 에셋 메뉴에는 입력 분류의 "Touch Controls"로 나온다(UE "Touch Interface Setup"). 편집은 일반 에셋 창이다.

**게임으로 보내기**(TD20). UE는 게임패드 사건을 Slate로 보내되 먼저 focus를 게임 viewport로 옮기므로, 사건이 늘 게임으로 간다. Rocks는 focus를 건드리지 않고 게임 입력 목록에 직접 더한다.

- `GameInputFilter::Filter`가 사건 라우팅과 `Sync` 뒤에 플레이어마다 `PlayerTouchControls`의 값을 toGame 끝에 더한다. 그래서 같은 프레임에 게임이 받는다.
- 지난 프레임에 보낸 값은 `GameInputFilter`가 기억한다. 플레이어가 지워지거나 ControllerId가 바뀌거나 viewport에서 떨어져도 다음 `Filter`가 놓음을 보낸다. `FocusLost`는 이 기억을 비운다(`InputState`도 그때 가상 상태를 비운다).
- 입력 큐가 사건을 버린 프레임에는 호스트가 `Filter` 앞에서 `NoteEventsLost`를 부른다. 손가락을 뗀 사건이 버려졌을 수 있으므로 모든 플레이어의 컨트롤을 놓는다. 손가락을 떼었다 다시 누르면 다시 잡힌다. 버려진 것은 그 프레임의 남은 사건보다 뒤의 것이므로 그 프레임의 라우팅이 끝난 뒤에 놓는다. 이때 손가락과 마우스 단추, 게임이 가졌던 키의 주인 기록도 비운다. 그러지 않으면 다음 누름이 옛 주인에게 간다. UI가 가졌던 키는 남긴다(이어지는 자동 반복이 게임에 새 누름으로 가지 않게).
- `Filter`가 실패하거나 `Reset`을 부르면 앞 프레임을 통째로 잃은 것이다. 다음 `Filter`가 새 사건을 라우팅하기 전에 놓는다. 그래서 그 프레임에 새로 닿은 손가락은 잡힌다.
- 메뉴가 게임 입력을 막는 동안(viewport 입력 무시, 활성 화면의 Menu 모드나 modal)에는 보내지 않고, 잡혀 있던 값은 놓는다. 막힘이 풀렸을 때 아직 잡고 있으면 다시 보낸다(TD30).
- 마우스 capture 중에도 손가락은 화면 UI를 먼저 거친다(TD29).
- 패드 키는 새 사건 `InputEventType::VirtualGamepadState` 하나다: 패드 번호(그 플레이어의 ControllerId), 버튼, 축, 덮을 축 묶음. 값이 있거나 방금 놓은 프레임에만 보낸다.
- `InputState`는 패드마다 실제 상태와 가상 상태를 따로 들고 합친다. 버튼은 합집합이고, 덮을 축은 가상 값이 이긴다. 실제 패드가 없어도 가상 상태가 살아 있는 동안 연결된 것으로 본다. 실제 패드 사건이 가상 버튼을 놓게 하지 않는다. `FocusLost`와 사건 유실은 가상 상태만 지운다. 실제 패드는 상태가 바뀔 때 폴링이 알리고, 큐가 가득 차 넣지 못한 변화는 backend가 다음 폴링에 다시 넣는다. dead zone은 합친 값에 건다(UE도 `PlayerInput`에서 건다).
- 키보드 키는 눌림이 바뀔 때 `KeyDown`·`KeyUp`이다. 같은 키를 실제 키보드가 게임에서 누르고 있으면 둘 다 놓을 때까지 눌림이다.

시간은 게임 창 UI의 프레임 시간(`Application::GetFrameTime`)이다. UI 프레임이 새로 시작됐을 때만 그 간격만큼 흐른다. 게임이 멈춰도 흐른다(UE Slate Tick과 같다).

### 5.4 UI 터치 라우팅

- 터치는 마우스와 같은 포인터 이벤트로 간다(`ui::PointerEvent` — `source`가 `Touch`, `pointerId`가 손가락 번호, 버튼은 늘 왼쪽). 변환은 `ui::InputAdapter`(화면 UI)와 `GameViewportUi`(월드 위젯)가 한다. capture·끌기 감지·누름 관찰자는 (종류·사용자·포인터 번호)마다 따로다. 구현돼 있다(UiToolkit UW 단계).
- **마우스 fallback은 따로 두지 않는다(TD19).** UE는 Slate widget의 터치 처리기와 마우스 처리기가 달라서, 처리하지 않은 터치를 같은 widget의 마우스 처리기로 다시 보낸다(`bTouchFallbackToMouse`). Rocks Element는 처리기 하나(`OnPointerEvent`)가 둘을 모두 받으므로 UE 기본값(켬)과 결과가 같다. 터치를 다르게 다루는 Element만 `source`를 본다.
- UI가 처리한 터치는 게임 소스에서 빠진다(5.2절). `GameInputFilter`가 손가락마다 누름의 주인(UI·게임)을 기억해 이동과 끝을 같은 쪽에 보낸다(UiToolkit 51.6절).
- UI 쪽에 요청했던 두 차이도 구현됐다(UiToolkit 20.18절): 터치가 닿은 동안의 hover 들어옴·나감 통지(UE `OnMouseEnter`·`OnMouseLeave` — `SlateApplication.cpp` `RoutePointerDownEvent`·`RoutePointerUpEvent`), 이름 바꾸기 글자(`InlineEditableText`)의 터치 누름이다.

### 5.5 Actor·Component 터치 이벤트

손가락이나 마우스가 화면에서 가리키는 World의 Actor와 컴포넌트에 누름·놓음·들어옴·나감을 알린다. UE의 터치 이벤트(`OnInputTouchBegin` 등)와 마우스 이벤트(`OnClicked`·`OnBeginCursorOver` 등)는 판정이 같다. Rocks에는 마우스 쪽도 아직 없으므로 함께 만든다.

**화면 시점 `PlayerSceneView`**(Gameplay). 한 플레이어의 화면에 마지막으로 그린 장면의 시점이다: `viewProjection`, `origin`, `rectMin`·`rectSize`(게임 viewport 지역 픽셀), `cursorOverWorld`(마우스 커서가 보이고 화면 UI가 가리지 않음, 기본 거짓).

- `RayThrough(pixel, start, direction)`(UE `DeprojectScreenToWorld`), `Project(world, pixel)`(UE `ProjectWorldToScreen` — 원근 시점의 카메라 뒤면 거짓), `MightSee(bounds)`, `IsValid()`를 가진다. 지금 UiWorld의 `WorldWidgetPlayerView`에 있는 계산을 여기로 옮기고, 그 타입은 이것을 상속해 마우스 자리만 더한다(계산이 두 벌이 되지 않게).
- 호스트가 장면을 그릴 때마다 `GameInstance::SetLocalPlayerView(player, view)`로 넣고, 그리지 않는 프레임에는 `ClearLocalPlayerView`로 비운다. 분할 화면이나 화면비 고정으로 자리가 줄어든 결과도 이 값에 든다. 입력은 플레이어가 보고 있는 앞 프레임의 시점으로 판정한다(UE도 마지막 카메라 값을 쓴다). World를 바꾸면 엔진이 시점을 비운다. 떠난 World의 카메라로 새 World를 맞히지 않기 위해서다.
- `GameInstanceClient`가 엔진 프레임마다 각 `PlayerController`에 넘긴다(제스처 설정과 같은 자리).

**화면에서 World 찾기**(`PlayerController`, UE 같은 이름의 함수들).

- `DeprojectScreenPosition(pixel, start, direction)`, `ProjectWorldLocation(world, pixel)`.
- `HitResultAtScreenPosition(pixel, filter, complex, hit)`: 광선을 `hitResultTraceDistance`(UE 100000 cm)까지 쏘아 처음 막는 것을 준다. `HitResultUnderCursor`·`HitResultUnderFinger(finger, …)`는 그 자리로 부른다.
- 시점이 없거나 자리 밖이면 거짓이다. 자리 밖 판정은 UE에 없다. 분할 화면에서 남의 화면을 눌러 내 World를 맞히는 일을 막는다.
- 파괴를 요청한 컴포넌트와 Actor는 지나치고 그 뒤의 것을 준다. Rocks의 물리 body는 프레임 끝에 없어지지만, UE는 파괴하는 순간 등록을 풀기 때문이다.

커서 자리만 필요하면 `GetMousePosition`, 화면 전체 크기는 `GetViewportSize`다. 둘은 시점이 없어도 된다([EngineRuntime 20.5절](EngineRuntime/20-ControllerPawn.ko.md)).

**설정**(`PlayerController` 속성).

| 필드 | UE | 기본 |
|---|---|---|
| `enableTouchEvents` | `bEnableTouchEvents` | true |
| `enableTouchOverEvents` | `bEnableTouchOverEvents` | false |
| `enableClickEvents` | `bEnableClickEvents` | false |
| `enableMouseOverEvents` | `bEnableMouseOverEvents` | false |
| `clickKeys` | `ClickEventKeys` | 저장 이름 문자열 목록. 비면 왼쪽 마우스 단추 |
| `clickTraceChannel` | `DefaultClickTraceChannel` | `Visibility` |
| `hitResultTraceDistance` | `HitResultTraceDistance` | 100000 cm |

**이벤트.** 마우스와 손가락이 같은 이벤트로 온다(TD33 — UI의 `ui::PointerEvent`와 같은 방식).

- Actor: 가상 hook `OnPointerPressed`·`OnPointerReleased`·`OnPointerEntered`·`OnPointerLeft(const PointerHit&)`와 같은 자리의 이벤트 `actorPointerPressed`·`actorPointerReleased`·`actorPointerEntered`·`actorPointerLeft`. hook을 먼저 부른다.
- `PrimitiveComponent`: 이벤트 `componentPointerPressed`·`componentPointerReleased`·`componentPointerEntered`·`componentPointerLeft`.
- 인자 `PointerHit`(World): `source`(`Mouse`·`Touch`), `finger`(터치), `key`(마우스에서 누른 단추의 저장 이름, `Name`), `cancelled`(OS가 끊은 터치·마우스 capture 상실·포커스 상실의 놓음), `controller`(PlayerController), `hit`(`HitResult`). World는 Input을 모르므로 키는 이름으로 준다.

**순서와 규칙**(UE `ProcessTouchHitResult`·`DispatchTouchHitResult`·`DispatchTouchOverEvents`·`TickPlayerInput`).

1. 자리는 `PlayerController::OnTick`에서 입력 스냅숏 바로 뒤, 제스처와 액션 앞이다. pause 중에도 한다. 원격 플레이어와 입력 소스가 없는 플레이어는 하지 않는다.
2. 누름과 놓음은 그 프레임에 바뀐 손가락·단추만 판정한다. 맞은 것이 없으면 보내지 않는다. 놓음은 누른 대상이 아니라 놓은 자리의 대상에 간다(UE).
3. 누름·놓음은 Actor hook → Actor 이벤트 → 컴포넌트 이벤트 순이다. 들어옴은 Actor → 컴포넌트, 나감은 컴포넌트 → Actor 순이다. 같은 Actor의 다른 컴포넌트로 옮기면 Actor에는 보내지 않는다.
4. over가 켜져 있으면 닿은 손가락(과 마우스)마다 프레임에 한 번 판정한다. 누름은 누름 → 들어옴 순이다. 마우스도 단추를 먼저 보내고 들어옴·나감을 보낸다. 놓음은 놓은 자리로 옮김(앞 대상의 나감과 새 대상의 들어옴 — 다른 대상에서 놓았을 때) → 놓음 → 놓은 대상의 나감 순이다. 손가락은 떼면 늘 나감으로 끝난다. 가리키는 대상은 컴포넌트와 그 Actor를 함께 기억하므로, 컴포넌트가 먼저 파괴돼도 Actor는 나감을 받는다.
5. 처리기가 Actor나 컴포넌트를 지울 수 있으므로 부를 때마다 handle을 다시 푼다. 파괴 대기 중인 것에는 보내지 않는다.
6. 한 프레임 안에 닿았다 뗀 손가락은 누름과 놓음을 차례로 보낸다. `InputState`는 단추마다 프레임의 눌림과 놓임 여부만 알므로 순서는 지금 상태로 정한다. 눌려 있지 않으면 누름 → 놓음, 눌려 있으면 놓음 → 누름이다. 누름은 손가락이 닿은 자리의 대상에 가고, 들어옴과 놓음은 프레임 끝 자리의 대상에 간다.
7. over를 끄거나, 시점이 없어지거나, 입력 소스가 끊기거나 바뀌어 손가락이 사라지거나, 커서가 창을 나가거나, `showCursor`가 꺼져 커서가 보이지 않으면 지금 대상에 나감을 보내고 비운다(TD36). 눌러 끄느라 커서를 잠시 숨긴 동안은 숨기기 직전 자리로 계속 판정한다(UE와 같다 — 누를 때마다 나감과 들어옴이 생기지 않는다). World가 이어지는데 PlayerController만 파괴될 때도 같다.
8. UI가 처리한 터치와 마우스 누름은 게임에 오지 않으므로(5.4절) 여기에도 오지 않는다. UE의 HUD hit box 자리는 두지 않는다. 대신 마우스 over는 UI 위에서도 판정될 수 있으므로, 호스트가 커서가 World 위에 있는지를 시점과 함께 넣는다(`cursorOverWorld` — 게임 viewport는 `GameViewportUi::IsCursorOverWorld`). 손가락 자리는 이 값에 영향을 주지 않는다. 마우스 누름과 놓음은 이 값을 보지 않는다. UI가 처리하지 않은 것만 게임에 오기 때문이다.
9. trace는 complex 형상이다(UE `bTraceComplex = true`).

**입력 쪽에 더하는 것.** `InputState`는 `MouseLeave`에서 커서 자리를 잊는다(`HasMousePosition`이 거짓, UE `CachedCursorPos = (-1, -1)`). 놓임이 끊긴 것인지는 `InputState::WasCancelled(키·마우스 단추)`와 `KeySample::cancelled`로 안다.

**UE와 다른 점**(TD33–TD37 밖).

- 다른 대상 위에서 손가락을 떼면 UE 5.8 코드는 놓음을 먼저 보내고 옮김을 알린다. Rocks는 옮김을 먼저 보낸다. 놓음을 받는 것은 늘 들어옴을 먼저 받는다(UE 코드의 주석이 적은 순서와 같다).
- UE는 `bEnableMouseOverEvents`가 켜져 있으면 앞 Tick에 가리킨 컴포넌트를 누른다. Rocks는 이번 프레임 자리로 다시 판정한다.
- UE `ClickEventKeys`는 `AnyKey`를 받는다. Rocks 키 이름에는 없으므로 쓸 키를 모두 적는다.

화면에 바로 그린 눌림 영역(`ScreenCanvas::AddHitArea`)이 있으면 Actor와 컴포넌트보다 먼저 묻는다([ScreenCanvas 6장](ScreenCanvas.ko.md)).

## 6. 작업 순서

| 단계 | 내용 | 선행 | 검증 |
|---|---|---|---|
| TI1 | Input: 터치 이벤트 셋·`hasForce`·`InputState` 터치 질의·취소·포커스 상실·큐 손실 복구, 배정기(프레임 경계 반환), 마우스 흉내 설정, `Key::Back` | 없음 | 합성 이벤트 단위 시험: edge, 한 프레임 시작+끝, 프레임 안 번호 재사용 없음, 11번째 손가락, FocusLost, 큐 손실 뒤 require-release, 흉내 시 마우스 이벤트 없음 |
| TI2 | Windows `WM_POINTER` 터치·펜 backend, 터치 → 마우스 중복 없음, 취소 플래그·capture 상실 | TI1 | 메시지 변환 단위 시험, 실제 터치 화면·펜은 사람 확인(없으면 NOT RUN) |
| TI3 | `TouchGestureRecognizer`(Pinch·Rotate·Flick)·설정·PlayerController 질의 | TI1, ER S12(완료) | 프레임 기반 golden 시험(UE 판정 수치와 같은 경계) |
| TI4 | 액션 매핑의 제스처 키(손가락 키는 CR21에서 끝남)와 UI 소비 | TI1–TI3, TI7, CR21 | 키 이름·번호·표본·종류 단위 시험, 평가기의 제스처 생애(시작·진행·끝·한 프레임 Flick·0도 Flick·Boolean·인식 꺼짐·컨텍스트 교체), PlayerController에서 합성 터치 → 액션, UI가 가진 손가락은 제스처에 들지 않음 |
| TI5a | `AndroidInputMapping`·`AndroidPointerConverter`·`AndroidPadState`·`AndroidKeyConverter`·`AndroidTextComposer`와 시험, `AndroidWindow` 연결 | TI1, Android 실행 기반 AP2·AP5 | 4.2절의 줄마다 양성·음성 시험, NDK 빌드(`static_assert`) |
| TI5b | PlatformLayer에 창 신호 기록 | TI5a | 문서 검토 |
| TI5c | 에뮬레이터 확인 | TI5a, 다음 묶음의 Android 빌드 | Sandbox APK에 터치·마우스·휠·키·문자·패드를 넣은 logcat. 기기는 사람 확인 |
| TI6a | `VirtualGamepadState` 사건과 `InputState` 합치기, `TouchControlsAsset`·`TouchControl`·진단, `VirtualJoystickState` | TI4, TI7 | 합치기(버튼 합집합·축 덮기·실제 패드 연결과 해제·FocusLost·edge), 배치 값 다섯 구간, 타원 자르기, 정사각형 펴기, 상태 전이와 불투명도(고정 시간), 지연, 취소, 크기 변경, 두 손가락 |
| TI6b | `VirtualJoystickElement`, `PlayerTouchControls`, 설정 둘, `GameInputFilter` 연결 | TI6a | UI CPU 시험(그린 상자, 터치만 받음, 아래로 지나감), 터치 → 액션 끝에서 끝, 에셋 교체·숨김·플레이어 제거 때 놓음, 메뉴가 위 |
| TI6c | 엔진 기본 에셋 `/Engine/Input/DefaultTouchControls`(스틱 둘)와 그림, Strata에서 만들기, Sandbox 화면 확인 | TI6b | 저장소 패키지 셋 읽기(값·키·그림·진단 없음)와 `EngineContent.json5`·설정 기본값 대조, 쿠킹 결과에 셋이 듦, 별도 데스크톱 캡처, 기기 사람 확인 |
| TI7 | UI 터치 라우팅과 게임 소스에서 빼기(5.4절) | TI1, UiToolkit PW5·3.8절 | UiFramework·UiWorld 시험의 터치 열 |
| TI8a | `PlayerSceneView`(UiWorld 계산 옮기기), LocalPlayer의 시점, `PlayerController`의 화면 ↔ World 함수 | TI1, 물리 trace | 투영·역투영 왕복(원근·직교·잘린 자리), 카메라 뒤, 자리 밖, 시점 없음, 실제 물리 장면의 trace, 기존 WorldWidget 시험 그대로 |
| TI8b | `PointerHit`, Actor·Component 이벤트와 hook, `PlayerController` 설정과 보내기, Sandbox에서 클릭 확인 | TI8a | 순서표 전부(누름·놓음·들어옴·나감, 컴포넌트 이동, 한 프레임 탭, 취소, 처리기의 파괴, pause, 설정 켬·끔), 실제 물리 장면에서 합성 터치·마우스 끝에서 끝 |
| — | I08 replay schema에 터치 열 | TI1, I08 | IT21에 터치 열 |

진행(2026-11-24): TI1을 구현했다. `InputEventType::TouchBegan`·`TouchMoved`·`TouchEnded`(`touchIndex`·`force`·`hasForce`·`cancelled`), `MaxTouches`·`MousePointerIndex`, `Key::Back`, `input::TouchIndexAllocator`(끝난 번호는 `EndFrame`까지 잡아 둠), `InputState` 터치 질의·FocusLost 취소·`BeginFrame(events, eventsLost)` 손실 복구·require-release, `InputState::SetMouseTouchEmulation`(설정 `input.use_mouse_for_touch`는 호스트가 프레임마다 넣는다 — 아래 설정 연결)이다. 시험은 `Input_Touch*`·`Input_MouseTouchEmulation`·`Input_TouchIndexAllocator`, Android 에뮬레이터에서 탭·스와이프·Back을 확인했다(AndroidPlatform 9절). Android 압력 지원 판정은 후속이다(그 문서 5절).

TI2(2026-11-24): Win64 창이 `WM_POINTERDOWN`·`UPDATE`·`UP`·`CAPTURECHANGED`의 터치·펜을 `TouchIndexAllocator`로 번호를 매겨 터치 이벤트로 넘기고 `DefWindowProc`에 넘기지 않는다. 마우스 포인터는 그대로 `WM_MOUSE*`다. 메시지·플래그·압력 변환은 `PlatformWindow/Private/Common/PointerTouchMapping`(모든 플랫폼에서 시험 — `PointerTouchMapping_*`)이다. 터치 화면 없는 PC에서 `InjectTouchInput`으로 Sandbox 창에 가상 탭을 넣어 `Pawn received touch 0`·`ended`가 오고 마우스 흉내 클릭이 함께 오지 않는 것을 사람 확인했다. 실제 터치 화면·펜은 장비가 생기면 확인한다.

TI3(2026-11-24): `input::TouchGestureRecognizer`(Input 모듈 — Gameplay 없이 시험)가 UE `FGestureRecognizer`와 같은 판정으로 Pinch(거리 제곱 비율)·Rotate(시작 각 대비)·Flick(0.25 s·100 px, 방향 각)을 만들고, 거리 임계에 `distanceScale`(TD14)을 곱한다. `PlayerController::SetGestureRecognizerEnabled`(기본 꺼짐)·`Gesture(TouchGesture)`가 입력 스냅숏 다음에 돈다(설정 연결은 아래). 시험은 `TouchGesture_*`, Android 에뮬레이터에서 빠른 스와이프가 Flick 0°(오른쪽)·90°(위)로 나오는 것을 확인했다. 두 손가락 Pinch·Rotate는 adb로 만들 수 없어 단위 시험으로만 확인했다.

설정 연결(2026-11-24): Input 모듈이 `input.use_mouse_for_touch`·`input.enable_gesture_recognizer`(둘 다 기본 false, 실행 중 변경 가능한 CVar — Rocks 이름 관례대로 snake_case)를 등록한다(`Input/InputSettings.h`). 호스트(Sandbox)가 프레임마다 `InputState::SetMouseTouchEmulation(UseMouseForTouchSetting())`을, `GameInstanceClient::OnEngineTick`이 각 PlayerController에 `ApplyGestureRecognizerSetting`을 넣는다. `SetGestureRecognizerEnabled`로 명시한 컨트롤러는 설정보다 우선하고 `UseGestureRecognizerSetting`으로 되돌린다. GameInstanceClient는 엔진 시작 때 `input.*`를 멱등 등록해, 시험처럼 직접 만든 설정 문맥에서도 읽을 수 있게 한다. 시험은 `GameplayInputSettings_GestureRecognizerFollowsTheSetting`이다.

TI7(2026-12-25 확인): 라우팅과 소비는 UiToolkit UW·UG2 단계에서 구현됐다(5.4절). 시험은 UiFramework `ButtonInteractionTests`·`TouchPanTests`·`DragDropTests`·`ListViewTests`와 UiWorld `GameViewportTests`·`WorldWidgetHardwareInputTests`다.

TI5a·TI5b(2026-12-27): 변환 코드 다섯과 시험 `AndroidInputMapping_*`·`AndroidPointerConverter_*`·`AndroidPadState_*`·`AndroidKeyConverter_*`·`AndroidTextComposer_*` 46개를 쓰고 `AndroidWindow`를 이 코드로 옮겼다. 시험은 작은 실행 파일로 먼저 돌려 통과했고, Android 파일은 NDK r29로 두 ABI의 문법을 확인했다. 함께 고친 것: `Clock.h`에 `NanosecondsPerMillisecond`가 생기면서 이름이 겹쳐 Android 창이 컴파일되지 않았다.

TI5c(2026-12-27, x86_64 에뮬레이터 API 35, Sandbox `--engine --window --no-render --log-input`):

- 확인한 것(게임 스레드에 온 이벤트 로그):
  - 터치: 탭, 끌기. `adb shell input`의 가상 장치에는 압력 범위가 없어 `hasForce = false`다.
  - 두 손가락과 압력(`uinput` 가상 터치 화면): 손가락 번호 0·1, 하나씩 떼기, 다시 댄 손가락의 번호, 압력(`hasForce = true`), Pinch·Rotate의 시작과 끝.
  - 마우스(`uinput`): 이동, 버튼 다섯, 두 번 누르기(1·2), 휠, 끌기. 버튼 상태가 없는 누름(`adb shell input mouse swipe`)은 휠이 된다.
  - 누른 채 홈으로 나가면 `CaptureLost`와 `FocusLost`가 오고, 돌아온 뒤 남은 이동은 누름을 만들지 않는다. 다음 누름은 정상이다.
  - 키보드(`uinput`): 문자, 숫자, 방향, F1, 숫자 패드, Shift, Ctrl(문자 없음). 독일어 자판에서 AltGr 문자(`€`, `@`), 결합 악센트(`é`, 합쳐지지 않으면 악센트와 문자), 왼쪽 Alt(문자 없음).
  - 패드(`uinput`): 버튼, 스틱, HAT 방향, 아날로그 트리거, 뽑으면 끊김.
- 이 확인에서 고친 것:
  - 언어 자판이 키의 자리를 바꾸던 것(TD49).
  - Android에 `RunMainThreadHost`·`RunOnMainThread`의 정의가 없어 앱이 뜨지 않던 것. APK 링크의 `-z defs`가 앞으로 이런 것을 링크 오류로 만든다.
  - 패키저가 원문 번역 파일의 `use` 필드를 거부해 APK를 만들지 못하던 것([현지화](Localization/06-Sources.ko.md) 6.6절).
- 렌더가 실패해 창에 그림이 한 번도 올라오지 않으면 OS가 터치와 마우스를 보내지 않는다(창의 터치 영역이 비어 있다). 쿠킹한 Android 셰이더가 없는 동안은 `--no-render`로 확인한다.
- NOT RUN: 실제 기기의 터치·압력·패드(기기 없음).

TI6c(2026-12-27 화면 확인): Sandbox를 `--hidden-window --hud --set=input.always_show_touch_controls=true`로 띄워 엔진 기본 에셋의 스틱 둘이 5.3절의 자리에 그려지는 것을 캡처로 확인했다. 터치 조작은 게임 UI가 있어야 붙으므로 Sandbox에는 `--hud`가 필요하다. 실제 기기에서의 확인은 Android에서 게임 UI를 그릴 수 있게 된 뒤에 한다(ShaderSystem SH6).

## 7. Rocks 이름 대응

| UE | Rocks |
|---|---|
| `ETouchIndex::Touch1–Touch10`·`EKeys::Touch1–10` | 손가락 번호 0–9(`MaxTouches`), `InputKey::FromTouch(0–9)`(저장 이름은 UE와 같은 `Touch1–Touch10`) |
| `ETouchIndex::CursorPointerIndex` | `MousePointerIndex` |
| `OnTouchStarted`·`OnTouchMoved`·`OnTouchEnded`·`OnTouchForceChanged` | `TouchBegan`·`TouchMoved`(압력 포함)·`TouchEnded` |
| `UE::FTouchState` | `InputState`의 손가락별 상태 |
| `FGestureRecognizer`·`EKeys::Gesture_*`·`bEnableGestureRecognizer` | `TouchGestureRecognizer`·`InputKey::FromGesture`(저장 이름 `Gesture_Pinch` 등)·`input.enable_gesture_recognizer` |
| `EKeys::Android_Back` | `input::Key::Back` |
| `UTouchInterface`·`FTouchInputControl`·`SVirtualJoystick` | `TouchControlsAsset`·`TouchControl`·`VirtualJoystickElement`(계산은 `VirtualJoystickState`) |
| `ActivateTouchInterface`·`SetVirtualJoystickVisibility` | `PlayerTouchControls::Activate`·`SetVisible` |
| `bUseMouseForTouch`·`bTouchFallbackToMouse` | `input.use_mouse_for_touch`·대응 없음(TD19) |
| `DefaultTouchInterface`·`bAlwaysShowTouchInterface` | `input.default_touch_controls`·`input.always_show_touch_controls` |
| `bEnableTouchEvents`·`bEnableTouchOverEvents`·`bEnableClickEvents`·`bEnableMouseOverEvents` | `enableTouchEvents`·`enableTouchOverEvents`·`enableClickEvents`·`enableMouseOverEvents` |
| `OnInputTouchBegin`·`OnClicked`, `OnInputTouchEnd`·`OnReleased` | `actorPointerPressed`·`componentPointerPressed`, `actorPointerReleased`·`componentPointerReleased` |
| `OnInputTouchEnter`·`OnBeginCursorOver`, `OnInputTouchLeave`·`OnEndCursorOver` | `actorPointerEntered`·`componentPointerEntered`, `actorPointerLeft`·`componentPointerLeft` |
| `ULocalPlayer::GetProjectionData`·`DeprojectScreenToWorld`·`GetHitResultAtScreenPosition` | `PlayerSceneView`·`DeprojectScreenPosition`·`HitResultAtScreenPosition` |

## 8. 결정

| ID | 결정 | 근거 |
|---|---|---|
| TD1 | 손가락 10개, 마우스 포인터 번호 1개는 따로 | UE `NUM_TOUCH_KEYS = 11`, `CursorPointerIndex`와 같다 |
| TD2 | OS 포인터 ID를 그대로 쓰지 않고 배정기로 0–9를 준다(Android 포함). 끝난 번호는 프레임 경계에서 돌려받는다 | Windows ID는 작은 수가 아니다. 규칙을 하나로 두고, 한 프레임 안 재사용으로 edge·시작 위치가 깨지는 것을 막는다. UE Android는 `pointerId`를 그대로 쓰지만 결과(0부터 작은 번호)는 같다 |
| TD3 | 압력 변화는 `TouchMoved`에 합친다. `OnTouchFirstMove`는 이벤트로 두지 않는다 | 첫 이동은 UI가 `TouchStartPosition`과 비교해 끌기 판정으로 얻는다. 이벤트 종류가 준다 |
| TD4 | 끝 이벤트에 `cancelled` 표지를 둔다 | UE는 CANCEL을 Ended로 합친다. Rocks도 Ended로 두되, 게임이 탭 완료와 취소를 가를 수 있게 표지를 남긴다(입력 상세 계획의 Cancelled 규칙과 맞춘다) |
| TD5 | Windows는 `WM_POINTER` | UE 기본과 같고, 터치가 마우스 메시지를 만들지 않는다 |
| TD6 | 펜은 `WM_POINTER`로 받아 터치로 보낸다. 기울기·지우개는 범위 밖 | UE 기본(`UsePointerMessagesForPen = true`)과 같다 |
| TD7 | Android 진입은 플랫폼 `NativeActivity`다(glue 없음 — Android 실행 기반 AD1·AD10) | UE `GameActivity`는 NativeActivity를 상속한 자체 Java 클래스와 `android_native_app_glue`다. AndroidX games-activity는 쓰지 않는다. 텍스트 입력(IME)은 PW3에서 Java 쪽을 더한다 |
| TD8 | 제스처 인식은 Pinch·Rotate·Flick만, 기본 꺼짐. Tap·Hold는 매핑 trigger | UE 인식기·기본값과 같다 |
| TD9 | 가상 조이스틱은 게임패드 소스를 만든다 | UE와 같다. 게임 코드가 패드와 터치를 따로 다루지 않는다 |
| TD10 | UI 미처리 터치는 마우스로 다시 보낸다(기본 켬) — TD19가 대체했다 | UE `bTouchFallbackToMouse` 기본 true |
| TD11 | 마우스로 터치 흉내는 기본 꺼짐. 켜면 손가락 0번을 쓰고 그 버튼의 마우스 이벤트는 만들지 않는다 | UE와 같다. 같은 입력을 두 번 처리하지 않는다 |
| TD12 | OS 제스처 이벤트(`OnTouchGesture` — 트랙패드 확대·회전·스크롤)는 이번 범위 밖 | 데스크톱 트랙패드 기능이고 Android 터치와 무관하다. 필요하면 PW5에 더한다 |
| TD13 | 압력은 OS 값을 넘기고 `hasForce`로 지원 여부를 표시한다 | UE는 1.0 고정이다. 값이 있는데 버릴 이유가 없고, 표지로 "가짜 값" 문제를 피한다. API 모양은 UE(`Force` 인자)와 같다 |
| TD14 | 제스처 거리 임계에 DPI 배율(PW2)을 곱한다 | UE는 픽셀 고정이라 고밀도 화면에서 판정이 달라진다. 배율 1.0일 때 UE와 같다 |
| TD15 | Android `ACTION_OUTSIDE`는 무시한다 | 시작이 없는 포인터다. UE는 Ended로 보내지만 Rocks require-release 규칙에서는 버려지므로 만들지 않는다 |
| TD16 | 큐 손실 때 모든 손가락을 취소 끝으로 하고 require-release | 입력 상세 계획 18.3절 규칙. 버려진 끝 이벤트로 손가락이 눌린 채 남는 것을 막는다 |
| TD17 | 끝난 제스처 키의 값은 0이다 | UE는 `RawValue`에 마지막 값이 남아 Pinch 액션이 손을 뗀 뒤에도 계속 작동한다. UE도 손가락 키에서는 같은 문제를 고쳤다(`bCorrectTouchBoolActionKeys`) |
| TD18 | 정확히 0도인 Flick의 키 값은 360이다 | 같은 방향이면서 0이 아니어서 축 액션이 작동한다. 수평 스와이프에서 실제로 나오는 값이다(TI3 에뮬레이터 확인) |
| TD19 | 마우스 fallback 설정을 두지 않는다 | Rocks Element는 처리기 하나가 마우스와 터치를 모두 받아 UE 기본값과 결과가 같다. 다시 보내면 같은 처리기가 두 번 불린다 |
| TD20 | 터치 조작의 패드 값은 별도 사건으로 게임에 직접 보내고 `InputState`가 실제 패드와 합친다 | Rocks 패드 사건은 상태 전체라, 가상 값을 같은 사건으로 보내면 실제 패드의 폴링이 매 프레임 덮어쓴다. UI를 거치지 않으므로 메뉴 focus를 빼앗지 않는다(UE는 매 프레임 focus를 viewport로 옮긴다) |
| TD21 | 불투명도 보간 비율은 1에서 자른다 | UE는 프레임이 0.33초를 넘으면 목표를 지나쳐 범위 밖 값이 된다 |
| TD22 | Pinch·Rotate는 0번·1번 대신 닿아 있는 두 손가락을 쓰고, 손가락이 바뀌어도 값을 잇는다 | UI가 0번을 가지면 게임에는 1번부터 온다. UE 방식은 닿지 않은 손가락의 옛 위치를 읽는다 |
| TD23 | Rotate는 프레임마다의 회전을 더한다 | UE 값은 0도를 지날 때 360만큼 튄다. 튀지 않는 구간의 값은 UE와 같다 |
| TD24 | Flick은 손가락 하나로 시작해 취소 없이 끝난 터치만이고, 위치 기록은 시작할 때 맞춘다 | 두 손가락 조작이나 전화가 와서 끊긴 터치는 의도한 스와이프가 아니다. UE의 남은 위치 기록은 짧은 탭을 Flick으로 만든다 |
| TD25 | Boolean 액션의 제스처 값은 진행 여부다 | UE처럼 값이 0인지로 보면 돌리지 않은 Rotate가 꺼졌다 켜진다. 손가락 키의 규칙(`bCorrectTouchBoolActionKeys`)과 같게 한다 |
| TD26 | 축 키를 가진 `treatAsButton` 컨트롤은 잡은 동안 `inputScale.x`를 보낸다 | UE는 엄지의 가로 위치를 보내서, 가운데를 누르면 트리거가 0이다. 버튼으로 쓰겠다는 뜻과 맞지 않는다 |
| TD27 | 한 프레임 안에 눌렀다 뗀 버튼도 한 프레임 눌림으로 보낸다 | UE는 프레임 끝의 상태만 보내서 짧은 탭이 사라진다. 손가락 키와 키보드는 한 프레임 탭을 잃지 않는다(3.3절) |
| TD28 | 마우스를 터치로 쓰는 설정이면 터치 조작이 왼쪽 단추를 손가락 하나로 받는다 | UE는 Slate 앞에서 마우스를 터치로 바꾸므로 PC에서 조이스틱을 끌어 볼 수 있다. Rocks의 흉내는 게임 쪽 `InputState`에 있어서(3.4절) 화면 UI에는 마우스로 온다. 터치와 마우스를 다르게 다루는 Element는 이것뿐이라 여기서만 맞춘다. viewport가 마우스를 capture한 동안에는 마우스가 UI로 오지 않으므로 쓸 수 없다 |
| TD29 | viewport의 마우스 capture는 손가락을 게임으로 바로 보내지 않는다 | UE의 capture는 포인터마다 따로라 마우스를 잡아도 터치는 위젯을 먼저 거친다. 앞의 Rocks는 `GameOnly` 모드에서 모든 포인터를 게임으로 보내서 화면의 버튼과 조이스틱이 눌리지 않았다 |
| TD30 | 가상 패드 값은 화면 동작(뒤로·확인)을 일으키지 않고, 메뉴가 막는 동안 게임에도 가지 않는다 | 메뉴 차단은 UE와 같다. UE에서는 가상 버튼이 화면 동작도 일으키지만, 메뉴에는 손가락으로 누르는 단추가 있고 가상 값과 실제 패드의 폴링이 섞이면 새 누름 판정이 흔들린다 |
| TD31 | 기본 터치 조작 에셋은 플랫폼을 가리지 않고 늘 쿠킹한다 | UE 쿠커도 `DefaultTouchInterface`를 어느 플랫폼에서나 넣는다(`CookOnTheFlyServer.cpp` `CollectFilesToCook`). PC에서도 `input.always_show_touch_controls`와 마우스 흉내로 띄울 수 있다. 크기는 그림 둘뿐이다 |
| TD32 | 터치 조작은 손가락 사건을 받는 첫 LocalPlayer에게만 띄운다 | UE는 플레이어마다 위젯을 만들지만 보내는 값은 늘 첫 플레이어(`SlateAppPrimaryPlatformUser`)의 것이다. 플레이어 영역이 모두 창 전체라, 그대로 두면 둘째 플레이어의 조이스틱이 위에 겹쳐 손가락을 가로챈다 |
| TD33 | 마우스와 터치를 한 이벤트로 보낸다 | UE는 같은 일을 이벤트 열여섯 개로 나누어, 두 입력을 다 받으려면 처리기를 두 벌 쓴다. Rocks UI는 이미 포인터 하나로 다룬다(TD19). 이벤트 필드 수가 반이 되어 Actor와 컴포넌트의 크기도 덜 는다. 가려야 하면 `source`를 본다 |
| TD34 | 누름과 놓음을 `Clicked`라고 부르지 않는다 | UE `OnClicked`는 누르는 순간에 오므로 UI의 클릭(누르고 놓음)과 뜻이 다르다 |
| TD35 | 시점은 호스트가 그린 값을 받는다. Gameplay가 카메라에서 다시 계산하지 않는다 | 화면비 고정·분할 화면·에디터 Tryout viewport가 자리를 바꾼다. 따로 계산하면 보이는 것과 다른 곳을 맞힌다 |
| TD36 | 판정을 할 수 없게 되면 나감을 보낸다 | UE는 설정을 끄면 들어옴만 받은 대상이 그대로 남는다. 짝이 맞지 않으면 게임이 강조 표시를 끄지 못한다 |
| TD37 | 취소된 터치도 놓음을 보내고 `cancelled`로 알린다 | UE는 구별하지 않는다. 누름과 놓음의 짝은 지키고, 게임이 취소를 무시할 수 있게 한다(TD4와 같다) |
| TD38 | Android 마우스 버튼은 버튼 상태의 차이로 만든다 | UE는 `ACTION_DOWN`·`ACTION_UP`만 본다. 두 번째 버튼은 `ACTION_BUTTON_PRESS`로 오므로, 왼쪽을 누른 채 오른쪽을 누르면 UE는 놓친다 |
| TD39 | 하드웨어 키보드의 문자는 OS의 `KeyCharacterMap`에 묻는다 | UE는 미국 자판의 고정 테이블 둘(Shift 있음·없음)을 쓴다. 다른 자판, Caps Lock, AltGr, 악센트가 틀린다 |
| TD40 | `BUTTON_L2`·`BUTTON_R2`는 트리거 축이 없는 장치에서만 쓴다 | UE는 임계 버튼이 따로 있어 늘 넣는다. Rocks의 트리거는 축 하나라, 축이 있는 패드에 버튼까지 넣으면 조금 당겨도 1로 튄다 |
| TD41 | 포인터가 아닌 소스의 모션은 처리하지 않는다 | UE는 조이스틱과 마우스가 아니면 모두 터치로 본다. 터치 패드의 자리는 패드 위의 자리라 화면에 찍으면 틀린다 |
| TD42 | 패드가 보낸 `BACK`은 패드의 Back 버튼 하나만 만든다 | UE는 `Gamepad_Special_Left`와 `Android_Back`을 함께 보내고, 설정으로 뒤의 것을 끈다. 누름 하나가 두 동작을 부르지 않게 한다 |
| TD43 | 취소의 자리는 손가락마다 자기 자리다 | 한 자리로 모으면 놓음의 대상 판정(5.5절)이 다른 손가락을 따라간다 |
| TD44 | `BUTTON_C`·`BUTTON_Z`·`BUTTON_MODE`와 장치별 배치 테이블은 두지 않는다 | Android가 알려진 패드의 배치를 `.kl` 파일로 이미 표준 키코드로 바꾼다. UE의 PS4·PS5 테이블은 옛 Android용이다. 필요한 장치가 나오면 더한다 |
| TD45 | Android 마우스의 두 번 누르기는 창이 센다 | OS가 횟수를 주지 않고 UE는 세지 않는다. 단어 선택과 목록 두 번 누르기가 이 값을 쓴다(Windows와 macOS는 OS가 준다) |
| TD46 | 버튼 상태 없이 시작한 마우스 누름은 휠이나 무시다 | Android 14부터 터치 패드의 두 손가락 스크롤은 마우스 소스의 가상 손가락으로 온다. 누름으로 보면 스크롤할 때마다 커서 아래를 누른다. UE는 버튼 상태가 없으면 버튼을 만들지 않지만 스크롤도 잃는다. `adb shell input mouse`의 끌기도 버튼 상태가 없어 스크롤이 된다 |
| TD47 | 마우스의 OS 취소는 `CaptureLost`다 | 뗌으로 보내면 누르던 단추가 눌린다. UE는 취소를 처리하지 않아 버튼이 눌린 채 남는다 |
| TD48 | 왼쪽 Alt와 누른 키는 문자를 넣지 않는다 | Android 기본 자판은 Alt+C가 `ç`다. 넣으면 단축키를 쓸 때마다 글자가 들어간다. Windows와 같다. 오른쪽 Alt(AltGr)는 넣는다 |
| TD49 | Android의 문자 자리 키는 스캔 코드로 정한다 | 키코드는 고른 언어 자판을 따라 바뀐다. 프랑스어 자판에서 WASD가 흩어지고, 다른 플랫폼에서 저장한 키 설정과 자리가 어긋난다. 에뮬레이터의 독일어 자판에서 확인했다. UE는 키코드만 써서 자리가 바뀐다 |

## 9. 남는 한계

- 한 프레임에 단추나 흉내 낸 손가락을 떼고 다시 눌렀다 또 떼면 누름과 놓음이 한 번씩만 간다. 뗐다 다시 누른 경우의 놓음은 다시 누른 자리로 판정한다(`InputState`는 손가락마다 프레임의 마지막 자리만 안다). 실제 손가락은 번호를 한 프레임에 다시 쓰지 않으므로 해당하지 않는다(3.2절).
- 펜 기울기·지우개·hover, iOS, 접근성 터치 탐색은 다루지 않는다.
- Android에서는 커서가 창을 나가도 `MouseLeave`를 보내지 않는다. `HOVER_EXIT`가 버튼을 누르기 바로 앞에도 와서 둘을 가를 수 없다. 터치 패드의 확대와 여러 손가락 쓸기도 버린다.
- Android 마우스의 상대 이동(커서 잠금)과 가로 휠은 없다. 상대 이동은 `View.requestPointerCapture`가 필요하고, 그 일은 창의 커서 잠금 API가 Android를 지원할 때 한다.
- 다중 창 터치 대상은 PW1·PW5가 정해질 때 확정한다. 그 전에는 창 하나다.
- 실제 장치 확인(Windows 터치 화면·펜, Android 기기)은 자동 시험이 아니다. 장비가 없으면 NOT RUN으로 남긴다.
