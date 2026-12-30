#pragma once

#include <Input/WindowRegionMap.h>

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/LogCategory.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringView.h>
#include <Core/Text/String.h>
#include <Core/Result.h>
#include <Input/InputEvent.h>
#include <Input/MotorValues.h>
#include <PlatformWindow/Accessibility/AccessibilityRequest.h>
#include <PlatformWindow/Accessibility/AccessibilitySnapshot.h>
#include <PlatformWindow/TextInputClient.h>
#include <PlatformWindow/WindowIconImage.h>

namespace rocks::platform {

// OS 파일 끌기 단계다(Docs/Design/UiToolkit 36.5·36.9절). 창 진입(Enter)부터 끝 신호(Leave 또는
// Drop — 세션마다 하나)까지 같은 창 스레드에서 전달된다.
enum class OsFileDragPhase : uint8 {
    Enter,
    Over,
    Leave,
    Drop
};

// 창 테두리를 누가 그리는지다(UE FGenericWindowDefinition::HasOSWindowBorder). System은 OS 제목
// 막대·버튼(게임 기본), Custom은 테두리 없이 UI가 제목 막대와 최소화·최대화·닫기를 그린다(에디터 —
// Docs/Design/UiToolkit 9.1절 UW7b). Custom에서도 OS 동작(시스템 메뉴 Alt+Space, Alt+F4, 화면
// 가장자리 붙이기, Win11 최대화 버튼 스냅 레이아웃, 그림자, 크기 조절 가장자리)은 살아 있다.
enum class WindowFrame : uint8 {
    System,
    Custom
};

// 작업 표시줄 주의 끌기 요청이다(UE EWindowDrawAttentionRequestType — GenericWindow.h 61행).
// UntilActivated는 창이 앞으로 올 때까지 작업 표시줄 단추를 깜박이고, Stop은 멈춘다.
enum class WindowAttention : uint8 {
    UntilActivated,
    Stop
};

// 직접 그린 창의 크기 조절 가장자리 두께(논리 단위 — 창 DPI 배율을 곱한다)다(UE SWindow
// UserResizeBorder 5, SWindow.h 274행). 최대화 중에는 없다. 모서리는 가장자리 안에 들어온 축에서
// 다른 축을 두께 + CustomFrameCornerExtension까지 넓혀 잡는다(UE SWindow::GetCurrentWindowZone —
// SWindow.cpp 1949–1975행).
inline constexpr int32 CustomFrameResizeBorder = 5;
inline constexpr int32 CustomFrameCornerExtension = 5;

// 창 안 한 점의 OS 판정 영역이다(UE EWindowZone — GenericApplicationMessageHandler.h 81행). 직접
// 그린 창에서 창 계층이 OS에 돌려주는 판정과 같다.
enum class WindowZone : uint8 {
    Client,
    Caption,
    TopLeftBorder,
    TopBorder,
    TopRightBorder,
    LeftBorder,
    RightBorder,
    BottomLeftBorder,
    BottomBorder,
    BottomRightBorder,
    MinimizeButton,
    MaximizeButton,
    CloseButton,
    SystemMenu
};

class Window;

// 창 생성 설정이다.
struct WindowDesc {
    // UTF-8 제목이다. 창이 복사한다(UTF-16 255단위를 넘으면 글자 경계에서 자른다). 잘못된 UTF-8은
    // InvalidArgument다.
    StringView title = "Rocks";
    // client 영역 크기다(Windows에서는 96 DPI 기준 논리 픽셀). 0이면 InvalidArgument다.
    uint32 width = 1280;
    uint32 height = 720;
    // 사용자가 줄일 수 있는 가장 작은 client 크기다(width·height와 같은 단위 — UE SWindow
    // MinWidth·MinHeight). 0이면 OS 기본이다. width·height보다 크면 InvalidArgument다.
    // Windows·macOS만 쓴다.
    uint32 minimumWidth = 0;
    uint32 minimumHeight = 0;
    bool resizable = true;
    bool visible = true;
    bool useDesktopPosition = false;
    IntVec2 desktopPosition{};
    bool positionClientOrigin = false;
    // 저장해 둔 자리에 여는 창이 켠다(UE SWindow SaneWindowPlacement). desktopPosition이 모든
    // 모니터를 감싼 사각형 밖이면 그 자리를 버리고 centerOnOwner·centerInWorkArea로 놓는다. 그
    // 사각형보다 큰 창은 그 축을 줄인다. macOS는 어느 화면과도 겹치지 않을 때 버린다.
    // Windows·macOS만 본다.
    bool requireOnScreen = false;
    // Custom은 Windows만 지원한다(다른 플랫폼은 Unsupported). Custom 창의 width·height는 창 전체
    // 크기다(OS 테두리가 없어 client와 같다).
    WindowFrame frame = WindowFrame::System;
    // OS 창 아이콘 그림들(크기가 다른 것 여럿 — Docs/Design/UiToolkit 19.6절)이다. 비우면 OS 기본
    // 아이콘이다. 잘못된 그림(WindowIconImage::IsValid가 거짓)이 있으면 InvalidArgument다. 창이
    // 크기에 맞는 것을 골라 복사하므로 생성 동안만 살아 있으면 된다. Android는 창 아이콘이 없어
    // 쓰지 않는다.
    Span<const WindowIconImage> icons{};
    // Windows에서 OS가 고른 모니터의 작업 영역 가운데에 창 전체를 놓는다. 작업 영역보다 크면
    // 해당 축만 줄인다. useDesktopPosition으로 좌표를 지정하면 그 좌표를 우선한다.
    bool centerInWorkArea = false;
    // OS owner 창이다(Docs/Design/UiToolkit 41.3절 — 모달 창). Windows에서는 owner 위에 늘 있고
    // owner와 함께 최소화되며 작업 표시줄 단추가 없다(CreateWindowEx hWndParent). owner는 이 창보다
    // 오래 산다. macOS에서는 보일 때 owner의 자식 창이 된다(owner 위에 있고 함께 옮겨지고
    // 최소화된다). 다른 플랫폼은 무시한다(창이 따로 뜬다).
    const Window* owner = nullptr;
    // OS 최소화·최대화 단추다(모달 창은 끈다 — 41.3절, UE SupportsMinimize·SupportsMaximize).
    bool minimizable = true;
    bool maximizable = true;
    // owner 창 가운데에 창 전체를 놓는다(owner가 있을 때 — owner 모니터 DPI 크기로 만들고, 작업
    // 영역으로 줄여 그 안으로 밀어 넣는다. owner가 최소화돼 있으면 그 모니터 가운데).
    // useDesktopPosition이 우선한다.
    bool centerOnOwner = false;
    // 처음 보일 때 최대화한다(UE FWindow InitiallyMaximized — Docs/Design/RocksStrata 43.4.1절
    // 2, 홈 창). Windows는 생성 때 visible이면 그때, 숨긴 채 만들었으면 첫 ShowAndActivate에서
    // 최대화해 보인다. macOS는 만들 때 최대화한다. 복원 크기는 width·height다.
    // resizable·maximizable이 모두 참일 때만이고, 다른 플랫폼은 무시한다.
    bool initiallyMaximized = false;
};

// desc의 크기 규칙이다: client 크기가 0이 아니고 가장 작은 크기가 그보다 크지 않다.
// Window::Create가 어기면 InvalidArgument다.
constexpr bool AreWindowSizesValid(const WindowDesc& desc) noexcept {
    return desc.width != 0 && desc.height != 0 && desc.minimumWidth <= desc.width &&
           desc.minimumHeight <= desc.height;
}

// 창을 있던 자리에 다시 여는 데 쓰는 값이다(Window::RestoredPlacement).
struct WindowPlacement {
    // 복원 상태의 client 왼쪽 위다(바탕화면 물리 픽셀 — positionClientOrigin과 함께
    // WindowDesc::desktopPosition에 준다).
    IntVec2 desktopPosition{};
    // 복원 상태의 client 크기다(96 DPI 논리 크기 — WindowDesc::width·height).
    Vec2 size{};
    bool maximized = false;
};

// 창 계층의 로그 카테고리다(Docs/Design/LoggingSystem.ko.md 13절). 창 생성 실패는 창을 여는
// 호출자가 WindowCreateReport로 이 카테고리에 남긴다.
inline constexpr LogCategory LogPlatformWindow{"Platform.Window"};

// 창 생성 실패의 원인 기록이다(DeviceCreateReport와 같은 모양). 호출자 스택에 두고 Create에 넘긴다.
// 힙을 쓰지 않으며 call은 실패한 OS 호출 이름(영어)이고 넘치면 자른다(truncated).
//
// 사용 예:
//   platform::WindowCreateReport report;
//   auto window = platform::Window::Create(allocator, desc, &report);
//   if (!window) {
//       Log::Error(LogPlatformWindow, "Window creation failed at {Call}: {OsError}", report.call,
//                  report.osError);
//   }
struct WindowCreateReport {
    // Create가 돌려준 오류와 같다(성공이면 None).
    ErrorCode code = ErrorCode::None;
    // 원본 OS 오류다(Windows GetLastError). 없으면 0이다.
    int64 osError = 0;
    // 실패한 OS 호출 이름이다(예: "CreateWindowExW").
    char call[48]{};
    bool truncated = false;
};

// 그래픽 backend가 swapchain·context를 만들 때 쓰는 OS 핸들이다. Windows: window = HWND,
// instance = HINSTANCE. 창보다 오래 보관하지 않는다.
struct NativeWindowHandle {
    void* window = nullptr;
    void* instance = nullptr;
};

// 창 모드다(UE EWindowMode — GenericWindow.h 14–27행, Docs/Design/UiToolkit 19.2절).
// 최대화·복원은 창 모드가 아니라 OS 창 상태다(IsMaximized·ToggleMaximize).
enum class WindowMode : uint8 {
    Windowed,
    // 테두리 없이 모니터를 지금 해상도로 덮는 창이다.
    WindowedFullscreen,
    // 모니터의 해상도를 SetFullscreenSize로 정한 크기로 바꾸고 덮는 창이다.
    Fullscreen
};

// OS 창 하나다. 메시지 펌프가 창 이벤트(닫기·크기·포커스)를 상태로 기록하고, 키보드·마우스 입력은
// input::InputEvent로 바꿔 창마다 대기 큐에 넣는다. 호스트는 TakeEvents로 가져간다.
//
// 사용 예(창 하나):
//   auto window = platform::Window::Create(allocator, {.title = "Sandbox"});
//   if (!window) { ... }                          // Unsupported(창 backend 없는 플랫폼)·OS 오류
//   input::InputQueue queue(allocator);
//   queue.TryInitialize(256);
//   while (!window.Value()->IsCloseRequested()) {
//       window.Value()->PumpEvents(queue);        // PumpMessages + TakeEvents
//       uint32 width = 0, height = 0;
//       if (window.Value()->ConsumeResize(width, height)) { swapChain.Resize(width, height); }
//       inputState.BeginFrame(queue.Events());
//       queue.Clear();
//   }
//
// 사용 예(창 여럿 — 입력 구동 호스트):
//   platform::PumpMessages();                     // 스레드의 OS 메시지를 창마다 나눈다
//   for (auto& host : windows) { host.window->TakeEvents(host.queue); ... }
//   if (!painted) { platform::WaitForMessages(timeoutMs); }   // 남은 이벤트가 있으면 바로 돈다
//
// 계약(Docs/Design/UiToolkit 19.2절 스레드 계약):
// - 창 객체를 소유한 게임 lane(창을 만든 스레드)에서만 부른다. Windows의 메시지 큐는 스레드에
//   묶인다. Release 밖 구성에서 단언한다. 예외는 live resize 콜백(같은 스레드, OS modal 루프 안
//   동기 호출)뿐이고, 그 콜백·렌더 lane 대기 펌프 안에서는 PumpMessages·WaitForMessages를 부르지
//   않는다.
// - 닫기 버튼은 창을 파괴하지 않고 IsCloseRequested만 세운다. 실제 파괴는 Window 소멸이다.
// - 포커스를 잃으면 FocusLost 이벤트를 넣는다(InputState가 눌린 키를 모두 놓는다).
// - 키는 스캔코드(물리 위치) 기준 input::Key이고, 입력 문자는 Text 이벤트(UTF-32)로 따로 온다.
class ROCKS_PLATFORMWINDOW_API Window {
public:
    // OS 파일 드롭 처리기다(Docs/Design/UiToolkit 36.5절 — 끄는 동안의 판정 없이 놓은 결과만).
    // 창 스레드가 OS 메시지를 펌프하는 동안 클라이언트 픽셀 점과 UTF-8 경로(콜백 동안만 유효)로
    // 부른다. OS 끌기 처리기(SetOsFileDragHandler)가 걸려 있으면 그쪽이 드롭을 받고 이 처리기는
    // 부르지 않는다(같은 드롭을 두 번 처리하지 않는다). 비우면 끈다. 창 backend가 없는 플랫폼은
    // Unsupported다. 잡은 대상은 창보다 오래 살거나 창보다 먼저 처리기를 비워야 한다.
    //
    // 사용 예:
    //   (void)window.SetOsFileDropHandler(Window::OsFileDropHandler::CreateLambda(
    //       [&](IntVec2 point, Span<const String> paths) noexcept { Import(point, paths); }));
    using OsFileDropHandler = Delegate<void(IntVec2, Span<const String>)>;
    virtual Result<void> SetOsFileDropHandler(OsFileDropHandler&& handler) noexcept;
    // OS 파일 끌기 처리기다(36.9절 — Windows OLE 대상). 단계(Enter·Over·Leave·Drop), 클라이언트
    // 픽셀 점, 경로(Drop, 그리고 플랫폼이 읽으면 Enter — Win64는 Enter에서 이름을 읽는다, 36.10절
    // 개정 4. 콜백 동안 유효)로 부른다. Enter·Over의 반환값이 OS 드롭 허용
    // 커서를, Drop의 반환값이 처리 성공 여부를 정한다. 세션은 원본이 파일 목록이고 복사를 허용할
    // 때만 시작되고 효과는 복사만이다. 끝 신호는 세션마다 한 번이다. 처리기 안에서 처리기를
    // 바꾸거나 비워도 된다(콜백 뒤 적용, 대상 해제는 다음 TakeEvents). 처리기 안에서 창을 부수면
    // Fatal이다. 오류: 창 backend가 없거나 OS 끌기를 지원하지 않으면 Unsupported(드롭 처리기만
    // 쓴다), OLE 초기화·대상 등록 실패는 DependencyFailed(원인 Warning — 드롭 처리기는 그대로
    // 동작).
    //
    // 사용 예:
    //   (void)window.SetOsFileDragHandler(Window::OsFileDragHandler::CreateLambda(
    //       [&](OsFileDragPhase phase, IntVec2 point, Span<const String> paths) noexcept {
    //           return phase == OsFileDragPhase::Drop ? Import(point, paths) : CanImport(point);
    //       }));
    using OsFileDragHandler = Delegate<bool(OsFileDragPhase, IntVec2, Span<const String>)>;
    virtual Result<void> SetOsFileDragHandler(OsFileDragHandler&& handler) noexcept;

    // 창을 만든다. 크기 0·잘못된 UTF-8 제목은 InvalidArgument(창을 만들기 전에 거른다), 창
    // backend가 없는 플랫폼은 Unsupported, OS 실패는 DependencyFailed다. report가 null이 아니면
    // 결과를 채운다(OS 실패면 실패한 호출과 GetLastError). 실패 로그는 호출자가 남긴다.
    static Result<UniquePtr<Window>> Create(Allocator& allocator, const WindowDesc& desc,
                                            WindowCreateReport* report = nullptr) noexcept;
    // 이 플랫폼 backend가 frame 방식의 창을 만들 수 있는지다(직접 그린 테두리는 데스크톱
    // Windows만). 지원하지 않는 방식으로 Create하면 Unsupported다. 호출자는 이것으로 System
    // 테두리로 물러날지 미리 정한다.
    static bool SupportsFrame(WindowFrame frame) noexcept;

    virtual ~Window() = default;

    // 이 창의 대기 큐에 쌓인 입력 이벤트를 queue로 옮긴다(OS를 부르지 않는다 — PumpMessages가
    // 채운다). 큐가 가득 차면 버리고 버린 수를 DroppedCount로 넘긴다. 터치 프레임 경계도 여기다.
    // 호스트는 매 루프 모든 창을 TakeEvents한다(남은 대기 이벤트가 있으면 WaitForMessages가 바로
    // 돌아온다).
    virtual void TakeEvents(input::InputQueue& queue) noexcept = 0;

    // 창 하나짜리 호스트의 편의 함수다: PumpMessages 뒤 TakeEvents.
    void PumpEvents(input::InputQueue& queue) noexcept;

    virtual bool IsCloseRequested() const noexcept = 0;
    virtual void ClearCloseRequest() noexcept = 0;

    // 현재 client 영역 크기다. 최소화 중이면 0일 수 있다.
    virtual uint32 Width() const noexcept = 0;
    virtual uint32 Height() const noexcept = 0;

    // 마지막 호출 이후 크기가 바뀌었으면 새 크기를 쓰고 true를 반환한다.
    virtual bool ConsumeResize(uint32& width, uint32& height) noexcept = 0;

    // 노출·복원 등으로 표시 내용만 다시 제출할 필요가 있는지 소비한다.
    virtual bool ConsumeRepaint() noexcept;
    // UI가 그리기마다 만든 영역 지도를 게시한다(Docs/Design/UiToolkit 19.2절). OS 영역 질의(Windows
    // WM_NCHITTEST)는 UI 트리 대신 이 지도만 읽는다 — OS 콜백이 UI 코드로 재진입하지 않고, 다른
    // 스레드의 질의(Mac 메인 스레드, 다른 프로세스)도 안전하다. backend가 복사해 잠금 아래 둔다.
    // 판정 순서는 Popup 항목 → 크기 조절 가장자리(popupOpen이면 끔) → 나머지 항목 → Client다. 게시
    // 전에는 빈 지도(전부 Client)다. 창 backend가 없는 플랫폼은 아무것도 하지 않는다.
    virtual void PublishRegionMap(const input::WindowRegionMap& map) noexcept;
    // 창 테두리를 끄는 동안(Windows 크기·이동 modal 루프 — 그동안 호스트 프레임 루프가 멈춘다)
    // 크기가 바뀌면 PumpMessages 안에서 동기로 부른다(UE FSlateApplication::OnSizeChanged가 그
    // 자리에서 그리는 것과 같다, Docs/Design/UiToolkit 9.1절 UW7a). 호스트는 ConsumeResize로 새
    // 크기를 받아 스왑 체인을 바꾸고 한 프레임을 그린다. 콜백 안에서 PumpMessages를 다시 부르지
    // 않는다. 창은 콜백을 겹쳐 부르지 않는다. 최소화와 modal 루프 밖의 크기 변경은 부르지
    // 않는다(다음 프레임에 처리). 크기 조절 중에도 프레임 루프가 도는 플랫폼은 부르지 않는다.
    // 호스트를 파괴하기 전에 빈 콜백으로 해제한다.
    //
    // 사용 예:
    //   window->SetLiveResizeHandler(Delegate<void()>::CreateLambda([&]() noexcept {
    //       (void)RenderFrame(*window);   // 펌프 없이 크기 반영·배치·그리기·present
    //   }));
    using LiveResizeHandler = Delegate<void()>;
    virtual void SetLiveResizeHandler(LiveResizeHandler&& handler) noexcept;
    virtual void SetMouseCursor(input::MouseCursor cursor) noexcept;
    // 표준 OS 커서가 없는 모양(MouseCursor::EyeDropper 등)의 그림을 이 창에 등록한다(Docs/Design/
    // UiToolkit 25.2절). images는 크기가 다른 straight alpha RGBA 그림들이고(복사한다), 창 DPI의
    // 커서 크기에 맞는 것을 고른다. hotspotFraction은 그림 안 0..1 위치다(왼쪽 위 0). 잘못된
    // 그림·빈 목록·범위 밖 hotspot은 InvalidArgument, 커서를 만들지 못하면 DependencyFailed, 그림
    // 커서가 없는 플랫폼(Android·Mac)은 Unsupported다. 다시 부르면 바꾼다.
    //
    // 사용 예:
    //   (void)window.SetCursorImages(input::MouseCursor::EyeDropper, images, {0.1f, 0.9f});
    virtual Result<void> SetCursorImages(input::MouseCursor cursor,
                                         Span<const WindowIconImage> images,
                                         Vec2 hotspotFraction) noexcept;
    // 이 창 client 영역 위의 커서를 보이거나 숨긴다(UE SetShowMouseCursor — Docs/Design/UiToolkit
    // 21.3절). 창마다의 값이라 다른 창·OS 전체의 커서 계수를 바꾸지 않는다. 지원하지 않으면
    // Unsupported다.
    virtual Result<void> SetCursorVisible(bool visible) noexcept;
    // 커서를 이 창 client 영역 안에 가둔다(UE LockMouseToWidget). 창이 초점을 잃거나 최소화되면
    // 풀고, 초점을 다시 얻거나 옮기거나 크기가 바뀌면 다시 가둔다. 지원하지 않으면 Unsupported다.
    virtual Result<void> SetMouseLocked(bool locked) noexcept;
    // SetMouseLocked가 가둘 client 사각형(픽셀, 반열린 [min, max))을 정한다(Docs/Design/UiToolkit
    // 51.5절 "창 안 viewport" — UE LockMouseToWidget의 Widget 사각형). 빈 사각형이면 client 전체다
    // (기본). client 밖 부분은 client로 자른다. 잠금이 켜져 있으면 바로 다시 가둔다(Mac은 다음
    // 포인터 이동부터). client와 겹치지 않으면 가두지 않고, 겹침이 없어질 때 Warning을 한 번
    // 남긴다. 오류: min > max인 사각형은 InvalidArgument, 지원하지 않으면 Unsupported다.
    //
    // 사용 예(창 안 게임 viewport — Strata Tryout):
    //   const IntRect panel({panelX, panelY}, {panelX + width, panelY + height});
    //   (void)window.SetMouseLockArea(panel);
    //   (void)window.SetMouseLocked(true);
    //   ...
    //   (void)window.SetMouseLockArea({});   // 다시 client 전체
    virtual Result<void> SetMouseLockArea(const IntRect& clientArea) noexcept;
    // 끄는 동안 커서를 숨기고 client (x, y)에 붙여 둔다(Docs/Design/UiToolkit 23.5절 — UE
    // FReply::UseHighPrecisionMouseMovement). 그 뒤 마우스 이동은 MouseMove(relative, 위치는 잠금
    // 자리, deltaX·deltaY는 이동량)로 오고, 창이 메시지를 바꾸는 자리에서 커서를 잠금 자리로
    // 되돌린다 — 화면 끝에 닿지 않는다. 첫 기준은 창이 마지막으로 바꾼 마우스 위치라 잠금 요청 전의
    // 움직임을 잃지 않는다. 잠금 중 버튼 위치도 잠금 자리다. 초점을 잃으면 스스로 푼다. 숨김은
    // SetCursorVisible 값과 따로다. 이미 잠갔으면 잠금 자리만 바꾼다. 지원하지 않으면
    // Unsupported다.
    //
    // 사용 예(UI 커서 서비스):
    //   (void)window.LockPointer(press.x, press.y);     // 끌기 시작
    //   window.UnlockPointer();                          // 놓음
    //   (void)window.SetCursorPosition(press.x, press.y);
    virtual Result<void> LockPointer(float x, float y) noexcept;
    // 잠금을 풀고 커서 보임을 SetCursorVisible 값으로 되돌린다. 잠그지 않았으면 아무것도 하지
    // 않는다.
    virtual void UnlockPointer() noexcept;
    // 커서를 client (x, y)로 옮긴다(UE ICursor::SetPosition). 창에 초점이 없으면 옮기지 않고
    // 성공이다(다른 창을 쓰는 사람의 커서를 뺏지 않는다). 지원하지 않으면 Unsupported다.
    virtual Result<void> SetCursorPosition(float x, float y) noexcept;

    // 이 창의 DPI 배율(유효 DPI / 96)이다(Docs/Design/UiToolkit 19.2절 DPI). 프로세스가 DPI를
    // 인식하지 않으면(EnableHighDpiAwareness를 부르지 않음) 늘 1이고 OS가 늘려 그린다. 창은
    // WindowDesc 논리 크기 × 배율로 만들어지고, 모니터를 옮기면(WM_DPICHANGED) 배율을 먼저 바꾼 뒤
    // OS가 제안한 사각형으로 옮긴다. 호스트는 그릴 때마다 이것을 읽어 창 루트 변환에 넣는다(크기
    // 조절 중 그리기 포함).
    virtual float DpiScale() const noexcept;
    // 마지막 호출 이후 DPI 배율이 바뀌었으면 새 배율을 쓰고 true다(글꼴 cache 비우기 같은 부수
    // 처리용 — 배치는 DpiScale을 매번 읽는다).
    virtual bool ConsumeDpiChange(float& scale) noexcept;

    // 텍스트 입력 문맥이다(Docs/Design/UiToolkit 19.2절). 창마다 활성 문맥은 하나이고, 모두 창 소유
    // 스레드(게임 lane)에서 부른다. client는 Deactivate 전까지 살아 있어야 한다.
    //
    // ActivateTextInput은 활성 문맥을 바꾼다(앞 문맥은 Deactivate한다). 문맥이 IME를 허용하지
    // 않으면 IME를 끈다(확정 문자는 Text 이벤트로 온다).
    //
    // DeactivateTextInput은 OS 조합을 완료시키고 그 확정까지 처리한 뒤 끈다. client가 활성이
    // 아니면 무시한다.
    //
    // CancelTextComposition은 앱이 조합 중에 글자를 바꿨다는 알림이다. 문맥은 미리보기를 이미
    // 버렸고, 창은 OS 조합을 취소하고 남은 기록을 버린다.
    //
    // NotifyTextInputLayoutChanged는 글자 위치가 바뀌었다는 알림이다(후보 창을 옮긴다).
    //
    // ProcessTextInput은 입력 큐의 TextInputMethod 표지 자리에서 부른다. 그 번호 이하의 기록을
    // 순서대로 문맥에 적용한다.
    // 기본 구현은 아무것도 하지 않는다(IME 없는 backend — 확정 문자는 Text 이벤트로 온다).
    //
    // 사용 예(창 호스트의 서비스 어댑터):
    //   window.ActivateTextInput(client);                     // 편집 요소가 초점을 받음
    //   if (event.type == InputEventType::TextInputMethod) {   // UI 입력 adapter
    //       window.ProcessTextInput(event.textInputRecord);
    //   }
    //   window.DeactivateTextInput(client);                   // 초점을 잃음·소멸
    virtual void ActivateTextInput(TextInputClient& client) noexcept;
    virtual void DeactivateTextInput(TextInputClient& client) noexcept;
    virtual void CancelTextComposition(TextInputClient& client) noexcept;
    virtual void NotifyTextInputLayoutChanged(TextInputClient& client) noexcept;
    virtual void ProcessTextInput(uint32 record) noexcept;

    // 화면 판독기와 UI 자동화 도구에 창의 내용을 내준다(Docs/Design/UiToolkit 53.14절). 모두 창
    // 소유 스레드에서 부른다. 기본 구현은 켜지지 않는다(접근성 backend가 없는 플랫폼).
    //
    // SetAccessibilityEnabled는 도구의 질문에 답할지다. 처음은 꺼짐이고, 창에 UI를 붙인 쪽이 켠다.
    // 끄면 연결된 도구에는 요소가 사라진 것으로 보인다.
    //
    // IsAccessibilityActive는 도구가 이 창에 물은 적이 있어 스냅샷이 필요한지다. 거짓이면 스냅샷을
    // 만들지 않는다. 매 프레임 불러도 싸다.
    //
    // PublishAccessibility는 창의 새 내용이다. 앞 스냅샷과 비교해 바뀐 것을 도구에 알린다. 도구가
    // 모두 떠났으면 받은 것을 버리고 꺼진다(IsAccessibilityActive가 거짓이 된다). 켜져 있지 않거나
    // 빈 스냅샷이면 버린다.
    //
    // TakeAccessibilityRequests는 도구가 부탁한 동작을 부탁한 순서로 requests 뒤에 붙이고 창의
    // 큐에서 뺀다. 부탁이 오면 WaitForMessages가 깨어난다. 메모리가 모자라면 OutOfMemory이고,
    // 붙이지 못한 부탁은 큐에 남는다.
    //
    // AnnounceAccessibility는 화면 요소가 아닌 문구(알림 등)를 판독기가 읽게 한다. 듣는 도구가
    // 없으면 아무 일도 하지 않는다.
    //
    // 사용 예(창 호스트가 프레임마다):
    //   (void)window.TakeAccessibilityRequests(requests);   // 프레임 시작에 실행
    //   if (window.IsAccessibilityActive() && changed) {
    //       window.PublishAccessibility(BuildSnapshot());
    //   }
    virtual void SetAccessibilityEnabled(bool enabled) noexcept;
    virtual bool IsAccessibilityActive() const noexcept;
    virtual void PublishAccessibility(UniquePtr<AccessibilitySnapshot> snapshot) noexcept;
    virtual Result<void> TakeAccessibilityRequests(Array<AccessibilityRequest>& requests) noexcept;
    virtual void AnnounceAccessibility(StringView text) noexcept;

    virtual bool HasFocus() const noexcept = 0;

    // 최소화되어 그릴 영역이 없는지다. 렌더러는 이때 present를 건너뛴다.
    virtual bool IsMinimized() const noexcept = 0;

    virtual NativeWindowHandle NativeHandle() const noexcept = 0;

    // 부동 창의 드롭 위치를 정할 때 사용하는 화면 좌표 변환과 최상위 창 판정이다.
    virtual Result<IntVec2> ClientToDesktop(IntVec2 point) const noexcept;
    virtual Result<IntVec2> DesktopToClient(IntVec2 point) const noexcept;
    virtual bool IsAtDesktopPoint(IntVec2 point) const noexcept;
    // client 지점이 놓인(가장 가까운) 모니터에서 팝업이 쓸 수 있는 영역을 client 좌표로 돌려준다:
    // 작업 영역(작업 표시줄 제외), 이 창이 전체 화면이면 모니터 전체(UE GetWorkArea — 팝업 위치
    // 계산, Docs/Design/UiToolkit 9.1절 UW7d). 창 backend가 없으면 Unsupported, OS 실패는
    // DependencyFailed다.
    virtual Result<IntRect> WorkAreaAt(IntVec2 clientPoint) const noexcept;

    // 창 동작이다(직접 그린 창 버튼이 부른다). Minimize는 작업 표시줄로 내리고, ToggleMaximize는
    // 최대화와 복원을 바꾸며, RequestClose는 OS 닫기 요청(WM_CLOSE)을 보내 IsCloseRequested 경로를
    // 그대로 탄다. 창 backend가 없는 플랫폼은 아무것도 하지 않는다.
    virtual void Minimize() noexcept;
    virtual void ToggleMaximize() noexcept;
    virtual void RequestClose() noexcept;
    virtual bool IsMaximized() const noexcept;
    // 복원했을 때의 자리와 크기다. 최대화·최소화·전체 화면이어도 그 전 자리를 준다(UE
    // FGenericWindow::GetRestoredDimensions). 자리를 모르는 플랫폼은 Unsupported, OS 실패는
    // DependencyFailed다.
    //
    // 사용 예(닫은 창을 나중에 그 자리에 연다):
    //   if (auto placed = window.RestoredPlacement(); placed) {
    //       desc.useDesktopPosition = desc.positionClientOrigin = desc.requireOnScreen = true;
    //       desc.desktopPosition = placed.Value().desktopPosition;
    //       desc.initiallyMaximized = placed.Value().maximized;
    //   }
    virtual Result<WindowPlacement> RestoredPlacement() const noexcept;
    // 화면에 보인 창인지다. 숨긴 채 만든 창(WindowDesc::visible)은 ShowAndActivate 전까지 거짓이다.
    // 최소화한 창은 참이다. 구분하지 않는 플랫폼은 언제나 참이다.
    virtual bool IsShown() const noexcept;
    // 창 모드를 바꾼다(UE SWindow::SetWindowMode). 메뉴 "Enable Fullscreen"(Shift+F11 — UE
    // MainFrame ToggleFullscreen)과 전체 화면 제목 줄 두 번 누르기가 부른다. backend는 스스로
    // 모드를 바꾸지 않는다. 같은 모드면 아무것도 하지 않는다. 지원하지 않는 모드는 Unsupported다(창
    // backend가 없는 플랫폼은 Windowed 외 전부).
    virtual Result<void> SetWindowMode(WindowMode mode) noexcept;
    // 창이 놓인 모니터를 뜻하는 번호다.
    static constexpr uint32 CurrentMonitor = NumericLimits<uint32>::Max();
    // 실제 창 모드다(UE GetWindowMode).
    virtual WindowMode GetWindowMode() const noexcept;
    // Fullscreen 모드의 해상도(픽셀)를 정한다. (0, 0)은 모니터의 지금 해상도다. 이미 Fullscreen이면
    // 바로 바꾸고, 아니면 다음 SetWindowMode(Fullscreen)이 쓴다. 다른 앱으로 옮기면 모니터를 원래
    // 해상도로 되돌리고 창을 내리며, 돌아오면 다시 바꾼다. 모니터에 없는 해상도와 창 backend가 없는
    // 플랫폼은 Unsupported, OS가 거절하면 DependencyFailed이고 그때는 아무것도 바뀌지 않는다.
    //
    // 예: if (window.SetFullscreenSize({1920, 1080})) {
    //         (void)window.SetWindowMode(WindowMode::Fullscreen);
    //     }
    virtual Result<void> SetFullscreenSize(IntVec2 size) noexcept;
    // monitor가 이 해상도를 갖는지다. 정하지 않으면 창이 놓인 모니터다. 이 함수와 MonitorCount,
    // MonitorIndex는 OS에 물은 답을 모니터 구성이 바뀔 때까지 기억하므로 프레임마다 불러도 된다.
    // 창을 만든 스레드에서 부른다.
    virtual bool SupportsFullscreenSize(IntVec2 size,
                                        uint32 monitor = CurrentMonitor) const noexcept;
    // 데스크톱에 연결된 모니터의 수다. 창 backend가 없는 플랫폼은 1이다.
    virtual uint32 MonitorCount() const noexcept;
    // 창이 놓인 모니터의 번호다(0부터, OS가 붙인 장치 번호의 순서 — UE FDisplayMetrics의
    // MonitorInfo에 대응한다).
    virtual uint32 MonitorIndex() const noexcept;
    // 창을 그 모니터로 옮긴다. 창 모드는 그대로다: 테두리 없는 창과 Fullscreen은 그 모니터를 덮고,
    // 보통 창은 작업 영역 가운데에 놓이며, 전체 화면에서 돌아올 자리도 함께 옮긴다. 이미 그
    // 모니터면 아무것도 하지 않는다. 없는 번호는 InvalidArgument, Fullscreen의 해상도를 그 모니터가
    // 갖지 않으면 Unsupported이고 아무것도 바뀌지 않는다.
    //
    // 예: if (window.MonitorCount() > 1) {
    //         (void)window.MoveToMonitor(1);
    //     }
    virtual Result<void> MoveToMonitor(uint32 index) noexcept;
    // 크기를 바꿀 수 있는 창인지다(WindowDesc::resizable). 아니면 최대화도 할 수 없다.
    virtual bool IsResizable() const noexcept;
    // 최소화·최대화를 허용하는 창인지다(WindowDesc::minimizable·maximizable — UE HasMinimizeBox·
    // HasMaximizeBox). 직접 그린 제목 막대가 창 버튼을 끄는 데 쓴다. 허용하지 않으면 Minimize·
    // ToggleMaximize는 아무것도 하지 않는다(최대화는 IsResizable도 참이어야 한다).
    virtual bool IsMinimizable() const noexcept;
    virtual bool IsMaximizable() const noexcept;
    // client 좌표 한 점의 판정 영역이다. 직접 그린 창이면 팝업 → 크기 조절 가장자리 → UI 영역
    // 순으로 정하고, OS 테두리 창은 UI 영역만 본다(Caption 또는 Client). 시험과 진단에도 쓴다.
    virtual WindowZone HitZone(IntVec2 clientPoint) const noexcept;
    // 활성 창(제목 막대를 활성 색으로 그린다)인지다. 기본은 HasFocus와 같다.
    virtual bool IsActive() const noexcept;
    virtual WindowFrame Frame() const noexcept;

    // 제목을 바꾼다(UTF-8, WindowDesc::title과 같은 자름 규칙). 잘못된 UTF-8은 InvalidArgument이고
    // 제목은 그대로다. OS 실패는 DependencyFailed다.
    virtual Result<void> SetTitle(StringView title) noexcept = 0;

    // 숨긴 채 만든 창(WindowDesc::visible = false)을 보이고 앞으로 가져온다. 이미 보이면 앞으로만
    // 가져온다. 시작 화면(스플래시)에서 주 창으로 넘길 때 첫 프레임을 그린 뒤 부른다
    // (Docs/Design/SplashScreen 9.4절). 다른 앱이 전경이면 OS가 앞으로 가져오기를 거부할 수 있다.
    // 창 backend가 따로 보이기를 다루지 않는 플랫폼(Android)은 아무것도 하지 않는다.
    virtual void ShowAndActivate() noexcept {
    }

    // 작업 표시줄로 사용자 주의를 끈다(UE FGenericWindow::DrawAttention — Docs/Design/UiToolkit
    // 39.1절). Win64는 FlashWindowEx(UntilActivated = 트레이 + 전경 될 때까지, Stop = 멈춤)다.
    // 지원하지 않는 플랫폼은 Unsupported, OS 실패는 없다(FlashWindowEx는 이전 상태를 돌려줄
    // 뿐이다).
    virtual Result<void> DrawAttention(WindowAttention request) noexcept;
    // 창의 OS 입력(마우스·키보드·크기 조절·활성화)을 끄거나 켠다(UE FGenericWindow::Enable —
    // OS 모달 대화상자 동안 다른 창을 막는다, Docs/Design/RocksStrata 23장 STD59). 꺼진 창도 그리기
    // 메시지는 받는다. Win64는 EnableWindow다(이전 상태를 돌려줄 뿐 실패가 없다). 지원하지 않는
    // 플랫폼은 Unsupported다.
    //
    // 사용 예:
    //   (void)window.SetInputEnabled(false);   // 대화상자를 열기 전
    //   (void)window.SetInputEnabled(true);    // 닫힌 뒤
    virtual Result<void> SetInputEnabled(bool enabled) noexcept;
    // client 크기를 바꾼다(논리 픽셀 — WindowDesc와 같은 단위, 창 DPI로 올림, Docs/Design/UiToolkit
    // 41.3절 내용에 맞춘 모달 창). 크기 이벤트는 평소처럼 ConsumeResize로 온다. 0이면
    // InvalidArgument, OS 실패는 DependencyFailed, 지원하지 않는 플랫폼은 Unsupported다.
    virtual Result<void> SetClientSize(uint32 width, uint32 height) noexcept;
    // client 영역을 바탕 화면의 area에 맞춘다(물리 픽셀 — 창 DPI로 바꾸지 않는다, UE
    // FGenericWindow::ReshapeWindow). 크기 이벤트는 평소처럼 ConsumeResize로 온다. 빈 영역이면
    // InvalidArgument, OS 실패는 DependencyFailed, 지원하지 않는 플랫폼은 Unsupported다.
    //
    // 사용 예(내용이 정확히 1280×720 픽셀인 창):
    //   (void)window.SetClientArea(IntRect{at, {at.x + 1280, at.y + 720}});
    virtual Result<void> SetClientArea(const IntRect& area) noexcept;

    // client 크기를 픽셀로 정한다(UE SWindow::Resize와 같은 단위). 논리 크기로는 나타낼 수 없는
    // 크기(배율 150 %의 1600 픽셀)도 그대로 된다. 오류는 SetClientSize와 같다.
    virtual Result<void> SetClientPixels(IntVec2 size) noexcept;
    // other 창 가운데에 창 전체를 놓는다(other 모니터의 작업 영역으로 줄이고 그 안으로 밀어 넣는다
    // — 41.3절, other가 최소화돼 있으면 그 모니터 가운데). other에 native 창이 없으면
    // InvalidArgument, OS 실패는 DependencyFailed, 지원하지 않는 플랫폼은 Unsupported다.
    virtual Result<void> CenterOn(const Window& other) noexcept;

    // 렌더 surface를 잃었는지다(Android: 창이 사라진다 — Docs/Design/AndroidPlatform.ko.md 4절).
    // true를 돌려받은 호스트는 그 창의 swapchain·EGL window surface를 놓고 AcknowledgeSurfaceLost를
    // 부른다. 그 전까지 OS 콜백이 기다린다(제한 시간 4초). 데스크톱은 늘 false다. 게임 스레드에서
    // 부른다.
    virtual bool ConsumeSurfaceLost() noexcept {
        return false;
    }

    // 렌더가 잃은 surface를 놓았다고 알린다(ConsumeSurfaceLost 뒤). 데스크톱은 아무것도 하지
    // 않는다.
    virtual void AcknowledgeSurfaceLost() noexcept {
    }

    // 렌더러가 없는 호스트(Sandbox 헤드리스 창·시험)가 창에 빈(검은) 프레임 한 장을 낸다. Android는
    // 창 surface에 한 번도 프레임이 오지 않으면 창을 그려지지 않은 것으로 보고 입력을 보내지 않아
    // ANR이 되므로(Docs/Design/AndroidPlatform.ko.md 4절), 새 surface마다(ConsumeResize가 true일
    // 때) 부른다. Android는 CPU로 그리므로 그 surface에는 뒤에 GPU swapchain을 만들 수 없다 —
    // 렌더러가 있는 호스트는 부르지 않는다. 데스크톱은 아무것도 하지 않는다. 게임 스레드에서
    // 부른다.
    virtual void PresentBlankFrame() noexcept {
    }
};

// 데스크톱 위를 따라다니는 드래그 이미지다. 입력과 포커스는 원래 창에 남는다.
class ROCKS_PLATFORMWINDOW_API DragImage {
public:
    static Result<UniquePtr<DragImage>> Create(Allocator& allocator, const Window& owner,
                                               IntVec2 position, IntVec2 size,
                                               Span<const uint8> rgba, uint8 opacity) noexcept;
    virtual ~DragImage() = default;
    virtual void MoveTo(IntVec2 position) noexcept = 0;
};

// 게임패드 입력·진동 backend다. 폴링 결과를 GamepadState 이벤트로 큐에 넣는다. 상태가 바뀐
// 패드(연결·해제 포함)만 이벤트를 만든다. 모터 출력은 SetMotors다(Docs/Design/InputActions 6.4절).
//
// 사용 예:
//   auto gamepads = platform::GamepadBackend::Create(allocator);
//   gamepads.Value()->Poll(queue);               // 프레임마다 입력 수집 단계에서
//   (void)gamepads.Value()->SetMotors(0, motors); // 프레임 끝에 플레이어 진동 값으로
class ROCKS_PLATFORMWINDOW_API GamepadBackend {
public:
    // Windows는 XInput(최대 4개, 시스템 DLL을 실행 시 로드)이다. DLL을 찾지 못하면
    // DependencyFailed, 게임패드 backend가 없는 플랫폼은 Unsupported다.
    static Result<UniquePtr<GamepadBackend>> Create(Allocator& allocator) noexcept;

    virtual ~GamepadBackend() = default;

    // 연결된 패드를 폴링한다. 연결되지 않은 슬롯은 비용을 줄이려고 일정 간격(약 1초)으로만
    // 확인한다.
    virtual void Poll(input::InputQueue& queue) noexcept = 0;

    // index번 패드의 모터 세기를 values로 둔다(0–1, 넘치면 자른다). 바뀐 값만 장치에 쓴다. Poll과
    // 같은 게임 스레드에서 부른다. 진동하는 동안은 같은 값이라도 프레임마다 부른다(Android는 1초
    // one-shot을 이 호출에서 다시 걸고, 포커스를 잃은 뒤의 끄기도 이 호출이 한다 — InputActions
    // 6.4절). 오류: index가 MaxGamepads 이상이거나 값이 비유한 수면 InvalidArgument, 연결되지 않은
    // 패드는 NotFound, 장치 쓰기 실패는 IoError, 진동이 없는 backend(기본 구현 — Mac은 후속)는
    // Unsupported다. Android는 입력 스레드가 비동기로 쓰므로 쓰기 실패를 돌려주지 않는다(창이
    // 없거나 입력 스레드가 JavaVM에 붙지 못했으면 Unsupported).
    virtual Result<void> SetMotors(uint32 index, const input::MotorValues& values) noexcept {
        (void)index;
        (void)values;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
};

// 이 프로세스가 도는 데스크톱 세션이 표시 장치에 연결되어 있는지다(QueryDesktopSessionState).
enum class DesktopSessionState : uint8 {
    // 사용자가 세션을 보고 있다(콘솔 또는 원격 연결이 붙어 있다).
    Connected,
    // 세션은 살아 있으나 표시 장치가 떨어졌다(원격 연결을 끊었거나 사용자를 전환했다).
    Disconnected,
    // 판정할 수 없다(조회 실패, 세션 개념이 없는 플랫폼).
    Unknown
};

// 이 프로세스의 데스크톱 세션 연결 상태다. Windows는 WTSQuerySessionInformation(WTSConnectState)로
// 묻는다: WTSActive는 Connected, WTSDisconnected는 Disconnected, 그 밖과 조회 실패는 Unknown이다.
// 다른 플랫폼은 Unknown이다. 어느 스레드에서나 부를 수 있고, 상태는 언제든 바뀔 수 있으므로 쓰는
// 지점에서 다시 묻는다.
//
// 끊긴 세션에서는 숨긴 창 DC로의 GDI 그리기(StretchBlt)가 실패한다. GDI로 창에 내보내는 소프트웨어
// 경로(lavapipe의 Windows WSI)는 이 상태에서 창 출력을 할 수 없다. DXGI·WGL과 하드웨어 Vulkan
// 드라이버의 present는 영향을 받지 않는다(Docs/Design/VulkanGraphics.ko.md 17절).
//
// 사용 예:
//   if (platform::QueryDesktopSessionState() == platform::DesktopSessionState::Disconnected) {
//       // GDI 기반 창 출력 검사는 근거를 남기고 건너뛴다
//   }
ROCKS_PLATFORMWINDOW_API DesktopSessionState QueryDesktopSessionState() noexcept;

// 이 프로세스의 데스크톱 세션이 잠겨 있는지다(잠금 화면 — Windows LogonUI). 잠긴 동안에는 창
// present가 막혀 프레임 시간이 늘어나므로 시간을 재는 실행(UiDemo --budget —
// Docs/Design/UiToolkit 50.2절)이 확인한다. Windows는
// WTSQuerySessionInformation(WTSSessionInfoEx)의 SessionFlags로 묻는다 (Windows 10 이상의 값 —
// Windows 7·Server 2008 R2는 잠금·풀림 값이 반대라 지원하지 않는다). 오류: 조회 실패는 IoError,
// 상태를 알 수 없으면 NotFound, 다른 플랫폼은 Unsupported다. 어느 스레드에서나 부를 수 있다.
//
// 사용 예:
//   auto locked = platform::QueryDesktopSessionLocked();
//   if (!locked || locked.Value()) { /* 재지 않는다 */ }
ROCKS_PLATFORMWINDOW_API Result<bool> QueryDesktopSessionLocked() noexcept;

// 이 스레드로 다른 스레드가 보낸(SendMessage) 메시지만 처리한다. 입력 같은 게시 메시지는 큐에 남아
// 다음 PumpEvents가 처리하므로 창 콜백이 다시 불리지 않는다. 렌더 lane을 기다리는 동안의 펌프로
// 쓴다 — 렌더 lane의 스왑 체인 크기 변경·present가 창 스레드로 보낸 메시지를 기다리다 교착하지 않게
// 한다 (Docs/Design/UiToolkit 18.5절). Windows는 PeekMessage(PM_NOREMOVE | PM_QS_SENDMESSAGE)이고,
// 보낸 메시지가 없는 플랫폼은 아무것도 하지 않는다. 창을 만든 스레드에서 부른다.
ROCKS_PLATFORMWINDOW_API void PumpSentMessages() noexcept;

// 프로세스를 모니터별 DPI 인식(Windows PER_MONITOR_AWARE_V2 — 비client 배율까지 OS가 한다)으로
// 바꾼다(Docs/Design/UiToolkit 19.2절, UE SetHighDPIMode). 실행 파일 시작 때 창·스플래시를 만들기
// 전에 한 번 부른다. 부르지 않은 앱은 DPI를 인식하지 않는 채로 OS가 늘려 그린다. 결정적이어야 하는
// 시험·캡처 실행은 부르지 않는다(배율 1). 지원하지 않는 OS(Windows 10 1703 전)·플랫폼은 아무것도
// 하지 않고 false다.
ROCKS_PLATFORMWINDOW_API bool EnableHighDpiAwareness() noexcept;

// 이 스레드의 OS 메시지를 모두 처리해 창마다 대기 큐로 나눈다(Docs/Design/UiToolkit 19.2절 펌프
// 수준 대기). 창을 만든 게임 lane에서 부른다. 닫기 요청(WM_QUIT)은 모든 창에 IsCloseRequested를
// 세운다. 창 backend가 없는 플랫폼은 아무것도 하지 않는다.
ROCKS_PLATFORMWINDOW_API void PumpMessages() noexcept;

// 어느 창의 대기 큐에 이벤트가 남았으면 바로 돌아오고, 아니면 OS 메시지·WakeMessageWait·제한
// 시간(ms) 중 먼저 온 것까지 기다린다. 게임 lane에서 부른다. 창 backend가 없는 플랫폼은 바로
// 돌아온다.
ROCKS_PLATFORMWINDOW_API void WaitForMessages(uint32 milliseconds) noexcept;

// 어느 창의 대기 큐에 아직 가져가지 않은 이벤트가 있는지다(WaitForMessages가 바로 돌아오는 조건 —
// Android는 지난 대기 뒤 신호가 있었는지). 게임 lane에서 부른다.
ROCKS_PLATFORMWINDOW_API bool HasPendingWindowEvents() noexcept;

// 다른 스레드에서 WaitForMessages를 깨운다(비동기 작업 완료 — 다음 루프가 결과를 본다). 어느
// 스레드에서나 부를 수 있다. 기다리는 스레드가 없으면 다음 대기가 바로 돌아온다(Windows는 펌프
// 스레드에 빈 메시지를 게시한다).
ROCKS_PLATFORMWINDOW_API void WakeMessageWait() noexcept;

// 이 프로세스가 사용자의 앞 앱인지다(UE FPlatformApplicationMisc::IsThisApplicationForeground).
// 창마다의 HasFocus와 달리 같은 프로세스의 파일 대화상자나 다른 창으로 옮겨도 참이다. 뒤로 간
// 앱의 소리를 줄이는 데 쓴다. 게임 lane에서 부른다. 데스크톱(Windows, macOS)만 판정한다. 그 밖의
// 플랫폼과 macOS 메인 스레드 호스트 없이 도는 프로그램은 늘 참이다.
//
// 사용 예:
//   audio->SetApplicationForeground(platform::IsApplicationForeground());
ROCKS_PLATFORMWINDOW_API bool IsApplicationForeground() noexcept;

// 창 시스템 메인 스레드 호스트다(launch::MainThreadHostFunction 모양, Docs/Design/MacPlatform.ko.md
// 3절, IosPlatform.ko.md 5절). 창을 쓰는 프로그램이 Launch configure에서
// ApplicationSettings::mainThreadHost에 넣는다.
// - macOS: 이 스레드(프로세스 메인 스레드)에서 NSApplication을 만들고 run loop를 돌며, 본문은 게임
//   스레드("GameThread", 큰 스택)에서 돈다. 본문이 끝나면 run loop를 멈추고 게임 스레드를 join한 뒤
//   본문 반환값을 돌려준다. Cmd+Q·로그아웃은 launch::RequestTermination()으로 잇는다. 본문은
//   돌아가기 전에 창을 모두 파괴해야 한다.
// - iOS: UIApplicationMain을 부르고(돌아오지 않는다) 본문은 게임 스레드에서 돈다. 본문이 끝나면
//   메인 스레드에서 finish(본문 반환값)를 부른다 — Launch가 남은 정리를 하고 프로세스를 끝낸다.
// - 그 밖의 플랫폼: body(context)를 바로 부른다.
//
// 사용 예(configure에서):
//   settings.mainThreadHost = &platform::RunMainThreadHost;
ROCKS_PLATFORMWINDOW_API int RunMainThreadHost(int (*body)(void* context) noexcept, void* context,
                                               void (*finish)(int exitCode) noexcept) noexcept;

// function(context)를 창 시스템 메인 스레드에서 돌리고 끝날 때까지 기다린다. macOS에서 Cocoa·Metal
// layer를 만지는 코드(그래픽 backend의 CAMetalLayer 설정 등)가 쓴다. 메인 스레드에서 부르거나 다른
// 플랫폼이면 바로 부른다. macOS 게임 스레드가 본문을 끝낸 뒤 부르면 Fatal이다(메인 스레드가 join
// 중이라 교착한다).
ROCKS_PLATFORMWINDOW_API void RunOnMainThread(void (*function)(void* context) noexcept,
                                              void* context) noexcept;

} // namespace rocks::platform
