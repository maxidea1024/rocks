#include "IOSMainThread.h"

#include "../Common/IosInputMapping.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Input/TouchIndexAllocator.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <PlatformWindow/ScreenPixel.h>
#include <PlatformWindow/Window.h>

// AssertMacros.h의 소문자 매크로(check·verify·require)를 만들지 않게 한다(UE와 같다).
#define __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES 0
#include <QuartzCore/CAMetalLayer.h>
#include <UIKit/UIKit.h>
#undef __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES

namespace rocks::platform {
class IOSWindow;
} // namespace rocks::platform

// 내용 view다(Docs/Design/IosPlatform.ko.md 6.1절, UE FIOSView). layer가 CAMetalLayer이고
// 터치·하드웨어 키를 창에 넘긴다.
@interface RocksMetalView : UIView {
@public
    rocks::platform::IOSWindow* owner;
}
@end

// 전체 화면 view controller다. 상태 막대를 숨기고 홈 표시기를 자동으로 숨기며 모든 방향을 받는다.
@interface RocksViewController : UIViewController {
@public
    rocks::platform::IOSWindow* owner;
}
@end

namespace rocks::platform {

namespace {

inline constexpr LogCategory LogIosWindow{"Platform.Window"};

// 메인 스레드가 게임 스레드 펌프 전까지 모아 두는 이벤트 수다. 넘치면 새 이벤트를 버리고 다음 펌프
// 끝에 FocusLost를 넣는다(macOS·Android와 같은 복구).
constexpr usize PendingEventCapacity = 1024;

// scene 연결을 기다리는 시간이다(Docs/Design/IosPlatform.ko.md 5절).
constexpr uint32 SceneConnectTimeoutMilliseconds = 10000;

// 백그라운드 GPU gate의 제한 시간이다(6.2절). OS가 sceneDidEnterBackground:에 주는 시간이 몇
// 초뿐이라 Android(4초)보다 짧다.
constexpr uint32 BackgroundGpuIdleTimeoutMilliseconds = 2000;

// 펌프 수준 대기의 신호다(Android 창과 같은 모양). 메인 스레드가 상태를 바꾸면 올리고, 게임
// 스레드의 WaitForMessages가 지난 대기 뒤 신호가 없을 때만 기다린다.
Mutex messageGate;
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

// 프로세스의 창은 하나다(전체 화면 scene 창 — 6.1절).
uint32 windowCreated = 0;

} // namespace

class IOSWindow final : public Window, public ios::SceneListener {
public:
    IOSWindow() noexcept = default;

    ~IOSWindow() override {
        // 메인 스레드가 백그라운드 gate에서 기다리고 있으면 먼저 푼다(교착 방지).
        AtomicStore(&closing_, uint32{1});
        surfaceReleased_.Signal();
        RunOnMainThread(&DestroyOnMainThread, this);
        AtomicStore(&windowCreated, uint32{0});
    }

    // 메인 스레드에서 UIWindow·view controller·내용 view를 만든다.
    Result<void> Start(void* scene) noexcept {
        scene_ = scene;
        RunOnMainThread(&CreateOnMainThread, this);
        if (view_ == nil) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        return Result<void>::Success();
    }

    // --- Window(게임 스레드) ---

    void TakeEvents(input::InputQueue& queue) noexcept override {
        ios::CycleFrameAutoreleasePool();
        LockGuard guard(mutex_);
        for (usize index = 0; index < pendingCount_; ++index) {
            (void)queue.Push(pending_[index]);
        }

        pendingCount_ = 0;
        if (overflowed_) {
            (void)queue.Push(input::InputEvent::FocusLost());
            overflowed_ = false;
        }

        touches_.EndFrame();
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

    float DpiScale() const noexcept override {
        LockGuard guard(mutex_);
        return scale_;
    }

    bool HasFocus() const noexcept override {
        LockGuard guard(mutex_);
        return focused_;
    }

    // 백그라운드 동안은 최소화와 같다(present를 건너뛴다 — 6.2절).
    bool IsMinimized() const noexcept override {
        LockGuard guard(mutex_);
        return background_;
    }

    bool IsActive() const noexcept override {
        return HasFocus();
    }

    NativeWindowHandle NativeHandle() const noexcept override {
        NativeWindowHandle handle;
        handle.window = view_;
        handle.instance = window_;
        return handle;
    }

    // 전체 화면 앱 창이라 제목이 없다(앱 전환기 이름은 CFBundleName이다).
    Result<void> SetTitle(StringView title) noexcept override {
        return title.IsValidUtf8() ? Result<void>::Failure(ErrorCode::Unsupported)
                                   : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bool ConsumeSurfaceLost() noexcept override {
        LockGuard guard(mutex_);
        const bool lost = surfaceLostPending_;
        surfaceLostPending_ = false;
        return lost;
    }

    void AcknowledgeSurfaceLost() noexcept override {
        surfaceReleased_.Signal();
    }

    // 렌더러 없는 호스트의 빈 프레임이다. view 배경이 검정이라 따로 그리지 않는다.
    void PresentBlankFrame() noexcept override {
    }

    // --- SceneListener(메인 스레드) ---

    void OnSceneSignal(ios::SceneSignal signal) noexcept override {
        SignalMessages();
        switch (signal) {
        case ios::SceneSignal::WillResignActive: {
            LockGuard guard(mutex_);
            focused_ = false;
            uint8 ended[input::MaxTouches];
            (void)touches_.ReleaseAll(ended);
            PushLocked(input::InputEvent::FocusLost());
            break;
        }
        case ios::SceneSignal::DidBecomeActive: {
            LockGuard guard(mutex_);
            focused_ = true;
            break;
        }
        case ios::SceneSignal::DidEnterBackground:
            EnterBackground();
            break;
        case ios::SceneSignal::WillEnterForeground: {
            LockGuard guard(mutex_);
            background_ = false;
            // 새 drawable을 다시 잡게 한다(크기가 같아도 swapchain을 다시 만든다).
            resized_ = true;
            break;
        }
        case ios::SceneSignal::Disconnected: {
            LockGuard guard(mutex_);
            closeRequested_ = true;
            break;
        }
        }
    }

    // --- 내용 view(메인 스레드) ---

    void UpdateSize() noexcept {
        if (view_ == nil) {
            return;
        }

        const CGSize size = [view_ bounds].size;
        const double scale = [view_ contentScaleFactor];
        const uint32 width = ios::PointsToPixels(size.width, scale);
        const uint32 height = ios::PointsToPixels(size.height, scale);
        CAMetalLayer* layer = static_cast<CAMetalLayer*>([view_ layer]);
        [layer setContentsScale:scale];
        [layer setDrawableSize:CGSizeMake(width, height)];
        SignalMessages();
        LockGuard guard(mutex_);
        scale_ = static_cast<float>(scale);
        if (width != width_ || height != height_) {
            width_ = width;
            height_ = height;
            resized_ = true;
        }
    }

    enum class TouchPhase : uint8 {
        Began,
        Moved,
        Ended,
        Cancelled
    };

    void HandleTouches(NSSet* touches, TouchPhase phase) noexcept {
        const double scale = [view_ contentScaleFactor];
        const bool forceAvailable =
            [[view_ traitCollection] forceTouchCapability] == UIForceTouchCapabilityAvailable;
        LockGuard guard(mutex_);
        for (UITouch* touch in touches) {
            const CGPoint location = [touch locationInView:view_];
            const ios::PixelPoint point = ios::ViewPointToPixels(location.x, location.y, scale);
            bool hasForce = false;
            const float pressure = ios::TouchPressure([touch force], [touch maximumPossibleForce],
                                                      forceAvailable, hasForce);
            // UITouch 객체는 손가락이 떨어질 때까지 같다(6.3절) — 포인터를 키로 쓴다.
            const auto key = static_cast<int64>(reinterpret_cast<uptr>(touch));
            switch (phase) {
            case TouchPhase::Began: {
                const uint8 index = touches_.Acquire(key);
                if (index != input::NoTouchIndex) {
                    PushLocked(
                        input::InputEvent::TouchBegan(index, point.x, point.y, pressure, hasForce));
                }

                break;
            }
            case TouchPhase::Moved: {
                const uint8 index = touches_.Find(key);
                if (index != input::NoTouchIndex) {
                    PushLocked(
                        input::InputEvent::TouchMoved(index, point.x, point.y, pressure, hasForce));
                }

                break;
            }
            case TouchPhase::Ended:
            case TouchPhase::Cancelled: {
                const uint8 index = touches_.Release(key);
                if (index != input::NoTouchIndex) {
                    PushLocked(input::InputEvent::TouchEnded(index, point.x, point.y,
                                                             phase == TouchPhase::Cancelled));
                }

                break;
            }
            }
        }
    }

    // 하드웨어 키보드다(6.4절). 처리한 press가 있으면 true다(아니면 UIKit에 넘긴다).
    bool HandlePresses(NSSet* presses, bool down) noexcept {
        bool handled = false;
        LockGuard guard(mutex_);
        for (UIPress* press in presses) {
            UIKey* key = [press key];
            if (key == nil) {
                continue;
            }

            const input::Key mapped = ios::KeyFromHidUsage(static_cast<uint32>([key keyCode]));
            if (mapped == input::Key::None) {
                continue;
            }

            handled = true;
            if (!down) {
                PushLocked(input::InputEvent::KeyUp(mapped));
                continue;
            }

            PushLocked(input::InputEvent::KeyDown(mapped, false));
            // Command·Control 조합이 아닌 문자는 Text로 넣는다(화면 키보드·IME 조합은 PW3이다).
            const UIKeyModifierFlags flags = [key modifierFlags];
            if ((flags & (UIKeyModifierCommand | UIKeyModifierControl)) != 0) {
                continue;
            }

            NSString* characters = [key characters];
            const NSUInteger length = [characters length];
            for (NSUInteger index = 0; index < length; ++index) {
                uint32 codePoint = [characters characterAtIndex:index];
                if (codePoint >= 0xD800 && codePoint <= 0xDBFF && index + 1 < length) {
                    const uint32 low = [characters characterAtIndex:index + 1];
                    if (low >= 0xDC00 && low <= 0xDFFF) {
                        codePoint = 0x10000 + ((codePoint - 0xD800) << 10) + (low - 0xDC00);
                        ++index;
                    }
                }

                if (ios::IsTextCodePoint(codePoint)) {
                    PushLocked(input::InputEvent::Text(codePoint));
                }
            }
        }

        return handled;
    }

private:
    static void CreateOnMainThread(void* raw) noexcept {
        auto& self = *static_cast<IOSWindow*>(raw);
        UIWindowScene* scene = static_cast<UIWindowScene*>(self.scene_);
        UIWindow* window = [[UIWindow alloc] initWithWindowScene:scene];
        RocksViewController* controller = [[RocksViewController alloc] init];
        controller->owner = &self;
        RocksMetalView* view = [[RocksMetalView alloc] initWithFrame:[window bounds]];
        view->owner = &self;
        [view setMultipleTouchEnabled:YES];
        [view setBackgroundColor:[UIColor blackColor]];
        [view setContentScaleFactor:[[scene screen] nativeScale]];
        [view
            setAutoresizingMask:UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight];
        [controller setView:view];
        [window setRootViewController:controller];
        [window makeKeyAndVisible];
        (void)[view becomeFirstResponder];
        self.window_ = window;
        self.controller_ = controller;
        self.view_ = view;
        ios::SetSceneListener(&self);
        const UISceneActivationState state = [scene activationState];
        {
            LockGuard guard(self.mutex_);
            self.focused_ = state == UISceneActivationStateForegroundActive;
            self.background_ = state == UISceneActivationStateBackground;
        }

        self.UpdateSize();
    }

    static void DestroyOnMainThread(void* raw) noexcept {
        auto& self = *static_cast<IOSWindow*>(raw);
        ios::SetSceneListener(nullptr);
        if (self.view_ != nil) {
            self.view_->owner = nullptr;
            [self.view_ release];
            self.view_ = nil;
        }

        if (self.controller_ != nil) {
            self.controller_->owner = nullptr;
            [self.controller_ release];
            self.controller_ = nil;
        }

        if (self.window_ != nil) {
            [self.window_ setHidden:YES];
            [self.window_ release];
            self.window_ = nil;
        }
    }

    // 백그라운드 gate(6.2절): 게임 스레드가 drawable을 놓고 GPU 작업을 끝냈다고 알릴 때까지(최대
    // 2초) 기다린다.
    void EnterBackground() noexcept {
        {
            LockGuard guard(mutex_);
            background_ = true;
            surfaceReleased_.Reset();
            surfaceLostPending_ = true;
        }

        SignalMessages();
        if (AtomicLoad(&closing_) == 0 &&
            surfaceReleased_.Wait(BackgroundGpuIdleTimeoutMilliseconds) != WaitResult::Signaled) {
            Log::Error(LogIosWindow,
                       "The renderer did not release the drawable within {Timeout} ms of entering "
                       "the background",
                       BackgroundGpuIdleTimeoutMilliseconds);
        }
    }

    void PushLocked(const input::InputEvent& event) noexcept {
        if (pendingCount_ == PendingEventCapacity) {
            overflowed_ = true;
        } else {
            pending_[pendingCount_++] = event;
        }

        SignalMessages();
    }

    // 창 상태·이벤트 큐를 지킨다(메인 스레드가 쓰고 게임 스레드가 읽는다).
    mutable Mutex mutex_;
    input::InputEvent pending_[PendingEventCapacity];
    usize pendingCount_ = 0;
    bool overflowed_ = false;
    bool resized_ = false;
    bool focused_ = false;
    bool background_ = false;
    bool closeRequested_ = false;
    bool surfaceLostPending_ = false;
    uint32 width_ = 0;
    uint32 height_ = 0;
    float scale_ = 1.0f;
    input::TouchIndexAllocator touches_;
    // 백그라운드 gate다. 게임 스레드가 AcknowledgeSurfaceLost로, 소멸자가 closing으로 연다.
    ManualResetEvent surfaceReleased_{true};
    uint32 closing_ = 0;
    // UIKit 객체다(메인 스레드가 만들고 놓는다 — 수동 참조 계수).
    void* scene_ = nullptr;
    UIWindow* window_ = nil;
    RocksViewController* controller_ = nil;
    RocksMetalView* view_ = nil;
};

bool Window::SupportsFrame(WindowFrame frame) noexcept {
    return frame == WindowFrame::System;
}

Result<UniquePtr<Window>> Window::Create(Allocator& allocator, const WindowDesc& desc,
                                         WindowCreateReport* report) noexcept {
    auto fail = [report](ErrorCode error) noexcept {
        if (report != nullptr) {
            *report = WindowCreateReport{};
            report->code = error;
        }

        return Result<UniquePtr<Window>>::Failure(error);
    };

    if (desc.width == 0 || desc.height == 0 || !desc.title.IsValidUtf8() ||
        !AreWindowIconsValid(desc.icons)) {
        return fail(ErrorCode::InvalidArgument);
    }

    if (!SupportsFrame(desc.frame)) {
        return fail(ErrorCode::Unsupported);
    }

    // 앱 번들이 아닌 실행 파일(simctl spawn 시험)에는 UIKit 호스트가 없다.
    if (!ios::IsHostRunning()) {
        return fail(ErrorCode::Unsupported);
    }

    // 앱의 창은 하나다(전체 화면 scene — 6.1절).
    if (AtomicExchange(&windowCreated, uint32{1}) != 0) {
        return fail(ErrorCode::AlreadyExists);
    }

    void* scene = ios::WaitForScene(SceneConnectTimeoutMilliseconds);
    if (scene == nullptr) {
        AtomicStore(&windowCreated, uint32{0});
        return fail(ErrorCode::Unsupported);
    }

    auto created = UniquePtr<IOSWindow>::TryMake(allocator);
    if (!created) {
        AtomicStore(&windowCreated, uint32{0});
        return fail(created.Error());
    }

    if (auto started = created.Value()->Start(scene); !started) {
        return fail(started.Error());
    }

    if (report != nullptr) {
        *report = WindowCreateReport{};
    }

    return Result<UniquePtr<Window>>::Success(UniquePtr<Window>(Move(created.Value())));
}

Result<UniquePtr<DragImage>> DragImage::Create(Allocator&, const Window&, IntVec2, IntVec2,
                                               Span<const uint8>, uint8) noexcept {
    return Result<UniquePtr<DragImage>>::Failure(ErrorCode::Unsupported);
}

// 다른 앱 화면은 읽을 수 없다(스포이드는 두지 않는다).
bool CanReadScreenPixels() noexcept {
    return false;
}

Result<ScreenPixel> ReadScreenPixelUnderCursor() noexcept {
    return Result<ScreenPixel>::Failure(ErrorCode::Unsupported);
}

// DPI는 창의 contentScaleFactor가 정한다(DpiScale).
bool EnableHighDpiAwareness() noexcept {
    return false;
}

void PumpSentMessages() noexcept {
}

// OS 이벤트는 메인 스레드가 받아 창 큐에 넘기므로 게임 lane이 펌프할 것이 없다.
void PumpMessages() noexcept {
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

bool IsApplicationForeground() noexcept {
    return true;
}

DesktopSessionState QueryDesktopSessionState() noexcept {
    return DesktopSessionState::Unknown;
}

Result<bool> QueryDesktopSessionLocked() noexcept {
    return Result<bool>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::platform

@implementation RocksMetalView

+ (Class)layerClass {
    return [CAMetalLayer class];
}

- (BOOL)canBecomeFirstResponder {
    return YES;
}

- (void)layoutSubviews {
    [super layoutSubviews];
    if (owner != nullptr) {
        owner->UpdateSize();
    }
}

- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    (void)event;
    if (owner != nullptr) {
        owner->HandleTouches(touches, rocks::platform::IOSWindow::TouchPhase::Began);
    }
}

- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    (void)event;
    if (owner != nullptr) {
        owner->HandleTouches(touches, rocks::platform::IOSWindow::TouchPhase::Moved);
    }
}

- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    (void)event;
    if (owner != nullptr) {
        owner->HandleTouches(touches, rocks::platform::IOSWindow::TouchPhase::Ended);
    }
}

- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    (void)event;
    if (owner != nullptr) {
        owner->HandleTouches(touches, rocks::platform::IOSWindow::TouchPhase::Cancelled);
    }
}

- (void)pressesBegan:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)event {
    if (owner == nullptr || !owner->HandlePresses(presses, true)) {
        [super pressesBegan:presses withEvent:event];
    }
}

- (void)pressesEnded:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)event {
    if (owner == nullptr || !owner->HandlePresses(presses, false)) {
        [super pressesEnded:presses withEvent:event];
    }
}

- (void)pressesCancelled:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)event {
    if (owner == nullptr || !owner->HandlePresses(presses, false)) {
        [super pressesCancelled:presses withEvent:event];
    }
}

@end

@implementation RocksViewController

- (BOOL)prefersStatusBarHidden {
    return YES;
}

- (BOOL)prefersHomeIndicatorAutoHidden {
    return YES;
}

- (UIInterfaceOrientationMask)supportedInterfaceOrientations {
    return UIInterfaceOrientationMaskAll;
}

@end
