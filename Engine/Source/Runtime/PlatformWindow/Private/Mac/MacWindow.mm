#include "../Common/MacInputMapping.h"
#include <PlatformWindow/MouseLockArea.h>
#include "MacMainThread.h"

#include "../Common/OsFileDragSession.h"
#include "../Common/PointerLock.h"
#include "../Common/TextInputSession.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Input/TextInputMarker.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <PlatformWindow/Window.h>

#include <dispatch/dispatch.h>

// AssertMacros.h의 소문자 매크로(check·verify·require)를 만들지 않게 한다(UE와 같다).
#define __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES 0
#include <Cocoa/Cocoa.h>
#undef __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES

// macOS Cocoa 창이다(Docs/Design/MacPlatform.ko.md 4·5절). 창·view·delegate는 메인 스레드에서만
// 만지고(RunOnMainThread), 메인 스레드가 받은 이벤트는 창이 가진 고정 크기 큐에 넣는다. 게임
// 스레드의 PumpEvents가 그 큐를 호스트 InputQueue로 옮긴다(UE FMacApplication::DeferEvent와 같은
// 자리).
namespace rocks::platform {

class MacWindow;

} // namespace rocks::platform

// 입력을 받는 내용 view다. 그래픽 backend가 CAMetalLayer를 붙여 layer-hosting view로 만든다(MD7).
@interface RocksCocoaView : NSView <NSTextInputClient> {
@public
    rocks::platform::MacWindow* owner;
}
@end

// 창이다. 제목 막대·가장자리 누름을 NonClientPressed로 알린다(Windows WM_NCLBUTTONDOWN과 같다).
@interface RocksCocoaWindow : NSWindow {
@public
    rocks::platform::MacWindow* owner;
}
@end

// 창 delegate다. 닫기·크기·포커스·최소화를 창 상태로 옮긴다.
@interface RocksCocoaWindowDelegate : NSObject <NSWindowDelegate> {
@public
    rocks::platform::MacWindow* owner;
}
@end

namespace rocks::platform {

namespace {

// 메인 스레드가 게임 스레드 펌프 전까지 모아 두는 이벤트 수다. 넘치면 새 이벤트를 버리고, 다음
// 펌프에서 FocusLost를 넣어 눌린 키·버튼을 모두 놓게 한다(손실 뒤 중립 상태로 — 입력 상세
// 계획 18.3절).
constexpr usize PendingEventCapacity = 1024;

// 제목 길이 상한(UTF-16 단위)이다. Windows와 같은 규칙(WindowDesc::title)이다.
constexpr NSUInteger MaxTitleUtf16Units = 255;

// UTF-16 대리 쌍 경계다.
constexpr uint32 HighSurrogateFirst = 0xD800;
constexpr uint32 HighSurrogateLast = 0xDBFF;
constexpr uint32 LowSurrogateFirst = 0xDC00;
constexpr uint32 LowSurrogateLast = 0xDFFF;
constexpr uint32 SurrogateBase = 0x10000;
constexpr uint32 SurrogateShift = 10;

// 게임 lane의 WaitForMessages를 깨우는 신호다(Android backend와 같은 모양). 메인 스레드가 창 큐에
// 이벤트를 넣거나 창 상태를 바꾸면 신호를 올리고, WaitForMessages는 지난 대기 뒤 신호가 없을 때만
// 기다린다. 잠금 순서: 창 mutex → messageGate.
Mutex messageGate;

// EnableHighDpiAwareness를 부른 뒤 1이다(AtomicLoad·AtomicStore로만). WindowDesc 크기는 늘 논리
// 단위(point)다. 켜면 client 픽셀이 point × backingScaleFactor이고 DpiScale이 그 배율이다. 끄면
// Windows의 DPI 미인식 창처럼 client 픽셀 = point(배율 1)로 그리고 OS가 화면 배율로 늘려 보인다
// (결정적 시험·캡처는 이쪽이라 픽셀 크기가 WindowDesc와 같다).
uint32 highDpiAware = 0;
ConditionVariable messageSignal;
uint64 messageSignals = 0;
uint64 consumedSignals = 0;

void SignalMessages() noexcept {
    {
        LockGuard guard(messageGate);
        ++messageSignals;
    }

    messageSignal.NotifyAll();
}

// UTF-8 제목을 NSString으로 만든다(Windows와 같은 255 UTF-16 단위, 글자 경계에서 자름). 반환값은
// autorelease 객체다. 잘못된 UTF-8은 nil이다.
NSString* TitleString(StringView title) noexcept {
    NSString* text = [[[NSString alloc] initWithBytes:title.Data()
                                               length:title.ByteCount()
                                             encoding:NSUTF8StringEncoding] autorelease];
    if (text == nil || [text length] <= MaxTitleUtf16Units) {
        return text;
    }

    const NSRange last = [text rangeOfComposedCharacterSequenceAtIndex:MaxTitleUtf16Units];
    return [text substringToIndex:last.location];
}

// 표준 커서 모양 수다(MouseCursor 값 범위).
constexpr usize MouseCursorCount = static_cast<usize>(input::LastMouseCursor) + 1;

// 표준 OS 커서가 없는 모양이 쓰는 그림 커서의 논리 크기(point)다. Windows 96 DPI 커서 32 픽셀과
// 같은 크기다.
constexpr double CursorImagePoints = 32.0;

// 표준 OS 커서다. macOS에 없는 모양은 가까운 것으로 둔다: Move는 펼친 손, Wait는 화살표(대기
// 표시는 OS가 응답 없음일 때 스스로 띄운다). 대각선 크기 조절은 macOS 15 frame 크기 조절 커서다.
// macOS에는 공개 대기 커서가 없다(무지개 공은 OS가 앱 무응답일 때만 띄운다). SF Symbol 모래시계를
// 흰 테두리를 두른 검은 그림으로 그려 커서로 쓴다(Windows IDC_WAIT 대응). 한 번 만들어 둔다.
NSCursor* WaitCursor() noexcept {
    static NSCursor* cursor = nil;
    if (cursor != nil) {
        return cursor;
    }

    NSImage* symbol = nil;
    if (@available(macOS 11.0, *)) {
        NSImageSymbolConfiguration* configuration =
            [NSImageSymbolConfiguration configurationWithPointSize:15.0
                                                            weight:NSFontWeightSemibold];
        symbol = [[NSImage imageWithSystemSymbolName:@"hourglass" accessibilityDescription:nil]
            imageWithSymbolConfiguration:configuration];
    }

    if (symbol == nil) {
        return [NSCursor arrowCursor];
    }

    [symbol retain];
    constexpr CGFloat Side = 24.0;
    constexpr CGFloat Outline = 1.5;
    const NSSize glyph = [symbol size];
    NSImage* image = [NSImage
         imageWithSize:NSMakeSize(Side, Side)
               flipped:NO
        drawingHandler:^BOOL(NSRect bounds) {
          const NSRect target =
              NSMakeRect((NSWidth(bounds) - glyph.width) / 2.0,
                         (NSHeight(bounds) - glyph.height) / 2.0, glyph.width, glyph.height);
          // 그림을 색 하나로 칠한 사본이다(template 그림이라 모양만 쓴다).
          auto tinted = ^NSImage*(NSColor* color) {
            return [NSImage imageWithSize:glyph
                                  flipped:NO
                           drawingHandler:^BOOL(NSRect rect) {
                             [symbol drawInRect:rect];
                             [color set];
                             NSRectFillUsingOperation(rect, NSCompositingOperationSourceAtop);
                             return YES;
                           }];
          };
          NSImage* white = tinted([NSColor whiteColor]);
          for (int dx = -1; dx <= 1; ++dx) {
              for (int dy = -1; dy <= 1; ++dy) {
                  if (dx != 0 || dy != 0) {
                      [white drawInRect:NSOffsetRect(target, dx * Outline, dy * Outline)];
                  }
              }
          }

          [tinted([NSColor blackColor]) drawInRect:target];
          return YES;
        }];
    cursor = [[NSCursor alloc] initWithImage:image hotSpot:NSMakePoint(Side / 2.0, Side / 2.0)];
    return cursor;
}

NSCursor* SystemCursorFor(input::MouseCursor shape) noexcept {
    switch (shape) {
    case input::MouseCursor::Wait:
        return WaitCursor();
    case input::MouseCursor::ResizeHorizontal:
        return [NSCursor resizeLeftRightCursor];
    case input::MouseCursor::ResizeVertical:
        return [NSCursor resizeUpDownCursor];
    case input::MouseCursor::Text:
        return [NSCursor IBeamCursor];
    case input::MouseCursor::Hand:
        return [NSCursor pointingHandCursor];
    case input::MouseCursor::Crosshair:
    case input::MouseCursor::EyeDropper:
        return [NSCursor crosshairCursor];
    case input::MouseCursor::Move:
        return [NSCursor openHandCursor];
    case input::MouseCursor::ResizeNorthWestSouthEast:
        if (@available(macOS 15.0, *)) {
            return [NSCursor frameResizeCursorFromPosition:NSCursorFrameResizePositionTopLeft
                                              inDirections:NSCursorFrameResizeDirectionsAll];
        }
        return [NSCursor crosshairCursor];
    case input::MouseCursor::ResizeNorthEastSouthWest:
        if (@available(macOS 15.0, *)) {
            return [NSCursor frameResizeCursorFromPosition:NSCursorFrameResizePositionTopRight
                                              inDirections:NSCursorFrameResizeDirectionsAll];
        }
        return [NSCursor crosshairCursor];
    case input::MouseCursor::Unavailable:
        return [NSCursor operationNotAllowedCursor];
    default:
        return [NSCursor arrowCursor];
    }
}

// 주 화면(Cocoa 화면 좌표 원점 화면)이다.
NSScreen* PrimaryScreen() noexcept {
    NSArray<NSScreen*>* screens = [NSScreen screens];
    return [screens count] != 0 ? [screens objectAtIndex:0] : nil;
}

// 데스크톱 좌표 배율이다. 데스크톱 좌표는 Windows 가상 화면처럼 주 화면 왼쪽 위 원점이고, DPI 인식
// 프로세스면 주 화면 배율의 픽셀, 아니면 point다(창마다 같은 값이어야 창 사이 변환이 맞는다).
double DesktopScale(bool dpiAware) noexcept {
    NSScreen* primary = PrimaryScreen();
    return dpiAware && primary != nil ? [primary backingScaleFactor] : 1.0;
}

double PrimaryHeight() noexcept {
    NSScreen* primary = PrimaryScreen();
    return primary != nil ? NSHeight([primary frame]) : 0.0;
}

// 메인 큐에 비동기로 넘긴다. 창 소멸은 같은 직렬 큐에서 동기로 돌므로 그 전에 넘긴 일이 먼저
// 끝난다.
void PostToMainThread(void (*function)(void*) noexcept, void* context) noexcept {
    dispatch_async_f(dispatch_get_main_queue(), context, function);
}

} // namespace

class MacWindow final : public Window {
    struct DragRecord;

public:
    // 이벤트 배열 원소의 기본 생성자가 noexcept 표시가 없어도 UniquePtr::TryMake가 받도록 직접
    // 둔다.
    explicit MacWindow(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    ~MacWindow() override {
        RunOnMainThread(&DestroyOnMainThread, this);
    }

    // 메인 스레드에서 창을 만든다. 실패하면 failedCall이 남는다.
    Result<void> Create(const WindowDesc& desc) noexcept {
        struct Request {
            MacWindow* window;
            const WindowDesc* desc;
            bool created;
        } request{this, &desc, false};
        RunOnMainThread(
            [](void* raw) noexcept {
                auto& value = *static_cast<Request*>(raw);
                value.created = value.window->CreateOnMainThread(*value.desc);
            },
            &request);
        return request.created ? Result<void>::Success()
                               : Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    void TakeEvents(input::InputQueue& queue) noexcept override {
        DispatchFileDrags();
        LockGuard guard(mutex_);
        for (usize index = 0; index < pendingCount_; ++index) {
            if (!queue.Push(pending_[index])) {
                KeepMarker(pending_[index]);
            }
        }

        pendingCount_ = 0;
        if (missedMarker_ && queue.Push(input::InputEvent::TextInputMethod(*missedMarker_))) {
            missedMarker_ = {};
        }

        // 넘쳐서 버린 이벤트가 있으면 마지막에 FocusLost를 넣는다. 버퍼 안 KeyDown의 짝 KeyUp이
        // 버려졌을 수 있으므로 모은 이벤트 뒤에 두어야 눌린 채 남지 않는다.
        if (overflowed_) {
            (void)queue.Push(input::InputEvent::FocusLost());
            overflowed_ = false;
        }
    }

    bool IsCloseRequested() const noexcept override {
        LockGuard guard(mutex_);
        return closeRequested_;
    }

    void ClearCloseRequest() noexcept override {
        LockGuard guard(mutex_);
        closeRequested_ = false;
    }

    uint32 Width() const noexcept override {
        LockGuard guard(mutex_);
        return width_;
    }

    uint32 Height() const noexcept override {
        LockGuard guard(mutex_);
        return height_;
    }

    float DpiScale() const noexcept override {
        LockGuard guard(mutex_);
        return dpiScale_;
    }

    bool ConsumeDpiChange(float& scale) noexcept override {
        LockGuard guard(mutex_);
        if (!dpiChanged_) {
            return false;
        }

        dpiChanged_ = false;
        scale = dpiScale_;
        return true;
    }

    bool ConsumeResize(uint32& width, uint32& height) noexcept override {
        LockGuard guard(mutex_);
        if (!resized_) {
            return false;
        }

        resized_ = false;
        width = width_;
        height = height_;
        return true;
    }

    bool HasFocus() const noexcept override {
        LockGuard guard(mutex_);
        return focused_;
    }

    bool IsMinimized() const noexcept override {
        LockGuard guard(mutex_);
        return minimized_;
    }

    NativeWindowHandle NativeHandle() const noexcept override {
        NativeWindowHandle handle;
        handle.window = view_;
        handle.instance = window_;
        return handle;
    }

    Result<void> SetTitle(StringView title) noexcept override {
        if (!title.ValidateUtf8()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        struct Request {
            MacWindow* window;
            StringView title;
            bool applied;
        } request{this, title, false};
        RunOnMainThread(
            [](void* raw) noexcept {
                auto& value = *static_cast<Request*>(raw);
                NSString* text = TitleString(value.title);
                if (text != nil) {
                    [value.window->window_ setTitle:text];
                    value.applied = true;
                }
            },
            &request);
        return request.applied ? Result<void>::Success()
                               : Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    // --- 커서(Docs/Design/UiToolkit 21.3·23.5·25.2절) ---

    void SetMouseCursor(input::MouseCursor shape) noexcept override {
        {
            LockGuard guard(mutex_);
            if (shape == cursorShape_) {
                return;
            }

            cursorShape_ = shape;
        }

        PostToMainThread(&ApplyCursorOnMainThread, this);
    }

    Result<void> SetCursorImages(input::MouseCursor cursor, Span<const WindowIconImage> images,
                                 Vec2 hotspotFraction) noexcept override {
        if (images.IsEmpty() || !AreWindowIconsValid(images) ||
            static_cast<usize>(cursor) >= MouseCursorCount || !(hotspotFraction.x >= 0.0f) ||
            !(hotspotFraction.x <= 1.0f) || !(hotspotFraction.y >= 0.0f) ||
            !(hotspotFraction.y <= 1.0f)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        struct Request {
            MacWindow* window;
            input::MouseCursor cursor;
            Span<const WindowIconImage> images;
            Vec2 hotspot;
            bool created;
        } request{this, cursor, images, hotspotFraction, false};
        RunOnMainThread(
            [](void* raw) noexcept {
                auto& value = *static_cast<Request*>(raw);
                value.created = value.window->CreateCursorOnMainThread(value.cursor, value.images,
                                                                       value.hotspot);
            },
            &request);
        return request.created ? Result<void>::Success()
                               : Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    Result<void> SetCursorVisible(bool visible) noexcept override {
        {
            LockGuard guard(mutex_);
            if (cursorHidden_ == !visible) {
                return Result<void>::Success();
            }

            cursorHidden_ = !visible;
        }

        PostToMainThread(&ApplyCursorOnMainThread, this);
        return Result<void>::Success();
    }

    // macOS에는 커서 가두기 API가 없다. 가둔 동안 client 밖으로 나간 이동을 가장자리로 되돌린다.
    Result<void> SetMouseLocked(bool locked) noexcept override {
        LockGuard guard(mutex_);
        mouseLocked_ = locked;
        return Result<void>::Success();
    }

    // 가둘 사각형은 다음 이동부터 쓴다(되돌림 방식이라 바로 걸 OS 상태가 없다).
    Result<void> SetMouseLockArea(const IntRect& clientArea) noexcept override {
        if (!clientArea.IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        LockGuard guard(mutex_);
        mouseLockArea_ = clientArea;
        if (!clientArea.IsEmpty() &&
            MouseLockClip(static_cast<int32>(width_), static_cast<int32>(height_), clientArea)
                .IsEmpty()) {
            Log::Warning(LogPlatformWindow,
                         "The mouse lock area does not overlap the client area; the cursor is "
                         "not confined");
        }

        return Result<void>::Success();
    }

    // 잠근 동안 커서는 잠금 자리에 멈추고(CGAssociateMouseAndMouseCursorPosition) 이동량은 마우스
    // 이벤트의 delta(point × 배율)로 낸다. 되돌림 다툼이 없어 Windows Raw Input 방식과 같은 결과다.
    Result<void> LockPointer(float x, float y) noexcept override {
        {
            LockGuard guard(mutex_);
            pointerLock_.Lock(x, y);
        }

        RunOnMainThread(&ApplyPointerLockOnMainThread, this);
        return Result<void>::Success();
    }

    void UnlockPointer() noexcept override {
        {
            LockGuard guard(mutex_);
            if (!pointerLock_.IsLocked()) {
                return;
            }

            pointerLock_.Unlock();
        }

        RunOnMainThread(&ApplyPointerLockOnMainThread, this);
    }

    Result<void> SetCursorPosition(float x, float y) noexcept override {
        {
            LockGuard guard(mutex_);
            if (!focused_) {
                return Result<void>::Success();
            }

            pointerLock_.NoteWarp(x, y);
        }

        struct Request {
            MacWindow* window;
            float x;
            float y;
            bool moved;
        } request{this, x, y, false};
        RunOnMainThread(
            [](void* raw) noexcept {
                auto& value = *static_cast<Request*>(raw);
                value.moved = value.window->WarpOnMainThread(value.x, value.y);
            },
            &request);
        return request.moved ? Result<void>::Success() : Result<void>::Failure(ErrorCode::IoError);
    }

    // --- OS 파일 끌어 놓기(Docs/Design/UiToolkit 36.5·36.9절) ---
    //
    // view가 NSDraggingDestination이다. AppKit 끌기 콜백은 메인 스레드에서 오므로 단계를 창 큐에
    // 넣고, 게임 lane이 TakeEvents에서 OsFileDragSession으로 처리기에 보낸다. 받아들임 답은 다음
    // draggingUpdated:가 읽는다(한 프레임 늦는다). 놓기는 마지막 답이 참이면 받는다.

    Result<void> SetOsFileDropHandler(OsFileDropHandler&& handler) noexcept override {
        osFileDrop_ = Move(handler);
        UpdateDragRegistration();
        return Result<void>::Success();
    }

    Result<void> SetOsFileDragHandler(OsFileDragHandler&& handler) noexcept override {
        dragSession_.SetHandler(Move(handler));
        UpdateDragRegistration();
        return Result<void>::Success();
    }

    // --- 텍스트 입력(Docs/Design/UiToolkit 19.2절 — macOS 입력기) ---
    //
    // view가 NSTextInputClient다. 활성 문맥이 IME를 받으면 keyDown을 입력기(NSTextInputContext)로
    // 넘기고, 입력기 콜백(setMarkedText·insertText·unmarkText)을 메인 스레드에서 TextInputSession에
    // 기록한 뒤 그 번호를 TextInputMethod 마커로 큐에 싣는다(Windows IMM 경로와 같은 기록). 게임
    // lane이 표지 자리에서 ProcessTextInput으로 적용한다. 세션은 두 스레드가 쓰므로 textMutex_로
    // 지킨다. textMutex_를 쥔 채 메인 스레드를 기다리지 않는다(메인 스레드도 그 잠금을 기다린다).

    void ActivateTextInput(TextInputClient& client) noexcept override {
        TextInputClient* current = nullptr;
        {
            LockGuard guard(textMutex_);
            current = textInput_.Active();
        }

        if (current != nullptr && current != &client) {
            DeactivateTextInput(*current);
        }

        const bool allows = client.AllowsInputMethod();
        {
            LockGuard guard(textMutex_);
            if (textInput_.Active() != &client) {
                textInput_.Activate(client);
            }

            inputMethodAllowed_ = allows;
        }

        if (!allows) {
            // 비밀번호·읽기 전용이면 만들던 조합을 버린다(평문 조합이 남지 않게).
            RunOnMainThread(&DiscardCompositionOnMainThread, this);
        }

        UpdateCaret(client);
    }

    void DeactivateTextInput(TextInputClient& client) noexcept override {
        {
            LockGuard guard(textMutex_);
            if (textInput_.Active() != &client) {
                return;
            }
        }

        // 만들던 글자를 확정한다(초점을 옮기면 조합이 확정되는 관례). 확정 기록은 Deactivate가 먼저
        // 처리한다.
        RunOnMainThread(&CommitCompositionOnMainThread, this);
        LockGuard guard(textMutex_);
        (void)textInput_.Deactivate(client);
        inputMethodAllowed_ = false;
        caretValid_ = false;
    }

    void CancelTextComposition(TextInputClient& client) noexcept override {
        {
            LockGuard guard(textMutex_);
            if (textInput_.Active() != &client) {
                return;
            }
        }

        RunOnMainThread(&DiscardCompositionOnMainThread, this);
        LockGuard guard(textMutex_);
        (void)textInput_.Cancel(client);
    }

    void NotifyTextInputLayoutChanged(TextInputClient& client) noexcept override {
        {
            LockGuard guard(textMutex_);
            if (textInput_.Active() != &client) {
                return;
            }
        }

        UpdateCaret(client);
        PostToMainThread(
            [](void* raw) noexcept {
                auto& self = *static_cast<MacWindow*>(raw);
                [[self.view_ inputContext] invalidateCharacterCoordinates];
            },
            this);
    }

    void ProcessTextInput(uint32 record) noexcept override {
        TextInputClient* client = nullptr;
        {
            LockGuard guard(textMutex_);
            (void)textInput_.Process(record);
            client = textInput_.Active();
        }

        if (client != nullptr) {
            UpdateCaret(*client);
        }
    }

    // --- 데스크톱 좌표·창 동작 ---

    Result<IntVec2> ClientToDesktop(IntVec2 point) const noexcept override {
        struct Request {
            const MacWindow* window;
            IntVec2 point;
        } request{this, point};
        RunOnMainThread(
            [](void* raw) noexcept {
                auto& value = *static_cast<Request*>(raw);
                value.point = value.window->ClientToDesktopOnMainThread(value.point);
            },
            &request);
        return Result<IntVec2>::Success(request.point);
    }

    Result<IntVec2> DesktopToClient(IntVec2 point) const noexcept override {
        struct Request {
            const MacWindow* window;
            IntVec2 point;
        } request{this, point};
        RunOnMainThread(
            [](void* raw) noexcept {
                auto& value = *static_cast<Request*>(raw);
                value.point = value.window->DesktopToClientOnMainThread(value.point);
            },
            &request);
        return Result<IntVec2>::Success(request.point);
    }

    bool IsAtDesktopPoint(IntVec2 point) const noexcept override {
        struct Request {
            const MacWindow* window;
            IntVec2 point;
            bool hit;
        } request{this, point, false};
        RunOnMainThread(
            [](void* raw) noexcept {
                auto& value = *static_cast<Request*>(raw);
                const MacWindow& self = *value.window;
                const NSPoint screen = self.DesktopToScreen(value.point);
                value.hit = [NSWindow windowNumberAtPoint:screen
                                belowWindowWithWindowNumber:0] == [self.window_ windowNumber];
            },
            &request);
        return request.hit;
    }

    Result<IntRect> WorkAreaAt(IntVec2 clientPoint) const noexcept override {
        struct Request {
            const MacWindow* window;
            IntVec2 point;
            IntRect area;
            bool found;
        } request{this, clientPoint, {}, false};
        RunOnMainThread(
            [](void* raw) noexcept {
                auto& value = *static_cast<Request*>(raw);
                value.found = value.window->WorkAreaOnMainThread(value.point, value.area);
            },
            &request);
        return request.found ? Result<IntRect>::Success(request.area)
                             : Result<IntRect>::Failure(ErrorCode::DependencyFailed);
    }

    void Minimize() noexcept override {
        if (!minimizable_) {
            return;
        }

        PostToMainThread(
            [](void* raw) noexcept { [static_cast<MacWindow*>(raw)->window_ miniaturize:nil]; },
            this);
    }

    // zoom:은 화면을 채우는 크기와 앞 크기를 오간다(macOS 최대화).
    void ToggleMaximize() noexcept override {
        if (!resizable_ || !maximizable_) {
            return;
        }

        PostToMainThread(
            [](void* raw) noexcept { [static_cast<MacWindow*>(raw)->window_ zoom:nil]; }, this);
    }

    bool IsMaximized() const noexcept override {
        LockGuard guard(mutex_);
        return maximized_;
    }

    // 전체 화면은 macOS 전체 화면 공간(toggleFullScreen:)이다. Windows처럼 Fullscreen 요청도 테두리
    // 없는 전체 화면(WindowedFullscreen)이다. 전환은 애니메이션 뒤 끝나고 GetWindowMode는 끝난
    // 상태를 알린다.
    Result<void> SetWindowMode(WindowMode mode) noexcept override {
        const bool fullscreen = mode != WindowMode::Windowed;
        {
            LockGuard guard(mutex_);
            if (fullscreen == fullscreen_) {
                return Result<void>::Success();
            }
        }

        PostToMainThread(
            [](void* raw) noexcept {
                [static_cast<MacWindow*>(raw)->window_ toggleFullScreen:nil];
            },
            this);
        return Result<void>::Success();
    }

    WindowMode GetWindowMode() const noexcept override {
        LockGuard guard(mutex_);
        return fullscreen_ ? WindowMode::WindowedFullscreen : WindowMode::Windowed;
    }

    bool IsResizable() const noexcept override {
        return resizable_;
    }

    bool IsMinimizable() const noexcept override {
        return minimizable_;
    }

    bool IsMaximizable() const noexcept override {
        return maximizable_;
    }

    bool IsShown() const noexcept override {
        LockGuard guard(mutex_);
        return shown_;
    }

    // 복원 상태의 client 자리다. 최대화·전체 화면이면 그 전에 기억한 자리를 준다.
    Result<WindowPlacement> RestoredPlacement() const noexcept override {
        struct Request {
            const MacWindow* window;
            WindowPlacement placement;
        } request{this, {}};
        RunOnMainThread(
            [](void* raw) noexcept {
                auto& value = *static_cast<Request*>(raw);
                value.placement = value.window->RestoredPlacementOnMainThread();
            },
            &request);
        return Result<WindowPlacement>::Success(request.placement);
    }

    // 모니터 번호는 [NSScreen screens]의 순서다(0이 주 화면). 메인 스레드가 화면 구성이나 창의
    // 화면이 바뀔 때 갱신한 값을 돌려주므로 프레임마다 불러도 메인 스레드를 기다리지 않는다.
    uint32 MonitorCount() const noexcept override {
        LockGuard guard(mutex_);
        return monitorCount_;
    }

    uint32 MonitorIndex() const noexcept override {
        LockGuard guard(mutex_);
        return monitorIndex_;
    }

    // 전체 화면 공간은 화면에 묶여 있어 옮기지 못한다(Unsupported).
    Result<void> MoveToMonitor(uint32 index) noexcept override {
        {
            LockGuard guard(mutex_);
            if (index >= monitorCount_) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (index == monitorIndex_) {
                return Result<void>::Success();
            }

            if (fullscreen_) {
                return Result<void>::Failure(ErrorCode::Unsupported);
            }
        }

        struct Request {
            MacWindow* window;
            uint32 index;
            bool moved;
        } request{this, index, false};
        RunOnMainThread(
            [](void* raw) noexcept {
                auto& value = *static_cast<Request*>(raw);
                NSArray<NSScreen*>* screens = [NSScreen screens];
                // 부른 뒤 화면이 빠졌을 수 있다.
                if (value.index < [screens count]) {
                    value.window->CenterInOnMainThread(
                        [[screens objectAtIndex:value.index] visibleFrame]);
                    value.moved = true;
                }
            },
            &request);
        return request.moved ? Result<void>::Success()
                             : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // AppKit에는 창 하나의 입력을 끄는 API가 없다. RocksCocoaWindow가 입력 이벤트를 버린다(그리기는
    // 그대로다). 끄는 순간 눌려 있던 키·버튼은 FocusLost로 놓는다.
    Result<void> SetInputEnabled(bool enabled) noexcept override {
        struct Request {
            MacWindow* window;
            bool enabled;
        } request{this, enabled};
        RunOnMainThread(
            [](void* raw) noexcept {
                auto& value = *static_cast<Request*>(raw);
                value.window->SetInputEnabledOnMainThread(value.enabled);
            },
            &request);
        return Result<void>::Success();
    }

    Result<void> SetClientSize(uint32 width, uint32 height) noexcept override {
        if (width == 0 || height == 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // WindowDesc 크기와 같은 논리 단위(point)다.
        return ResizeClient(NSMakeSize(width, height), false);
    }

    Result<void> SetClientPixels(IntVec2 size) noexcept override {
        if (size.x <= 0 || size.y <= 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return ResizeClient(NSMakeSize(size.x, size.y), true);
    }

    Result<void> SetClientArea(const IntRect& area) noexcept override {
        if (area.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        struct Request {
            MacWindow* window;
            IntRect area;
        } request{this, area};
        RunOnMainThread(
            [](void* raw) noexcept {
                auto& value = *static_cast<Request*>(raw);
                value.window->SetClientAreaOnMainThread(value.area);
            },
            &request);
        return Result<void>::Success();
    }

    Result<void> CenterOn(const Window& other) noexcept override {
        struct Request {
            MacWindow* window;
            NSWindow* target;
            bool placed;
        } request{this, static_cast<NSWindow*>(other.NativeHandle().instance), false};
        if (request.target == nil) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        RunOnMainThread(
            [](void* raw) noexcept {
                auto& value = *static_cast<Request*>(raw);
                value.placed = value.window->CenterOnOnMainThread(value.target);
            },
            &request);
        return request.placed ? Result<void>::Success()
                              : Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    bool IsActive() const noexcept override {
        return HasFocus();
    }

    WindowFrame Frame() const noexcept override {
        return WindowFrame::System;
    }

    bool ConsumeRepaint() noexcept override {
        LockGuard guard(mutex_);
        const bool requested = repaint_;
        repaint_ = false;
        return requested;
    }

    void ShowAndActivate() noexcept override {
        {
            LockGuard guard(mutex_);
            shown_ = true;
        }

        PostToMainThread(
            [](void* raw) noexcept { static_cast<MacWindow*>(raw)->ShowOnMainThread(); }, this);
    }

    // Dock 아이콘을 튀긴다(UE FMacWindow::DrawAttention — 정보 요청은 앱이 활성이 될 때까지 한 번).
    Result<void> DrawAttention(WindowAttention request) noexcept override {
        switch (request) {
        case WindowAttention::UntilActivated:
            PostToMainThread(
                [](void* raw) noexcept {
                    auto& self = *static_cast<MacWindow*>(raw);
                    if (![NSApp isActive]) {
                        self.attentionRequest_ =
                            [NSApp requestUserAttention:NSInformationalRequest];
                    }
                },
                this);
            return Result<void>::Success();
        case WindowAttention::Stop:
            PostToMainThread(
                [](void* raw) noexcept {
                    auto& self = *static_cast<MacWindow*>(raw);
                    if (self.attentionRequest_ != 0) {
                        [NSApp cancelUserAttentionRequest:self.attentionRequest_];
                        self.attentionRequest_ = 0;
                    }
                },
                this);
            return Result<void>::Success();
        default:
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // --- 메인 스레드 쪽(view·delegate가 부른다) ---

    bool IsInputEnabled() const noexcept {
        return inputEnabled_;
    }

    // 창이 놓인 화면과 화면 수를 다시 읽는다. 화면 밖 창([window screen]이 nil)은 앞 번호를 둔다.
    void UpdateMonitors() noexcept {
        NSArray<NSScreen*>* screens = [NSScreen screens];
        const NSUInteger count = [screens count];
        NSScreen* screen = [window_ screen];
        const NSUInteger index = screen != nil ? [screens indexOfObject:screen] : NSNotFound;
        LockGuard guard(mutex_);
        monitorCount_ = count != 0 ? static_cast<uint32>(count) : 1;
        if (index != NSNotFound) {
            monitorIndex_ = static_cast<uint32>(index);
        } else if (monitorIndex_ >= monitorCount_) {
            monitorIndex_ = 0;
        }
    }

    // 최대화·전체 화면으로 바뀌기 직전의 client 사각형을 기억한다(RestoredPlacement).
    void NoteRestoredContent() noexcept {
        if (([window_ styleMask] & NSWindowStyleMaskFullScreen) == 0 && ![window_ isZoomed]) {
            restoredContent_ = [window_ contentRectForFrameRect:[window_ frame]];
        }
    }

    void Push(const input::InputEvent& event) noexcept {
        {
            LockGuard guard(mutex_);
            if (pendingCount_ == PendingEventCapacity) {
                overflowed_ = true;
                KeepMarker(event);
            } else {
                pending_[pendingCount_++] = event;
            }
        }

        SignalMessages();
    }

    // 닫기 버튼(메인 스레드)과 코드의 닫기 요청(게임 lane)이 같이 쓴다. 창은 파괴하지 않는다.
    void RequestClose() noexcept override {
        {
            LockGuard guard(mutex_);
            closeRequested_ = true;
        }

        SignalMessages();
    }

    void UpdateSize() noexcept {
        const NSRect bounds = [view_ bounds];
        const double scale = PixelScale();
        const bool zoomed = [window_ isZoomed];
        LockGuard guard(mutex_);
        maximized_ = zoomed;
        const float dpiScale = static_cast<float>(scale);
        if (dpiScale != dpiScale_) {
            dpiScale_ = dpiScale;
            dpiChanged_ = true;
        }

        const uint32 width = mac::PointsToPixels(bounds.size.width, scale);
        const uint32 height = mac::PointsToPixels(bounds.size.height, scale);
        if (width != width_ || height != height_) {
            width_ = width;
            height_ = height;
            resized_ = true;
            SignalMessages();
        }
    }

    // 이벤트의 modifier 상태를 알던 상태와 맞춘다(메인 스레드 — UE
    // ConditionallyUpdateModifierKeys). 창 밖에서 누른 Shift로 클릭해도 Shift가 눌린 것으로 보인다.
    void SyncModifiers(uint64 modifierFlags) noexcept {
        const uint64 current = mac::DeviceModifierBits(modifierFlags);
        if (current == modifierFlags_) {
            return;
        }

        input::InputEvent events[mac::MaxModifierChanges];
        const uint32 count = mac::ModifierChanges(modifierFlags_, current, events);
        modifierFlags_ = current;
        for (uint32 index = 0; index < count; ++index) {
            Push(events[index]);
        }
    }

    void SyncModifiers(NSEvent* event) noexcept {
        SyncModifiers(static_cast<uint64>([event modifierFlags]));
    }

    void SetFocus(bool focused) noexcept {
        bool unlocked = false;
        {
            LockGuard guard(mutex_);
            focused_ = focused;
            // 초점을 잃으면 포인터 잠금을 스스로 푼다(Windows와 같은 계약).
            if (!focused && pointerLock_.IsLocked()) {
                pointerLock_.Unlock();
                unlocked = true;
            }
        }

        if (unlocked) {
            ApplyPointerLock();
        }

        if (!focused) {
            // FocusLost가 눌린 키를 모두 놓는다. 다시 초점을 얻으면 그때 상태로 맞춘다.
            Push(input::InputEvent::FocusLost());
            modifierFlags_ = 0;
        } else {
            SyncModifiers(static_cast<uint64>([NSEvent modifierFlags]));
        }
    }

    void SetFullscreen(bool fullscreen) noexcept {
        {
            LockGuard guard(mutex_);
            fullscreen_ = fullscreen;
            repaint_ = true;
        }

        SignalMessages();
    }

    void RequestRepaint() noexcept {
        {
            LockGuard guard(mutex_);
            repaint_ = true;
        }

        SignalMessages();
    }

    // 마우스 이동 하나다(메인 스레드). 포인터를 잠갔으면 잠금 자리의 이동량을, 아니면 client 위치를
    // 낸다. 커서를 가뒀으면 client 밖 이동을 가장자리로 되돌린다.
    void HandleMove(NSEvent* event) noexcept {
        const double scale = PixelScale();
        input::InputEvent move;
        bool push = false;
        bool clampWarp = false;
        float clampX = 0;
        float clampY = 0;
        {
            LockGuard guard(mutex_);
            if (pointerLock_.IsLocked()) {
                const float dx = static_cast<float>([event deltaX] * scale);
                const float dy = static_cast<float>([event deltaY] * scale);
                if (dx != 0.0f || dy != 0.0f) {
                    move = input::InputEvent::MouseMoveRelative(pointerLock_.AnchorX(),
                                                                pointerLock_.AnchorY(), dx, dy);
                    push = true;
                }
            } else {
                const mac::PixelPoint point = PixelsOf(event);
                float x = point.x;
                float y = point.y;
                const IntRect clip =
                    mouseLocked_ && focused_
                        ? MouseLockClip(static_cast<int32>(width_), static_cast<int32>(height_),
                                        mouseLockArea_)
                        : IntRect{};
                if (!clip.IsEmpty()) {
                    const float minX = static_cast<float>(clip.min.x);
                    const float minY = static_cast<float>(clip.min.y);
                    const float maxX = static_cast<float>(clip.max.x - 1);
                    const float maxY = static_cast<float>(clip.max.y - 1);
                    const float cx = x < minX ? minX : (x > maxX ? maxX : x);
                    const float cy = y < minY ? minY : (y > maxY ? maxY : y);
                    if (cx != x || cy != y) {
                        clampWarp = true;
                        clampX = cx;
                        clampY = cy;
                        x = cx;
                        y = cy;
                    }
                }

                pointerLock_.NoteMove(x, y);
                move = input::InputEvent::MouseMove(x, y);
                push = true;
            }
        }

        if (clampWarp) {
            (void)WarpOnMainThread(clampX, clampY);
        }

        if (push) {
            Push(move);
        }
    }

    // 버튼 이벤트의 위치다(메인 스레드). 포인터를 잠갔으면 잠금 자리다.
    mac::PixelPoint ButtonPoint(NSEvent* event) noexcept {
        {
            LockGuard guard(mutex_);
            if (pointerLock_.IsLocked()) {
                return {pointerLock_.AnchorX(), pointerLock_.AnchorY()};
            }
        }

        const mac::PixelPoint point = PixelsOf(event);
        LockGuard guard(mutex_);
        pointerLock_.NoteMove(point.x, point.y);
        return point;
    }

    // 끌기 단계 하나를 큐에 넣는다(메인 스레드). Over는 앞 Over를 덮는다.
    NSDragOperation QueueDrag(OsFileDragPhase phase, id<NSDraggingInfo> info) noexcept {
        NSPasteboard* board = [info draggingPasteboard];
        NSDictionary* options = @{NSPasteboardURLReadingFileURLsOnlyKey : @YES};
        const bool files = [board canReadObjectForClasses:@[ [NSURL class] ] options:options];
        const bool copy = ([info draggingSourceOperationMask] & NSDragOperationCopy) != 0;
        const NSPoint view = [view_ convertPoint:[info draggingLocation] fromView:nil];
        const double scale = PixelScale();
        const IntVec2 point{
            static_cast<int32>(lround(view.x * scale)),
            static_cast<int32>(lround((NSHeight([view_ bounds]) - view.y) * scale))};
        NSArray* paths = nil;
        if (phase == OsFileDragPhase::Drop) {
            NSArray<NSURL*>* urls = [board readObjectsForClasses:@[ [NSURL class] ]
                                                         options:options];
            NSMutableArray* list = [NSMutableArray arrayWithCapacity:[urls count]];
            for (NSURL* url in urls) {
                if ([url path] != nil) {
                    [list addObject:[url path]];
                }
            }

            paths = [list copy];
        }

        bool accepted = false;
        {
            LockGuard guard(mutex_);
            accepted = dragAccepted_;
            if (phase == OsFileDragPhase::Enter) {
                // 처리기가 답하기 전 첫 답은 받을 수 있어 보이는 끌기면 복사다.
                accepted = files && copy && dragHandlersBound_;
                dragAccepted_ = accepted;
            }

            DragRecord* last = dragCount_ != 0 ? &drags_[dragCount_ - 1] : nullptr;
            if (phase == OsFileDragPhase::Over && last != nullptr &&
                last->phase == OsFileDragPhase::Over) {
                last->copy = copy;
                last->point = point;
            } else if (dragCount_ < MaxDragRecords) {
                drags_[dragCount_++] = DragRecord{phase, files, copy, point, paths};
                paths = nil;
            }
        }

        if (paths != nil) {
            // 큐가 찼다 — 놓기를 버린다.
            [paths release];
            accepted = false;
        }

        SignalMessages();
        return accepted ? NSDragOperationCopy : NSDragOperationNone;
    }

    // keyDown이다(메인 스레드). 활성 문맥이 IME를 받으면 입력기에 먼저 넘긴다. 입력기가 키를
    // 썼으면(조합 중이었거나 조합이 생겼고 명령으로 넘기지 않았으면) KeyDown을 내지 않는다
    // (Windows VK_PROCESSKEY와 같다). 아니면 KeyDown과 확정 문자(Text)를 낸다.
    void HandleKeyDown(NSEvent* event) noexcept {
        SyncModifiers(event);
        const input::Key key = mac::KeyFromVirtualKeyCode([event keyCode]);
        // Command·Control 조합(Cmd+C 등)은 문자 입력이 아니다(Windows는 Ctrl 조합이 제어 문자로,
        // Alt 조합은 WM_SYSCHAR로 빠진다).
        const NSEventModifierFlags shortcut =
            NSEventModifierFlagCommand | NSEventModifierFlagControl;
        const bool shortcutKey = ([event modifierFlags] & shortcut) != 0;
        bool useInputMethod = false;
        {
            LockGuard guard(textMutex_);
            useInputMethod = inputMethodAllowed_ && textInput_.AcceptsInputMethod();
        }

        if (!useInputMethod || shortcutKey) {
            if (key != input::Key::None) {
                Push(input::InputEvent::KeyDown(key, [event isARepeat]));
            }

            if (!shortcutKey) {
                PushText([event characters]);
            }

            return;
        }

        const bool hadMarked = markedText_ != nil;
        keyEvent_ = {};
        keyEvent_.active = true;
        (void)[[view_ inputContext] handleEvent:event];
        keyEvent_.active = false;
        const bool consumed =
            !keyEvent_.command && (hadMarked || keyEvent_.markedChanged || markedText_ != nil);
        if (consumed) {
            if (keyEvent_.plain != nil) {
                [keyEvent_.plain release];
                keyEvent_.plain = nil;
            }

            return;
        }

        if (key != input::Key::None) {
            Push(input::InputEvent::KeyDown(key, [event isARepeat]));
        }

        if (keyEvent_.plain != nil) {
            PushText(keyEvent_.plain);
            [keyEvent_.plain release];
            keyEvent_.plain = nil;
        }
    }

    // NSTextInputClient 콜백(메인 스레드)이다.

    void SetMarkedText(NSString* text, NSRange selected) noexcept {
        keyEvent_.markedChanged = true;
        if ([text length] == 0) {
            // 빈 조합은 취소다(지운 뒤 남은 글자가 없다).
            if (markedText_ != nil) {
                ClearMarkedText();
                RecordInputMethod(TextInputRecordKind::End, nil, 0);
            }

            return;
        }

        if (markedText_ != nil) {
            [markedText_ release];
        }

        markedText_ = [text copy];
        markedCursor_ = selected.location == NSNotFound ? [text length] : selected.location;
        RecordInputMethod(TextInputRecordKind::Composition, text,
                          static_cast<uint32>(markedCursor_));
    }

    void InsertText(NSString* text) noexcept {
        if (markedText_ != nil) {
            // 조합 확정이다.
            ClearMarkedText();
            RecordInputMethod(TextInputRecordKind::Commit, text, 0);
            return;
        }

        if (keyEvent_.active && !keyEvent_.markedChanged) {
            // 조합 없는 키 입력이다 — keyDown이 KeyDown 뒤 Text로 낸다.
            if (keyEvent_.plain == nil) {
                keyEvent_.plain = [text mutableCopy];
            } else {
                [keyEvent_.plain appendString:text];
            }

            return;
        }

        // 키 밖 입력(문자 보기·받아쓰기)이나 조합 확정 직후 이어 넣는 글자는 확정 기록 하나다.
        RecordInputMethod(TextInputRecordKind::Commit, text, 0);
    }

    void UnmarkText() noexcept {
        if (markedText_ == nil) {
            return;
        }

        NSString* text = [markedText_ retain];
        ClearMarkedText();
        RecordInputMethod(TextInputRecordKind::Commit, text, 0);
        [text release];
    }

    void NoteCommand() noexcept {
        if (keyEvent_.active) {
            keyEvent_.command = true;
        }
    }

    bool HasMarkedText() const noexcept {
        return markedText_ != nil;
    }

    NSRange MarkedRange() const noexcept {
        return markedText_ != nil ? NSMakeRange(0, [markedText_ length])
                                  : NSMakeRange(NSNotFound, 0);
    }

    NSRange SelectedRange() const noexcept {
        return NSMakeRange(markedText_ != nil ? markedCursor_ : 0, 0);
    }

    // 후보 창 자리다(메인 스레드). 게임 lane이 맞춰 둔 caret 사각형을 화면 좌표로 바꾼다.
    NSRect CaretScreenRect() const noexcept {
        Box2<float> caret;
        bool valid = false;
        {
            LockGuard guard(textMutex_);
            caret = caret_;
            valid = caretValid_;
        }

        if (!valid) {
            const NSRect frame = [window_ frame];
            return NSMakeRect(NSMinX(frame), NSMinY(frame), 0, 0);
        }

        const double scale = PixelScale();
        const NSPoint origin = ClientToScreen(caret.min.x, caret.max.y);
        return NSMakeRect(origin.x, origin.y, (caret.max.x - caret.min.x) / scale,
                          (caret.max.y - caret.min.y) / scale);
    }

    // 커서가 view 안으로 들어왔거나 나갔다(메인 스레드 — tracking area).
    void SetMouseInside(bool inside) noexcept {
        mouseInside_ = inside;
        ApplyCursor();
    }

    // 지금 모양·보임을 OS 커서에 반영한다(메인 스레드). 커서가 view 밖이면 숨김만 푼다.
    void ApplyCursor() noexcept {
        input::MouseCursor shape = input::MouseCursor::Arrow;
        bool hidden = false;
        {
            LockGuard guard(mutex_);
            shape = cursorShape_;
            hidden = cursorHidden_ || pointerLock_.IsLocked();
        }

        if (!mouseInside_) {
            hidden = false;
        }

        if (hidden != hideApplied_) {
            if (hidden) {
                [NSCursor hide];
            } else {
                [NSCursor unhide];
            }

            hideApplied_ = hidden;
        }

        if (!mouseInside_) {
            return;
        }

        NSCursor* custom = customCursors_[static_cast<usize>(shape)];
        if (custom == nil && shape == input::MouseCursor::EyeDropper &&
            !eyeDropperFallbackLogged_) {
            eyeDropperFallbackLogged_ = true;
            Log::Info(LogPlatformWindow, "EyeDropper cursor has no image; using Crosshair");
        }

        [(custom != nil ? custom : SystemCursorFor(shape)) set];
    }

    void SetMinimized(bool minimized) noexcept {
        {
            LockGuard guard(mutex_);
            minimized_ = minimized;
        }

        SignalMessages();
    }

    // point → client 픽셀 배율이다(메인 스레드). DPI 인식 창은 화면 배율, 아니면 1이다.
    double PixelScale() const noexcept {
        return dpiAware_ ? [window_ backingScaleFactor] : 1.0;
    }

    // view 좌표의 마우스 위치를 client 픽셀로 바꾼다.
    mac::PixelPoint PixelsOf(NSEvent* event) noexcept {
        const NSPoint point = [view_ convertPoint:[event locationInWindow] fromView:nil];
        return mac::ViewPointToPixels(point.x, point.y, [view_ bounds].size.height, PixelScale());
    }

    // keyDown의 문자를 Text 이벤트로 넣는다(UTF-16 → code point, 제어 문자·함수 키 제외).
    void PushText(NSString* characters) noexcept {
        const NSUInteger length = [characters length];
        for (NSUInteger index = 0; index < length; ++index) {
            uint32 codePoint = [characters characterAtIndex:index];
            if (codePoint >= HighSurrogateFirst && codePoint <= HighSurrogateLast &&
                index + 1 < length) {
                const uint32 low = [characters characterAtIndex:index + 1];
                if (low >= LowSurrogateFirst && low <= LowSurrogateLast) {
                    codePoint = SurrogateBase +
                                ((codePoint - HighSurrogateFirst) << SurrogateShift) +
                                (low - LowSurrogateFirst);
                    ++index;
                }
            }

            if (mac::IsTextCodePoint(codePoint)) {
                Push(input::InputEvent::Text(codePoint));
            }
        }
    }

private:
    // 끌기 처리기가 있으면 view가 파일 URL 끌기를 받는다(게임 lane → 메인 스레드).
    void UpdateDragRegistration() noexcept {
        const bool bound = dragSession_.HasHandler() || osFileDrop_.IsBound();
        {
            LockGuard guard(mutex_);
            if (bound == dragHandlersBound_) {
                return;
            }

            dragHandlersBound_ = bound;
        }

        PostToMainThread(
            [](void* raw) noexcept {
                auto& self = *static_cast<MacWindow*>(raw);
                bool bound = false;
                {
                    LockGuard guard(self.mutex_);
                    bound = self.dragHandlersBound_;
                }

                if (bound) {
                    [self.view_ registerForDraggedTypes:@[ NSPasteboardTypeFileURL ]];
                } else {
                    [self.view_ unregisterDraggedTypes];
                }
            },
            this);
    }

    // 큐에 쌓인 끌기 단계를 처리기에 보낸다(게임 lane).
    void DispatchFileDrags() noexcept {
        DragRecord records[MaxDragRecords];
        usize count = 0;
        {
            LockGuard guard(mutex_);
            for (; count < dragCount_; ++count) {
                records[count] = drags_[count];
            }

            dragCount_ = 0;
        }

        for (usize index = 0; index < count; ++index) {
            const DragRecord& record = records[index];
            bool accepted = false;
            switch (record.phase) {
            case OsFileDragPhase::Enter:
                accepted = dragSession_.HasHandler()
                               ? dragSession_.Enter(record.files, record.copy, record.point)
                               : record.files && record.copy && osFileDrop_.IsBound();
                break;
            case OsFileDragPhase::Over:
                accepted = dragSession_.HasHandler()
                               ? dragSession_.Over(record.copy, record.point)
                               : record.files && record.copy && osFileDrop_.IsBound();
                break;
            case OsFileDragPhase::Leave:
                dragSession_.Leave();
                break;
            case OsFileDragPhase::Drop:
                DispatchDrop(record);
                break;
            default:
                break;
            }

            if (record.paths != nil) {
                [record.paths release];
            }

            LockGuard guard(mutex_);
            dragAccepted_ = accepted;
        }
    }

    void DispatchDrop(const DragRecord& record) noexcept {
        const bool viaSession = dragSession_.HasHandler();
        if (viaSession && !dragSession_.BeginDrop(record.point)) {
            return;
        }

        Array<String> paths(allocator_);
        bool read = record.paths != nil && [record.paths count] != 0;
        for (NSString* text in record.paths) {
            const char* bytes = [text UTF8String];
            String path(allocator_);
            if (bytes == nullptr ||
                !path.TryAssign(
                    StringView(bytes, [text lengthOfBytesUsingEncoding:NSUTF8StringEncoding])) ||
                !paths.TryPushBack(Move(path))) {
                Log::Warning(LogPlatformWindow, "Dropped file paths could not be stored");
                read = false;
                break;
            }
        }

        if (viaSession) {
            if (read) {
                (void)dragSession_.Drop(record.point, paths.View());
            } else {
                dragSession_.Leave();
            }
        } else if (read && osFileDrop_.IsBound()) {
            osFileDrop_.Execute(record.point, paths.View());
        }
    }

    // 입력기 기록 하나를 넣고 번호를 표지로 싣는다(메인 스레드). 넘치면 OS 조합을 버린다.
    void RecordInputMethod(TextInputRecordKind kind, NSString* text, uint32 cursor) noexcept {
        const NSUInteger length = text != nil ? [text length] : 0;
        TextInputRecordResult result;
        if (length > MaxTextInputCodeUnits) {
            LockGuard guard(textMutex_);
            result = textInput_.RecordOverflow();
        } else {
            unichar units[MaxTextInputCodeUnits];
            if (length != 0) {
                [text getCharacters:units range:NSMakeRange(0, length)];
            }

            LockGuard guard(textMutex_);
            result = textInput_.Record(
                kind, Span<const char16_t>(reinterpret_cast<const char16_t*>(units), length),
                cursor);
        }

        if (result.overflowed) {
            Log::Warning(LogPlatformWindow,
                         "Input method records overflowed; the composition was cancelled");
            ClearMarkedText();
            [[view_ inputContext] discardMarkedText];
        }

        if (result.serial) {
            Push(input::InputEvent::TextInputMethod(*result.serial));
        }
    }

    void ClearMarkedText() noexcept {
        if (markedText_ != nil) {
            [markedText_ release];
            markedText_ = nil;
        }

        markedCursor_ = 0;
    }

    static void CommitCompositionOnMainThread(void* raw) noexcept {
        auto& self = *static_cast<MacWindow*>(raw);
        if (self.markedText_ != nil) {
            self.UnmarkText();
            [[self.view_ inputContext] discardMarkedText];
        }
    }

    static void DiscardCompositionOnMainThread(void* raw) noexcept {
        auto& self = *static_cast<MacWindow*>(raw);
        if (self.markedText_ != nil) {
            self.ClearMarkedText();
            [[self.view_ inputContext] discardMarkedText];
        }
    }

    // 활성 문맥의 caret 사각형을 맞춰 둔다(게임 lane — 문맥 질의는 이 스레드에서만).
    void UpdateCaret(TextInputClient& client) noexcept {
        uint32 begin = 0;
        uint32 length = 0;
        client.GetSelection(begin, length);
        Box2<float> caret;
        const bool valid = client.GetTextBounds(begin, 0, caret);
        LockGuard guard(textMutex_);
        caret_ = caret;
        caretValid_ = valid;
    }

    static void ApplyCursorOnMainThread(void* raw) noexcept {
        static_cast<MacWindow*>(raw)->ApplyCursor();
    }

    static void ApplyPointerLockOnMainThread(void* raw) noexcept {
        static_cast<MacWindow*>(raw)->ApplyPointerLock();
    }

    // 잠금 상태를 OS에 반영한다(메인 스레드). 잠그면 커서를 잠금 자리로 옮기고 마우스와 커서의
    // 연결을 끊는다(이동량만 온다).
    void ApplyPointerLock() noexcept {
        bool locked = false;
        float x = 0;
        float y = 0;
        {
            LockGuard guard(mutex_);
            locked = pointerLock_.IsLocked();
            x = pointerLock_.AnchorX();
            y = pointerLock_.AnchorY();
        }

        if (locked) {
            (void)WarpOnMainThread(x, y);
            CGAssociateMouseAndMouseCursorPosition(false);
            pointerAssociated_ = false;
        } else if (!pointerAssociated_) {
            CGAssociateMouseAndMouseCursorPosition(true);
            pointerAssociated_ = true;
        }

        ApplyCursor();
    }

    // straight alpha RGBA 그림들로 커서를 만든다(메인 스레드). 크기가 다른 그림은 한 NSImage의
    // 표현들로 넣어 화면 배율에 맞는 것을 OS가 고른다.
    bool CreateCursorOnMainThread(input::MouseCursor shape, Span<const WindowIconImage> images,
                                  Vec2 hotspot) noexcept {
        uint32 smallest = images[0].width;
        bool hasStandard = false;
        for (const WindowIconImage& image : images) {
            smallest = image.width < smallest ? image.width : smallest;
            hasStandard = hasStandard || image.width >= static_cast<uint32>(CursorImagePoints);
        }

        const double points = hasStandard ? CursorImagePoints : static_cast<double>(smallest);
        NSImage* picture = [[[NSImage alloc] initWithSize:NSMakeSize(points, points)] autorelease];
        for (const WindowIconImage& image : images) {
            NSBitmapImageRep* rep = [[[NSBitmapImageRep alloc]
                initWithBitmapDataPlanes:nullptr
                              pixelsWide:static_cast<NSInteger>(image.width)
                              pixelsHigh:static_cast<NSInteger>(image.height)
                           bitsPerSample:8
                         samplesPerPixel:4
                                hasAlpha:YES
                                isPlanar:NO
                          colorSpaceName:NSDeviceRGBColorSpace
                            bitmapFormat:NSBitmapFormatAlphaNonpremultiplied
                             bytesPerRow:static_cast<NSInteger>(image.width) * 4
                            bitsPerPixel:32] autorelease];
            if (rep == nil || [rep bitmapData] == nullptr) {
                return false;
            }

            const uint8* source = image.rgba.Data();
            uint8* target = [rep bitmapData];
            for (usize index = 0; index < image.rgba.Size(); ++index) {
                target[index] = source[index];
            }

            [rep setSize:NSMakeSize(points, points * image.height / image.width)];
            [picture addRepresentation:rep];
        }

        const NSSize size = [picture size];
        NSCursor* cursor = [[NSCursor alloc]
            initWithImage:picture
                  hotSpot:NSMakePoint(hotspot.x * size.width, hotspot.y * size.height)];
        if (cursor == nil) {
            return false;
        }

        NSCursor*& slot = customCursors_[static_cast<usize>(shape)];
        if (slot != nil) {
            [slot release];
        }

        slot = cursor;
        ApplyCursor();
        return true;
    }

    // client 픽셀 → Cocoa 화면 point(주 화면 왼쪽 아래 원점, 메인 스레드).
    NSPoint ClientToScreen(float x, float y) const noexcept {
        const double scale = PixelScale();
        const NSPoint view = NSMakePoint(x / scale, NSHeight([view_ bounds]) - y / scale);
        return [window_ convertPointToScreen:[view_ convertPoint:view toView:nil]];
    }

    // Cocoa 화면 point → client 픽셀(메인 스레드).
    IntVec2 ScreenToClient(NSPoint screen) const noexcept {
        const double scale = PixelScale();
        const NSPoint view = [view_ convertPoint:[window_ convertPointFromScreen:screen]
                                        fromView:nil];
        return {static_cast<int32>(lround(view.x * scale)),
                static_cast<int32>(lround((NSHeight([view_ bounds]) - view.y) * scale))};
    }

    // 보이고 앞으로 가져온다(메인 스레드). owner가 있으면 그 위에 늘 있게 자식 창으로
    // 붙인다(owner를 옮기면 함께 옮겨지고 함께 최소화된다). 숨긴 창을 붙이면 AppKit이 보이므로 보일
    // 때 붙인다.
    void ShowOnMainThread() noexcept {
        if (ownerWindow_ != nil && [window_ parentWindow] == nil && [ownerWindow_ isVisible]) {
            [ownerWindow_ addChildWindow:window_ ordered:NSWindowAbove];
        }

        [window_ makeKeyAndOrderFront:nil];
        // macOS 14부터 협조적 활성화다. 터미널에서 띄우면 포커스를 못 얻을 수 있다(Mac 확인 항목).
        if (@available(macOS 14.0, *)) {
            [NSApp activate];
        } else {
            [NSApp activateIgnoringOtherApps:YES];
        }
    }

    void SetInputEnabledOnMainThread(bool enabled) noexcept {
        if (inputEnabled_ == enabled) {
            return;
        }

        inputEnabled_ = enabled;
        [window_ setMovable:enabled];
        if (!enabled) {
            Push(input::InputEvent::FocusLost());
            modifierFlags_ = 0;
        }
    }

    WindowPlacement RestoredPlacementOnMainThread() const noexcept {
        const bool fullscreen = ([window_ styleMask] & NSWindowStyleMaskFullScreen) != 0;
        const bool zoomed = !fullscreen && [window_ isZoomed];
        const bool remembered = (fullscreen || zoomed) && !NSIsEmptyRect(restoredContent_);
        const NSRect content =
            remembered ? restoredContent_ : [window_ contentRectForFrameRect:[window_ frame]];
        const double scale = DesktopScale(dpiAware_);
        return {.desktopPosition = {static_cast<int32>(lround(NSMinX(content) * scale)),
                                    static_cast<int32>(
                                        lround((PrimaryHeight() - NSMaxY(content)) * scale))},
                .size = Vec2(static_cast<float>(NSWidth(content)),
                             static_cast<float>(NSHeight(content))),
                .maximized = zoomed};
    }

    // 왼쪽 위를 그대로 두고 client 크기를 바꾼다. pixels면 size가 client 픽셀이다.
    Result<void> ResizeClient(NSSize size, bool pixels) noexcept {
        struct Request {
            MacWindow* window;
            NSSize size;
            bool pixels;
        } request{this, size, pixels};
        RunOnMainThread(
            [](void* raw) noexcept {
                auto& value = *static_cast<Request*>(raw);
                MacWindow& self = *value.window;
                const double scale = value.pixels ? self.PixelScale() : 1.0;
                NSRect content = [self.window_ contentRectForFrameRect:[self.window_ frame]];
                const double top = NSMaxY(content);
                content.size = NSMakeSize(value.size.width / scale, value.size.height / scale);
                content.origin.y = top - content.size.height;
                self.SetContentOnMainThread(content);
            },
            &request);
        return Result<void>::Success();
    }

    void SetContentOnMainThread(NSRect content) noexcept {
        [window_ setFrame:[window_ frameRectForContentRect:content] display:YES];
        UpdateSize();
    }

    void SetClientAreaOnMainThread(const IntRect& area) noexcept {
        // 배율이 다른 화면으로 옮기면 창의 배율이 바뀐다. 그때 한 번 더 맞춘다.
        constexpr int MaxPasses = 2;
        for (int pass = 0; pass < MaxPasses; ++pass) {
            const double scale = PixelScale();
            const NSPoint top = DesktopToScreen(area.min);
            const IntVec2 size = area.Size();
            const double height = size.y / scale;
            SetContentOnMainThread(NSMakeRect(top.x, top.y - height, size.x / scale, height));
            if (PixelScale() == scale) {
                return;
            }
        }
    }

    // 창 전체를 center 가운데에 놓는다. area보다 크면 줄이고 area 안으로 민다.
    void PlaceInOnMainThread(NSPoint center, NSRect area) noexcept {
        NSRect frame = [window_ frame];
        frame.size.width = fmin(NSWidth(frame), NSWidth(area));
        frame.size.height = fmin(NSHeight(frame), NSHeight(area));
        frame.origin.x = fmin(fmax(center.x - NSWidth(frame) / 2.0, NSMinX(area)),
                              NSMaxX(area) - NSWidth(frame));
        frame.origin.y = fmin(fmax(center.y - NSHeight(frame) / 2.0, NSMinY(area)),
                              NSMaxY(area) - NSHeight(frame));
        [window_ setFrame:frame display:NO];
    }

    void CenterInOnMainThread(NSRect area) noexcept {
        PlaceInOnMainThread(NSMakePoint(NSMidX(area), NSMidY(area)), area);
    }

    // target 가운데에 놓는다. 최소화된 target이면 그 화면 가운데다.
    bool CenterOnOnMainThread(NSWindow* target) noexcept {
        NSScreen* screen = [target screen] != nil ? [target screen] : [NSScreen mainScreen];
        if (screen == nil) {
            return false;
        }

        const NSRect work = [screen visibleFrame];
        const NSRect over = [target isMiniaturized] ? work : [target frame];
        PlaceInOnMainThread(NSMakePoint(NSMidX(over), NSMidY(over)), work);
        return true;
    }

    // 창의 일부라도 보이는 화면이 있는지다.
    bool IsOnAnyScreen() const noexcept {
        for (NSScreen* screen in [NSScreen screens]) {
            if (NSIntersectsRect([screen frame], [window_ frame])) {
                return true;
            }
        }

        return false;
    }

    // WindowDesc 위치를 적용한다(메인 스레드). desktopPosition은 창 전체(또는 client) 좌상단의
    // 데스크톱 좌표다. 위치가 없으면 작업 영역 가운데(centerInWorkArea) 또는 AppKit 기본 가운데다.
    void PlaceOnMainThread(const WindowDesc& desc) noexcept {
        if (desc.useDesktopPosition) {
            const NSPoint top = DesktopToScreen(desc.desktopPosition);
            if (desc.positionClientOrigin) {
                NSRect content = [window_ contentRectForFrameRect:[window_ frame]];
                content.origin = NSMakePoint(top.x, top.y - NSHeight(content));
                [window_ setFrame:[window_ frameRectForContentRect:content] display:NO];
            } else {
                [window_ setFrameTopLeftPoint:top];
            }

            if (!desc.requireOnScreen || IsOnAnyScreen()) {
                return;
            }
        }

        if (desc.centerOnOwner && ownerWindow_ != nil && CenterOnOnMainThread(ownerWindow_)) {
            return;
        }

        NSScreen* screen = [window_ screen] != nil ? [window_ screen] : [NSScreen mainScreen];
        if (desc.centerInWorkArea && screen != nil) {
            CenterInOnMainThread([screen visibleFrame]);
            return;
        }

        [window_ center];
    }

public:
    // 제목 막대·가장자리를 눌렀다(메인 스레드).
    void PushNonClientPressed() noexcept {
        input::InputEvent pressed;
        pressed.type = input::InputEventType::NonClientPressed;
        Push(pressed);
    }

    // 커서가 view 밖으로 나갔다(메인 스레드). 버튼을 누른 채면 뗄 때까지 미룬다(Windows는 capture
    // 동안 WM_MOUSELEAVE를 보내지 않는다).
    void NoteMouseExited() noexcept {
        if ([NSEvent pressedMouseButtons] != 0) {
            pendingLeave_ = true;
            return;
        }

        pendingLeave_ = false;
        PushMouseLeave();
    }

    void NoteMouseEntered() noexcept {
        pendingLeave_ = false;
    }

    // 버튼을 뗐다(메인 스레드). 미룬 나감이 있고 모든 버튼이 떨어졌으며 커서가 밖이면 보낸다.
    void NoteButtonReleased(NSEvent* event) noexcept {
        if (!pendingLeave_) {
            return;
        }

        const NSUInteger others =
            [NSEvent pressedMouseButtons] & ~(static_cast<NSUInteger>(1) << [event buttonNumber]);
        if (others != 0) {
            return;
        }

        pendingLeave_ = false;
        const NSPoint view = [view_ convertPoint:[event locationInWindow] fromView:nil];
        if (!NSPointInRect(view, [view_ bounds])) {
            PushMouseLeave();
        }
    }

    void PushMouseLeave() noexcept {
        input::InputEvent leave;
        leave.type = input::InputEventType::MouseLeave;
        Push(leave);
    }

    // 데스크톱 좌표 → Cocoa 화면 point(메인 스레드).
    NSPoint DesktopToScreen(IntVec2 point) const noexcept {
        const double scale = DesktopScale(dpiAware_);
        return NSMakePoint(point.x / scale, PrimaryHeight() - point.y / scale);
    }

private:
    IntVec2 ClientToDesktopOnMainThread(IntVec2 point) const noexcept {
        const NSPoint screen =
            ClientToScreen(static_cast<float>(point.x), static_cast<float>(point.y));
        const double scale = DesktopScale(dpiAware_);
        return {static_cast<int32>(lround(screen.x * scale)),
                static_cast<int32>(lround((PrimaryHeight() - screen.y) * scale))};
    }

    IntVec2 DesktopToClientOnMainThread(IntVec2 point) const noexcept {
        return ScreenToClient(DesktopToScreen(point));
    }

    // 커서를 client 점으로 옮긴다(메인 스레드). CGWarp 뒤 연결을 다시 맞춰 OS의 이동 억제 시간을
    // 없앤다(포인터 잠금 중이면 끊긴 채 둔다).
    bool WarpOnMainThread(float x, float y) const noexcept {
        const NSPoint screen = ClientToScreen(x, y);
        const CGPoint global = CGPointMake(screen.x, PrimaryHeight() - screen.y);
        if (CGWarpMouseCursorPosition(global) != kCGErrorSuccess) {
            return false;
        }

        if (pointerAssociated_) {
            CGAssociateMouseAndMouseCursorPosition(true);
        }

        return true;
    }

    // client 점이 놓인(가장 가까운) 화면의 작업 영역(메뉴 막대·Dock 제외, 전체 화면이면 화면
    // 전체)을 client 좌표로 낸다(메인 스레드).
    bool WorkAreaOnMainThread(IntVec2 point, IntRect& area) const noexcept {
        const NSPoint screenPoint =
            ClientToScreen(static_cast<float>(point.x), static_cast<float>(point.y));
        NSScreen* best = nil;
        double bestDistance = 0;
        for (NSScreen* screen in [NSScreen screens]) {
            const NSRect frame = [screen frame];
            const double dx = screenPoint.x < NSMinX(frame)   ? NSMinX(frame) - screenPoint.x
                              : screenPoint.x > NSMaxX(frame) ? screenPoint.x - NSMaxX(frame)
                                                              : 0.0;
            const double dy = screenPoint.y < NSMinY(frame)   ? NSMinY(frame) - screenPoint.y
                              : screenPoint.y > NSMaxY(frame) ? screenPoint.y - NSMaxY(frame)
                                                              : 0.0;
            const double distance = dx * dx + dy * dy;
            if (best == nil || distance < bestDistance) {
                best = screen;
                bestDistance = distance;
            }
        }

        if (best == nil) {
            return false;
        }

        bool fullscreen = false;
        {
            LockGuard guard(mutex_);
            fullscreen = fullscreen_;
        }

        const NSRect rect = fullscreen ? [best frame] : [best visibleFrame];
        area = IntRect(ScreenToClient(NSMakePoint(NSMinX(rect), NSMaxY(rect))),
                       ScreenToClient(NSMakePoint(NSMaxX(rect), NSMinY(rect))));
        return true;
    }

    bool CreateOnMainThread(const WindowDesc& desc) noexcept {
        NSString* title = TitleString(desc.title);
        dpiAware_ = AtomicLoad(&highDpiAware) != 0;
        const NSRect content = NSMakeRect(0.0, 0.0, desc.width, desc.height);
        NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable;
        if (desc.minimizable) {
            style |= NSWindowStyleMaskMiniaturizable;
        }

        if (desc.resizable) {
            style |= NSWindowStyleMaskResizable;
        }

        window_ = [[RocksCocoaWindow alloc] initWithContentRect:content
                                                      styleMask:style
                                                        backing:NSBackingStoreBuffered
                                                          defer:NO];
        if (window_ == nil) {
            failedCall = "NSWindow initWithContentRect";
            return false;
        }

        window_->owner = this;
        resizable_ = desc.resizable;
        minimizable_ = desc.minimizable;
        maximizable_ = desc.maximizable;
        ownerWindow_ = desc.owner != nullptr
                           ? static_cast<NSWindow*>(desc.owner->NativeHandle().instance)
                           : nil;
        [window_ setReleasedWhenClosed:NO];
        [window_ setAcceptsMouseMovedEvents:YES];
        [window_ setCollectionBehavior:NSWindowCollectionBehaviorFullScreenPrimary];
        if (desc.minimumWidth != 0 || desc.minimumHeight != 0) {
            [window_ setContentMinSize:NSMakeSize(desc.minimumWidth, desc.minimumHeight)];
        }

        if (title != nil) {
            [window_ setTitle:title];
        }

        view_ = [[RocksCocoaView alloc] initWithFrame:content];
        view_->owner = this;
        // 커서 모양은 cursorUpdate:에서, 들어오고 나감은 mouseEntered·Exited에서 맞춘다.
        NSTrackingArea* tracking = [[NSTrackingArea alloc]
            initWithRect:NSZeroRect
                 options:NSTrackingCursorUpdate | NSTrackingMouseEnteredAndExited |
                         NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect
                   owner:view_
                userInfo:nil];
        [view_ addTrackingArea:tracking];
        [tracking release];
        // wantsLayer는 여기서 켜지 않는다. 그래픽 backend가 CAMetalLayer를 먼저 주고 켜야
        // layer-hosting view가 된다. 먼저 켜면 AppKit이 만든 backing layer를 나중에 바꾸게 되고,
        // 그때는 drawable을 present해도 창에 보이지 않는다.
        [window_ setContentView:view_];
        delegate_ = [[RocksCocoaWindowDelegate alloc] init];
        delegate_->owner = this;
        [window_ setDelegate:delegate_];
        [window_ makeFirstResponder:view_];
        PlaceOnMainThread(desc);
        if (desc.initiallyMaximized && desc.resizable && desc.maximizable) {
            NoteRestoredContent();
            [window_ zoom:nil];
        }

        [[NSNotificationCenter defaultCenter]
            addObserver:delegate_
               selector:@selector(screensDidChange:)
                   name:NSApplicationDidChangeScreenParametersNotification
                 object:nil];
        UpdateMonitors();
        // Command를 누른 채 뗀 키의 keyUp은 NSApplication이 view로 보내지 않는다. 그대로면 키가
        // 눌린 채 남으므로 앱 local monitor가 이 창의 그런 keyUp을 view로 넘긴다(5.2절).
        RocksCocoaView* view = view_;
        NSWindow* window = window_;
        keyUpMonitor_ = [NSEvent
            addLocalMonitorForEventsMatchingMask:NSEventMaskKeyUp
                                         handler:^NSEvent*(NSEvent* event) {
                                           if (([event modifierFlags] &
                                                NSEventModifierFlagCommand) != 0 &&
                                               [event window] == window && view->owner != nullptr &&
                                               view->owner->IsInputEnabled()) {
                                               [view keyUp:event];
                                           }

                                           return event;
                                         }];
        [keyUpMonitor_ retain];
        UpdateSize();
        {
            LockGuard guard(mutex_);
            resized_ = false;
            dpiChanged_ = false;
            shown_ = desc.visible;
        }

        if (desc.visible) {
            ShowOnMainThread();
        }

        return true;
    }

    static void DestroyOnMainThread(void* raw) noexcept {
        auto& self = *static_cast<MacWindow*>(raw);
        if (self.hideApplied_) {
            [NSCursor unhide];
            self.hideApplied_ = false;
        }

        if (!self.pointerAssociated_) {
            CGAssociateMouseAndMouseCursorPosition(true);
            self.pointerAssociated_ = true;
        }

        if (self.attentionRequest_ != 0) {
            [NSApp cancelUserAttentionRequest:self.attentionRequest_];
            self.attentionRequest_ = 0;
        }

        self.ClearMarkedText();
        for (NSCursor*& cursor : self.customCursors_) {
            if (cursor != nil) {
                [cursor release];
                cursor = nil;
            }
        }

        if (self.keyUpMonitor_ != nil) {
            [NSEvent removeMonitor:self.keyUpMonitor_];
            [self.keyUpMonitor_ release];
            self.keyUpMonitor_ = nil;
        }

        if (self.window_ != nil) {
            self.window_->owner = nullptr;
            [[self.window_ parentWindow] removeChildWindow:self.window_];
            [self.window_ setDelegate:nil];
            [self.window_ orderOut:nil];
            [self.window_ close];
        }

        if (self.view_ != nil) {
            self.view_->owner = nullptr;
            [self.view_ release];
            self.view_ = nil;
        }

        if (self.delegate_ != nil) {
            self.delegate_->owner = nullptr;
            [[NSNotificationCenter defaultCenter] removeObserver:self.delegate_];
            [self.delegate_ release];
            self.delegate_ = nil;
        }

        if (self.window_ != nil) {
            [self.window_ release];
            self.window_ = nil;
        }
    }

public:
    // 실패한 Cocoa 호출 이름이다(Window::Create가 report로 옮긴다).
    const char* failedCall = nullptr;

private:
    // 큐가 차서 넣지 못한 사건이 IME 마커면 가장 나중 번호를 기억한다. 다음 TakeEvents가 넣는다.
    // 버리면 확정한 글자가 다음 IME 메시지까지 들어가지 않는다(Docs/Design/UiToolkit 19.2절).
    // mutex_를 쥐고 부른다.
    void KeepMarker(const input::InputEvent& event) noexcept {
        if (event.type == input::InputEventType::TextInputMethod &&
            (!missedMarker_ ||
             input::IsTextInputRecordAtOrBefore(*missedMarker_, event.textInputRecord))) {
            missedMarker_ = event.textInputRecord;
        }
    }

    // 창 상태와 이벤트 큐를 지킨다(메인 스레드가 쓰고 게임 스레드가 읽는다).
    mutable Mutex mutex_;
    input::InputEvent pending_[PendingEventCapacity];
    usize pendingCount_ = 0;
    bool overflowed_ = false;
    // 큐가 차서 넣지 못한 IME 마커 번호다.
    Optional<uint32> missedMarker_;
    bool closeRequested_ = false;
    bool resized_ = false;
    bool focused_ = false;
    bool minimized_ = false;
    uint32 width_ = 0;
    uint32 height_ = 0;
    float dpiScale_ = 1.0f;
    bool dpiChanged_ = false;
    bool maximized_ = false;
    bool fullscreen_ = false;
    bool repaint_ = false;
    bool shown_ = false;
    uint32 monitorCount_ = 1;
    uint32 monitorIndex_ = 0;
    input::MouseCursor cursorShape_ = input::MouseCursor::Arrow;
    bool cursorHidden_ = false;
    bool mouseLocked_ = false;
    // SetMouseLockArea 값이다(빈 사각형은 client 전체 — mutex_로 지킨다).
    IntRect mouseLockArea_{};
    PointerLock pointerLock_;
    // 만들 때 정하고 그 뒤 바뀌지 않는다.
    bool dpiAware_ = false;
    bool resizable_ = true;
    bool minimizable_ = true;
    bool maximizable_ = true;
    Allocator& allocator_;
    // 끌기 단계 큐다(mutex_ — 메인 스레드가 넣고 게임 lane이 뺀다).
    static constexpr usize MaxDragRecords = 16;
    struct DragRecord {
        OsFileDragPhase phase = OsFileDragPhase::Leave;
        bool files = false;
        bool copy = false;
        IntVec2 point{};
        NSArray* paths = nil;
    };
    DragRecord drags_[MaxDragRecords];
    usize dragCount_ = 0;
    bool dragAccepted_ = false;
    bool dragHandlersBound_ = false;
    // 게임 lane만 만진다.
    OsFileDragSession dragSession_;
    OsFileDropHandler osFileDrop_;
    // 텍스트 입력 세션과 caret이다(textMutex_ — 메인 스레드 기록, 게임 lane 적용). 잠금 순서:
    // textMutex_ → mutex_(Push).
    mutable Mutex textMutex_;
    TextInputSession textInput_;
    bool inputMethodAllowed_ = false;
    Box2<float> caret_;
    bool caretValid_ = false;
    // 메인 스레드만 만진다.
    struct KeyEventState {
        bool active = false;
        bool markedChanged = false;
        bool command = false;
        NSMutableString* plain = nil;
    };
    KeyEventState keyEvent_;
    NSString* markedText_ = nil;
    NSUInteger markedCursor_ = 0;
    NSCursor* customCursors_[MouseCursorCount] = {};
    bool mouseInside_ = false;
    bool hideApplied_ = false;
    bool pointerAssociated_ = true;
    bool eyeDropperFallbackLogged_ = false;
    NSInteger attentionRequest_ = 0;
    bool inputEnabled_ = true;
    // 최대화·전체 화면 전의 client 사각형(Cocoa 화면 point)이다. 비었으면 기억한 적이 없다.
    NSRect restoredContent_ = NSZeroRect;
    // owner 창이다. 이 창보다 오래 산다(WindowDesc::owner 계약 — retain하지 않는다).
    NSWindow* ownerWindow_ = nil;
    RocksCocoaWindow* window_ = nil;
    RocksCocoaView* view_ = nil;
    RocksCocoaWindowDelegate* delegate_ = nil;
    // 버튼을 누른 채 view 밖으로 나갔다 — 뗄 때 밖이면 MouseLeave를 보낸다(메인 스레드).
    bool pendingLeave_ = false;
    // 마지막으로 큐에 알린 장치 modifier 비트다(메인 스레드).
    uint64 modifierFlags_ = 0;
    id keyUpMonitor_ = nil;
};

Result<UniquePtr<Window>> Window::Create(Allocator& allocator, const WindowDesc& desc,
                                         WindowCreateReport* report) noexcept {
    auto fail = [report](ErrorCode error, const char* call) noexcept {
        if (report != nullptr) {
            *report = WindowCreateReport{};
            report->code = error;
            usize length = 0;
            while (call != nullptr && call[length] != '\0' && length + 1 < sizeof(report->call)) {
                report->call[length] = call[length];
                ++length;
            }

            report->truncated = call != nullptr && call[length] != '\0';
        }

        return Result<UniquePtr<Window>>::Failure(error);
    };

    if (!AreWindowSizesValid(desc) || !desc.title.IsValidUtf8() ||
        !AreWindowIconsValid(desc.icons)) {
        return fail(ErrorCode::InvalidArgument, nullptr);
    }

    // 직접 그린 테두리(Custom)는 Windows만 지원한다.
    if (!SupportsFrame(desc.frame)) {
        return fail(ErrorCode::Unsupported, nullptr);
    }

    // Cocoa 창은 메인 스레드 호스트(RunMainThreadHost)가 run loop를 도는 프로세스에서만
    // 만든다.
    if (!mac::IsCocoaHostRunning()) {
        return fail(ErrorCode::Unsupported, nullptr);
    }

    auto created = UniquePtr<MacWindow>::TryMake(allocator, allocator);
    if (!created) {
        return fail(created.Error(), nullptr);
    }

    auto opened = created.Value()->Create(desc);
    if (!opened) {
        return fail(opened.Error(), created.Value()->failedCall);
    }

    if (report != nullptr) {
        *report = WindowCreateReport{};
    }

    return Result<UniquePtr<Window>>::Success(UniquePtr<Window>(Move(created.Value())));
}

DesktopSessionState QueryDesktopSessionState() noexcept {
    return DesktopSessionState::Unknown;
}

Result<bool> QueryDesktopSessionLocked() noexcept {
    return Result<bool>::Failure(ErrorCode::Unsupported);
}

bool Window::SupportsFrame(WindowFrame frame) noexcept {
    return frame == WindowFrame::System;
}

namespace {

// 데스크톱 위를 따라다니는 끌기 그림 창이다(Windows 레이어 창과 같은 계약). 마우스를 통과시키고
// 활성화되지 않으므로 입력·포커스는 원래 창에 남는다. 창은 메인 스레드에서만 만진다.
class MacDragImage final : public DragImage {
public:
    ~MacDragImage() override {
        RunOnMainThread(
            [](void* raw) noexcept {
                auto& self = *static_cast<MacDragImage*>(raw);
                if (self.window_ != nil) {
                    [self.window_ orderOut:nil];
                    [self.window_ release];
                    self.window_ = nil;
                }
            },
            this);
    }

    bool Initialize(IntVec2 position, IntVec2 size, Span<const uint8> rgba,
                    uint8 opacity) noexcept {
        position_ = position;
        size_ = size;
        rgba_ = rgba;
        opacity_ = opacity;
        RunOnMainThread(
            [](void* raw) noexcept { static_cast<MacDragImage*>(raw)->CreateOnMainThread(); },
            this);
        rgba_ = {};
        return window_ != nil;
    }

    void MoveTo(IntVec2 position) noexcept override {
        position_ = position;
        RunOnMainThread(
            [](void* raw) noexcept {
                auto& self = *static_cast<MacDragImage*>(raw);
                if (self.window_ != nil) {
                    [self.window_ setFrame:self.FrameAt(self.position_) display:NO];
                }
            },
            this);
    }

private:
    // 데스크톱 픽셀 사각형 → Cocoa 화면 사각형이다(창 좌표와 같은 배율 — DesktopScale).
    NSRect FrameAt(IntVec2 position) const noexcept {
        const double scale = DesktopScale(AtomicLoad(&highDpiAware) != 0);
        const double width = size_.x / scale;
        const double height = size_.y / scale;
        return NSMakeRect(position.x / scale, PrimaryHeight() - position.y / scale - height, width,
                          height);
    }

    void CreateOnMainThread() noexcept {
        // 알파는 Windows와 같이 무시하고 창 전체 불투명도(opacity)만 쓴다.
        CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CFDataRef data = CFDataCreate(nullptr, rgba_.Data(), static_cast<CFIndex>(rgba_.Size()));
        CGDataProviderRef provider =
            data != nullptr ? CGDataProviderCreateWithCFData(data) : nullptr;
        CGImageRef image =
            provider != nullptr && space != nullptr
                ? CGImageCreate(static_cast<size_t>(size_.x), static_cast<size_t>(size_.y), 8, 32,
                                static_cast<size_t>(size_.x) * 4, space,
                                static_cast<CGBitmapInfo>(kCGImageAlphaNoneSkipLast), provider,
                                nullptr, false, kCGRenderingIntentDefault)
                : nullptr;
        if (provider != nullptr) {
            CGDataProviderRelease(provider);
        }

        if (data != nullptr) {
            CFRelease(data);
        }

        if (space != nullptr) {
            CGColorSpaceRelease(space);
        }

        if (image == nullptr) {
            Log::Warning(LogPlatformWindow, "The drag image could not be created");
            return;
        }

        const NSRect frame = FrameAt(position_);
        NSWindow* window = [[NSWindow alloc] initWithContentRect:frame
                                                       styleMask:NSWindowStyleMaskBorderless
                                                         backing:NSBackingStoreBuffered
                                                           defer:NO];
        if (window == nil) {
            CGImageRelease(image);
            return;
        }

        [window setReleasedWhenClosed:NO];
        [window setOpaque:NO];
        [window setBackgroundColor:[NSColor clearColor]];
        [window setHasShadow:NO];
        [window setIgnoresMouseEvents:YES];
        [window setLevel:NSPopUpMenuWindowLevel];
        [window setAlphaValue:opacity_ / 255.0];
        [window setCollectionBehavior:NSWindowCollectionBehaviorCanJoinAllSpaces |
                                      NSWindowCollectionBehaviorTransient |
                                      NSWindowCollectionBehaviorIgnoresCycle];
        NSView* content = [window contentView];
        [content setWantsLayer:YES];
        [[content layer] setContents:(__bridge id)image];
        [[content layer] setContentsGravity:kCAGravityResize];
        CGImageRelease(image);
        [window orderFrontRegardless];
        window_ = window;
    }

    NSWindow* window_ = nil;
    IntVec2 position_{};
    IntVec2 size_{};
    Span<const uint8> rgba_{};
    uint8 opacity_ = 255;
};

} // namespace

Result<UniquePtr<DragImage>> DragImage::Create(Allocator& allocator, const Window& owner,
                                               IntVec2 position, IntVec2 size,
                                               Span<const uint8> rgba, uint8 opacity) noexcept {
    (void)owner;
    if (size.x <= 0 || size.y <= 0 || uint64(size.x) * uint64(size.y) * 4 != rgba.Size()) {
        return Result<UniquePtr<DragImage>>::Failure(ErrorCode::InvalidArgument);
    }

    auto image = UniquePtr<MacDragImage>::TryMake(allocator);
    if (!image) {
        return Result<UniquePtr<DragImage>>::Failure(image.Error());
    }

    if (!image.Value()->Initialize(position, size, rgba, opacity)) {
        return Result<UniquePtr<DragImage>>::Failure(ErrorCode::DependencyFailed);
    }

    return Result<UniquePtr<DragImage>>::Success(UniquePtr<DragImage>(Move(image.Value())));
}

// macOS는 Retina 배율을 OS가 늘 알려 준다(backingScaleFactor). 켜면 이후 만드는 창이 그 배율을
// DpiScale로 알린다(Windows per-monitor DPI 인식과 같은 계약).
bool EnableHighDpiAwareness() noexcept {
    AtomicStore(&highDpiAware, uint32{1});
    return true;
}

// 다른 스레드가 보낸 메시지를 기다리는 Win32 개념이 없다.
void PumpSentMessages() noexcept {
}

// Cocoa 이벤트는 메인 스레드 run loop가 받아 창 큐에 넣으므로 게임 lane이 펌프할 OS 메시지가 없다.
// 대신 게임 스레드의 프레임 autorelease pool을 여기서 비운다(루프마다 한 번 부른다).
void PumpMessages() noexcept {
    mac::CycleFrameAutoreleasePool();
}

void WaitForMessages(uint32 milliseconds) noexcept {
    LockGuard guard(messageGate);
    if (messageSignals == consumedSignals) {
        (void)messageSignal.Wait(messageGate, milliseconds);
    }

    consumedSignals = messageSignals;
}

bool HasPendingWindowEvents() noexcept {
    LockGuard guard(messageGate);
    return messageSignals != consumedSignals;
}

void WakeMessageWait() noexcept {
    SignalMessages();
}

} // namespace rocks::platform

@implementation RocksCocoaView

- (BOOL)acceptsFirstResponder {
    return YES;
}

- (BOOL)acceptsFirstMouse:(NSEvent*)event {
    (void)event;
    return YES;
}

// super를 부르지 않는다(처리하지 않은 키의 경고음을 막는다).
- (void)keyDown:(NSEvent*)event {
    if (owner != nullptr) {
        owner->HandleKeyDown(event);
    }
}

// --- NSDraggingDestination(OS 파일 끌어 놓기) ---

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    return owner != nullptr ? owner->QueueDrag(rocks::platform::OsFileDragPhase::Enter, sender)
                            : NSDragOperationNone;
}

- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)sender {
    return owner != nullptr ? owner->QueueDrag(rocks::platform::OsFileDragPhase::Over, sender)
                            : NSDragOperationNone;
}

- (void)draggingExited:(id<NSDraggingInfo>)sender {
    if (owner != nullptr) {
        (void)owner->QueueDrag(rocks::platform::OsFileDragPhase::Leave, sender);
    }
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    return owner != nullptr &&
           owner->QueueDrag(rocks::platform::OsFileDragPhase::Drop, sender) != NSDragOperationNone;
}

// --- NSTextInputClient(입력기) ---

- (void)insertText:(id)string replacementRange:(NSRange)replacementRange {
    (void)replacementRange;
    if (owner != nullptr) {
        NSString* text =
            [string isKindOfClass:[NSAttributedString class]] ? [string string] : string;
        owner->InsertText(text);
    }
}

- (void)setMarkedText:(id)string
        selectedRange:(NSRange)selectedRange
     replacementRange:(NSRange)replacementRange {
    (void)replacementRange;
    if (owner != nullptr) {
        NSString* text =
            [string isKindOfClass:[NSAttributedString class]] ? [string string] : string;
        owner->SetMarkedText(text, selectedRange);
    }
}

- (void)unmarkText {
    if (owner != nullptr) {
        owner->UnmarkText();
    }
}

// 입력기가 처리하지 않은 키(지우기·화살표·Enter)다. KeyDown으로 UI에 간다.
- (void)doCommandBySelector:(SEL)selector {
    (void)selector;
    if (owner != nullptr) {
        owner->NoteCommand();
    }
}

- (BOOL)hasMarkedText {
    return owner != nullptr && owner->HasMarkedText();
}

- (NSRange)markedRange {
    return owner != nullptr ? owner->MarkedRange() : NSMakeRange(NSNotFound, 0);
}

- (NSRange)selectedRange {
    return owner != nullptr ? owner->SelectedRange() : NSMakeRange(0, 0);
}

- (NSArray<NSAttributedStringKey>*)validAttributesForMarkedText {
    return @[];
}

// 문맥 글자는 게임 lane만 읽으므로 입력기에 문서 글자를 주지 않는다(조합·확정은 그대로 된다).
- (NSAttributedString*)attributedSubstringForProposedRange:(NSRange)range
                                               actualRange:(NSRangePointer)actualRange {
    (void)range;
    (void)actualRange;
    return nil;
}

- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(NSRangePointer)actualRange {
    (void)range;
    (void)actualRange;
    return owner != nullptr ? owner->CaretScreenRect() : NSZeroRect;
}

- (NSUInteger)characterIndexForPoint:(NSPoint)point {
    (void)point;
    return NSNotFound;
}

- (void)keyUp:(NSEvent*)event {
    if (owner == nullptr) {
        return;
    }

    owner->SyncModifiers(event);
    const rocks::input::Key key = rocks::platform::mac::KeyFromVirtualKeyCode([event keyCode]);
    if (key != rocks::input::Key::None) {
        owner->Push(rocks::input::InputEvent::KeyUp(key));
    }
}

- (void)flagsChanged:(NSEvent*)event {
    if (owner == nullptr) {
        return;
    }

    // Shift·Control·Option·Command는 상태 비교로, CapsLock은 토글 누름으로 알린다.
    owner->SyncModifiers(event);
    rocks::input::InputEvent events[rocks::platform::mac::MaxModifierEvents];
    const rocks::uint32 count = rocks::platform::mac::ModifierEvents(
        [event keyCode], static_cast<rocks::uint64>([event modifierFlags]), events);
    if (count == rocks::platform::mac::MaxModifierEvents) {
        for (rocks::uint32 index = 0; index < count; ++index) {
            owner->Push(events[index]);
        }
    }
}

- (void)pushButton:(NSEvent*)event down:(bool)down {
    if (owner == nullptr) {
        return;
    }

    rocks::input::MouseButton button = rocks::input::MouseButton::Left;
    if (!rocks::platform::mac::MouseButtonFromNumber([event buttonNumber], button)) {
        return;
    }

    owner->SyncModifiers(event);
    const rocks::platform::mac::PixelPoint point = owner->ButtonPoint(event);
    owner->Push(rocks::input::InputEvent::MouseMove(point.x, point.y));
    if (down) {
        // Windows와 같이 왼쪽 버튼의 짝수 번째 연속 누름만 두 번 누르기다(WM_LBUTTONDBLCLK).
        const NSInteger clicks = [event clickCount];
        const rocks::uint8 count =
            button == rocks::input::MouseButton::Left && clicks >= 2 && clicks % 2 == 0 ? 2 : 1;
        owner->Push(rocks::input::InputEvent::MouseDown(button, point.x, point.y, count));
    } else {
        owner->Push(rocks::input::InputEvent::MouseUp(button, point.x, point.y));
        owner->NoteButtonReleased(event);
    }
}

- (void)pushMove:(NSEvent*)event {
    if (owner == nullptr) {
        return;
    }

    owner->SyncModifiers(event);
    owner->HandleMove(event);
}

- (void)cursorUpdate:(NSEvent*)event {
    (void)event;
    if (owner != nullptr) {
        owner->SetMouseInside(true);
    }
}

- (void)mouseEntered:(NSEvent*)event {
    (void)event;
    if (owner != nullptr) {
        owner->NoteMouseEntered();
        owner->SetMouseInside(true);
    }
}

- (void)mouseExited:(NSEvent*)event {
    (void)event;
    if (owner != nullptr) {
        owner->SetMouseInside(false);
        owner->NoteMouseExited();
    }
}

- (void)mouseDown:(NSEvent*)event {
    [self pushButton:event down:true];
}

- (void)mouseUp:(NSEvent*)event {
    [self pushButton:event down:false];
}

- (void)rightMouseDown:(NSEvent*)event {
    [self pushButton:event down:true];
}

- (void)rightMouseUp:(NSEvent*)event {
    [self pushButton:event down:false];
}

- (void)otherMouseDown:(NSEvent*)event {
    [self pushButton:event down:true];
}

- (void)otherMouseUp:(NSEvent*)event {
    [self pushButton:event down:false];
}

- (void)mouseMoved:(NSEvent*)event {
    [self pushMove:event];
}

- (void)mouseDragged:(NSEvent*)event {
    [self pushMove:event];
}

- (void)rightMouseDragged:(NSEvent*)event {
    [self pushMove:event];
}

- (void)otherMouseDragged:(NSEvent*)event {
    [self pushMove:event];
}

// UE와 같이 deltaY(Shift면 deltaX)를 휠 값으로 쓴다. 트랙패드 스크롤도 같은 값이다(MD6).
- (void)scrollWheel:(NSEvent*)event {
    if (owner == nullptr) {
        return;
    }

    const bool shift = ([event modifierFlags] & NSEventModifierFlagShift) != 0;
    const double delta = shift ? [event deltaX] : [event deltaY];
    owner->SyncModifiers(event);
    if (delta != 0.0) {
        const rocks::platform::mac::PixelPoint point = owner->ButtonPoint(event);
        owner->Push(
            rocks::input::InputEvent::MouseWheel(static_cast<float>(delta), point.x, point.y));
    }
}

@end

namespace {

// 입력을 끈 창이 버리는 이벤트다(SetInputEnabled). 제목 막대 버튼도 이 이벤트로 눌린다. 창
// 이동·활성 같은 AppKit 내부 이벤트는 넘긴다.
bool IsInputEventType(NSEventType type) noexcept {
    constexpr NSEventMask InputEvents =
        NSEventMaskLeftMouseDown | NSEventMaskLeftMouseUp | NSEventMaskLeftMouseDragged |
        NSEventMaskRightMouseDown | NSEventMaskRightMouseUp | NSEventMaskRightMouseDragged |
        NSEventMaskOtherMouseDown | NSEventMaskOtherMouseUp | NSEventMaskOtherMouseDragged |
        NSEventMaskMouseMoved | NSEventMaskScrollWheel | NSEventMaskKeyDown | NSEventMaskKeyUp |
        NSEventMaskFlagsChanged;
    return (NSEventMaskFromType(type) & InputEvents) != 0;
}

} // namespace

@implementation RocksCocoaWindow

- (void)sendEvent:(NSEvent*)event {
    const NSEventType type = [event type];
    if (owner != nullptr && !owner->IsInputEnabled() && IsInputEventType(type)) {
        return;
    }

    if (owner != nullptr &&
        (type == NSEventTypeLeftMouseDown || type == NSEventTypeRightMouseDown)) {
        NSView* content = [self contentView];
        const NSPoint point = [content convertPoint:[event locationInWindow] fromView:nil];
        if (content == nil || !NSPointInRect(point, [content bounds])) {
            owner->PushNonClientPressed();
        }
    }

    [super sendEvent:event];
}

@end

@implementation RocksCocoaWindowDelegate

// 가장자리 끌기로 크기 조절을 시작했다(Windows WM_ENTERSIZEMOVE와 같이 메뉴·툴팁을 닫는다).
- (void)windowWillStartLiveResize:(NSNotification*)notification {
    (void)notification;
    if (owner != nullptr) {
        owner->PushNonClientPressed();
    }
}

// 닫기 버튼은 창을 파괴하지 않고 닫기 요청만 세운다(Windows와 같은 계약).
- (BOOL)windowShouldClose:(NSWindow*)sender {
    (void)sender;
    if (owner != nullptr) {
        owner->RequestClose();
    }

    return NO;
}

- (void)windowDidResize:(NSNotification*)notification {
    (void)notification;
    if (owner != nullptr) {
        owner->UpdateSize();
    }
}

- (void)windowDidChangeBackingProperties:(NSNotification*)notification {
    (void)notification;
    if (owner != nullptr) {
        owner->UpdateSize();
        owner->RequestRepaint();
    }
}

- (void)windowDidChangeScreen:(NSNotification*)notification {
    (void)notification;
    if (owner != nullptr) {
        owner->UpdateMonitors();
    }
}

- (void)screensDidChange:(NSNotification*)notification {
    (void)notification;
    if (owner != nullptr) {
        owner->UpdateMonitors();
    }
}

- (BOOL)windowShouldZoom:(NSWindow*)window toFrame:(NSRect)newFrame {
    (void)window;
    (void)newFrame;
    if (owner != nullptr) {
        owner->NoteRestoredContent();
    }

    return YES;
}

- (void)windowWillEnterFullScreen:(NSNotification*)notification {
    (void)notification;
    if (owner != nullptr) {
        owner->NoteRestoredContent();
    }
}

- (void)windowDidEnterFullScreen:(NSNotification*)notification {
    (void)notification;
    if (owner != nullptr) {
        owner->SetFullscreen(true);
    }
}

- (void)windowDidExitFullScreen:(NSNotification*)notification {
    (void)notification;
    if (owner != nullptr) {
        owner->SetFullscreen(false);
    }
}

- (void)windowDidBecomeKey:(NSNotification*)notification {
    (void)notification;
    if (owner != nullptr) {
        owner->SetFocus(true);
    }
}

- (void)windowDidResignKey:(NSNotification*)notification {
    (void)notification;
    if (owner != nullptr) {
        owner->SetFocus(false);
    }
}

- (void)windowDidMiniaturize:(NSNotification*)notification {
    (void)notification;
    if (owner != nullptr) {
        owner->SetMinimized(true);
    }
}

- (void)windowDidDeminiaturize:(NSNotification*)notification {
    (void)notification;
    if (owner != nullptr) {
        owner->SetMinimized(false);
        owner->RequestRepaint();
    }
}

@end

namespace rocks::platform::mac {

void RequestCloseAllWindows() noexcept {
    for (NSWindow* window in [NSApp windows]) {
        id delegate = [window delegate];
        if ([delegate isKindOfClass:[RocksCocoaWindowDelegate class]]) {
            RocksCocoaWindowDelegate* rocksDelegate = delegate;
            if (rocksDelegate->owner != nullptr) {
                rocksDelegate->owner->RequestClose();
            }
        }
    }
}

} // namespace rocks::platform::mac
