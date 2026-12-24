#include "IOSMainThread.h"

#include <Core/Diagnostics/Log.h>
#include <Launch/Application.h>
#include <Platform/AppLifecycle.h>
#include <Platform/Atomics.h>
#include <Platform/Fatal.h>
#include <Platform/ProcessEntry.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <PlatformWindow/Window.h>

// AssertMacros.h의 소문자 매크로(check·verify·require)를 만들지 않게 한다(UE와 같다).
#define __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES 0
#include <UIKit/UIKit.h>
#include <crt_externs.h>
#include <dispatch/dispatch.h>
#include <os/log.h>
#include <stdio.h>
#include <stdlib.h>
#undef __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES

// objc runtime이 내보내는 autorelease pool 함수다(공개 헤더에 선언이 없다). 프레임 단위 pool은 블록
// 문법(@autoreleasepool)으로 표현할 수 없어 직접 부른다.
extern "C" void* objc_autoreleasePoolPush(void);
extern "C" void objc_autoreleasePoolPop(void* pool);

// iOS 메인 스레드 호스트다(Docs/Design/IosPlatform.ko.md 5절, UE IOSAppDelegate MainAppThread).
// 메인 스레드는 UIApplicationMain(UIKit run loop)을 돌고 본문은 게임 스레드에서 돈다.
// UIApplicationMain은 돌아오지 않으므로 본문이 끝나면 메인 스레드에서 Launch의 finish를 불러 남은
// 정리를 하고 끝낸다.
namespace rocks::platform {

namespace {

inline constexpr LogCategory LogIosHost{"Platform.Window"};

// 게임 스레드 스택이다(macOS 호스트와 같다 — UE CocoaThread.cpp: Debug 64 MB, 그 밖 128 MB).
#if ROCKS_BUILD_DEBUG
constexpr usize GameThreadStackBytes = usize{64} << 20;
#else
constexpr usize GameThreadStackBytes = usize{128} << 20;
#endif

constexpr char GameThreadName[] = "GameThread";

// applicationWillTerminate:가 게임 스레드 본문이 끝나기를 기다리는 시간이다. OS가 약 5초 뒤 강제로
// 끝내므로 그 안에서 정리한다(Docs/Design/IosPlatform.ko.md 5절).
constexpr uint32 TerminationJoinTimeoutMilliseconds = 4000;

// 호스트 상태다. 프로세스에 호스트는 하나다.
struct HostState {
    int (*body)(void*) noexcept = nullptr;
    void* context = nullptr;
    void (*finish)(int) noexcept = nullptr;
    int exitCode = 0;
    // UIApplicationMain을 도는 동안 1이다(AtomicLoad·AtomicStore로만 읽고 쓴다).
    uint32 running = 0;
    // 게임 스레드의 본문이 돌아온 뒤 1이다. 그 뒤 RunOnMainThread는 Fatal이다.
    uint32 closed = 0;
    // 본문이 끝났다(applicationWillTerminate:가 기다린다).
    ManualResetEvent bodyDone;
    // scene이 연결되었다(Window::Create가 기다린다).
    ManualResetEvent sceneReady;
    // 연결된 scene이다(UIWindowScene*, 메인 스레드가 쓰고 sceneReady 뒤 게임 스레드가 읽는다).
    void* scene = nullptr;
    // scene 수명 신호를 받는 창이다(메인 스레드만 만진다).
    ios::SceneListener* listener = nullptr;
    // 게임 스레드의 프레임 autorelease pool이다(게임 스레드만 만진다).
    void* framePool = nullptr;
    Thread gameThread;
    // finish를 이미 불렀다(메인 스레드만 만진다).
    bool finished = false;
};

HostState hostState;

// 메인 스레드에서 게임 스레드를 join하고 Launch 정리로 끝낸다(돌아오지 않는다).
void FinishOnMainThread(void*) noexcept {
    if (hostState.finished) {
        return;
    }

    hostState.finished = true;
    if (hostState.gameThread.IsJoinable() && hostState.gameThread.Join() != ThreadStatus::Success) {
        Fatal("RunMainThreadHost could not join the game thread");
    }

    AtomicStore(&hostState.running, uint32{0});
    // simctl launch는 앱 종료 코드를 돌려주지 않는다(Docs/Design/IosPlatform.ko.md R4). 본문의 로그
    // 시스템은 이미 정리되었으므로 stderr(`simctl launch --console-pty`)와 os_log로 직접 남겨
    // 실행기가 결과를 읽는다. finish는 돌아오지 않으므로 그 앞에서 남긴다.
    fprintf(stderr, "Rocks process exit code: %d\n", hostState.exitCode);
    fflush(stderr);
    os_log(OS_LOG_DEFAULT, "Rocks process exit code: %d", hostState.exitCode);
    if (hostState.finish != nullptr) {
        hostState.finish(hostState.exitCode);
    }

    exit(hostState.exitCode);
}

// 게임 스레드 본문이다. 본문 전체를 바깥 autorelease pool로 감싸고, 돌아오면 pool을 닫고 닫힘
// 표시를 세운 뒤 마지막 동작으로 메인 큐에 끝내기를 넣는다.
void RunGameThread(void* raw) noexcept {
    auto& state = *static_cast<HostState*>(raw);
    void* pool = objc_autoreleasePoolPush();
    state.exitCode = state.body(state.context);
    if (state.framePool != nullptr) {
        objc_autoreleasePoolPop(state.framePool);
        state.framePool = nullptr;
    }

    objc_autoreleasePoolPop(pool);
    AtomicStore(&state.closed, uint32{1});
    state.bodyDone.Signal();
    dispatch_async_f(dispatch_get_main_queue(), nullptr, &FinishOnMainThread);
}

void StartGameThread() noexcept {
    ThreadOptions options;
    options.name = GameThreadName;
    options.stackBytes = GameThreadStackBytes;
    if (hostState.gameThread.Start(&RunGameThread, &hostState, options) != ThreadStatus::Success) {
        Fatal("RunMainThreadHost could not start the game thread");
    }
}

void Notify(ios::SceneSignal signal) noexcept {
    if (hostState.listener != nullptr) {
        hostState.listener->OnSceneSignal(signal);
    }
}

// RunOnMainThread가 메인 큐로 넘기는 호출이다.
struct MainThreadCall {
    void (*function)(void*) noexcept = nullptr;
    void* context = nullptr;
};

void RunMainThreadCall(void* raw) noexcept {
    @autoreleasepool {
        auto& call = *static_cast<MainThreadCall*>(raw);
        call.function(call.context);
    }
}

} // namespace

} // namespace rocks::platform

// scene delegate다(Info.plist UIApplicationSceneManifest가 이 클래스를 가리킨다 — ND11). scene
// 연결을 호스트에 알리고 수명 신호를 창에 넘긴다.
@interface RocksSceneDelegate : UIResponder <UIWindowSceneDelegate>
@end

@implementation RocksSceneDelegate

- (void)scene:(UIScene*)scene
    willConnectToSession:(UISceneSession*)session
                 options:(UISceneConnectionOptions*)connectionOptions {
    (void)session;
    (void)connectionOptions;
    if (![scene isKindOfClass:[UIWindowScene class]] ||
        rocks::platform::hostState.scene != nullptr) {
        return;
    }

    rocks::platform::hostState.scene = [scene retain];
    rocks::platform::hostState.sceneReady.Signal();
}

- (void)sceneDidDisconnect:(UIScene*)scene {
    if (scene != rocks::platform::hostState.scene) {
        return;
    }

    rocks::platform::Notify(rocks::platform::ios::SceneSignal::Disconnected);
}

- (void)sceneWillResignActive:(UIScene*)scene {
    (void)scene;
    rocks::platform::PostAppLifecycleEvent(rocks::platform::AppLifecycleEvent::Deactivated);
    rocks::platform::Notify(rocks::platform::ios::SceneSignal::WillResignActive);
}

- (void)sceneDidBecomeActive:(UIScene*)scene {
    (void)scene;
    rocks::platform::PostAppLifecycleEvent(rocks::platform::AppLifecycleEvent::Activated);
    rocks::platform::Notify(rocks::platform::ios::SceneSignal::DidBecomeActive);
}

- (void)sceneDidEnterBackground:(UIScene*)scene {
    (void)scene;
    // 창의 gate보다 먼저 넣는다. 게임 스레드가 저장과 소리 멈추기를 마친 뒤 gate를 연다.
    rocks::platform::PostAppLifecycleEvent(rocks::platform::AppLifecycleEvent::EnteredBackground);
    rocks::platform::Notify(rocks::platform::ios::SceneSignal::DidEnterBackground);
}

- (void)sceneWillEnterForeground:(UIScene*)scene {
    (void)scene;
    rocks::platform::Notify(rocks::platform::ios::SceneSignal::WillEnterForeground);
    rocks::platform::PostAppLifecycleEvent(rocks::platform::AppLifecycleEvent::EnteredForeground);
}

@end

// 앱 delegate다. 실행이 끝나면 게임 스레드를 띄우고, scene 구성은 RocksSceneDelegate로 정한다.
// 앱 전환기에서 쓸어 올린 종료(applicationWillTerminate:)는 종료 요청 다리로 잇고 본문이 끝나기를
// 제한 시간 안에서 기다린다.
@interface RocksAppDelegate : UIResponder <UIApplicationDelegate>
@end

@implementation RocksAppDelegate

- (BOOL)application:(UIApplication*)application
    didFinishLaunchingWithOptions:(NSDictionary*)launchOptions {
    (void)application;
    (void)launchOptions;
    rocks::platform::StartGameThread();
    return YES;
}

- (UISceneConfiguration*)application:(UIApplication*)application
    configurationForConnectingSceneSession:(UISceneSession*)connectingSceneSession
                                   options:(UISceneConnectionOptions*)options {
    (void)application;
    (void)options;
    UISceneConfiguration* configuration =
        [UISceneConfiguration configurationWithName:@"Default"
                                        sessionRole:[connectingSceneSession role]];
    [configuration setDelegateClass:[RocksSceneDelegate class]];
    return configuration;
}

- (void)applicationDidReceiveMemoryWarning:(UIApplication*)application {
    (void)application;
    rocks::platform::PostAppLifecycleEvent(rocks::platform::AppLifecycleEvent::LowMemory);
}

- (void)applicationWillTerminate:(UIApplication*)application {
    (void)application;
    rocks::launch::RequestTermination();
    rocks::platform::PostAppLifecycleEvent(rocks::platform::AppLifecycleEvent::WillTerminate);
    if (rocks::platform::hostState.bodyDone.Wait(
            rocks::platform::TerminationJoinTimeoutMilliseconds) !=
        rocks::platform::WaitResult::Signaled) {
        rocks::Log::Error(rocks::platform::LogIosHost,
                          "The game thread did not finish within {Timeout} ms of termination",
                          rocks::platform::TerminationJoinTimeoutMilliseconds);
        rocks::platform::ExitProcessWithoutTeardown(rocks::platform::hostState.exitCode);
    }

    rocks::platform::FinishOnMainThread(nullptr);
}

@end

namespace rocks::platform {

namespace ios {

bool IsHostRunning() noexcept {
    return AtomicLoad(&hostState.running) != 0;
}

void* WaitForScene(uint32 milliseconds) noexcept {
    if (!IsHostRunning() || hostState.sceneReady.Wait(milliseconds) != WaitResult::Signaled) {
        return nullptr;
    }

    return hostState.scene;
}

void SetSceneListener(SceneListener* listener) noexcept {
    hostState.listener = listener;
}

void CycleFrameAutoreleasePool() noexcept {
    if (AtomicLoad(&hostState.running) == 0 || [NSThread isMainThread]) {
        return;
    }

    if (hostState.framePool != nullptr) {
        objc_autoreleasePoolPop(hostState.framePool);
    }

    hostState.framePool = objc_autoreleasePoolPush();
}

} // namespace ios

int RunMainThreadHost(int (*body)(void*) noexcept, void* context,
                      void (*finish)(int) noexcept) noexcept {
    if (![NSThread isMainThread]) {
        Fatal("RunMainThreadHost must run on the process main thread");
    }

    if (AtomicLoad(&hostState.running) != 0) {
        Fatal("RunMainThreadHost is already running");
    }

    hostState.body = body;
    hostState.context = context;
    hostState.finish = finish;
    hostState.exitCode = 0;
    AtomicStore(&hostState.closed, uint32{0});
    AtomicStore(&hostState.running, uint32{1});
    // 게임 스레드는 application:didFinishLaunchingWithOptions:가 띄운다. UIApplicationMain은
    // 돌아오지 않는다(본문이 끝나면 FinishOnMainThread가 프로세스를 끝낸다).
    @autoreleasepool {
        (void)UIApplicationMain(*_NSGetArgc(), *_NSGetArgv(), nil, @"RocksAppDelegate");
    }

    Fatal("UIApplicationMain returned");
}

void RunOnMainThread(void (*function)(void*) noexcept, void* context) noexcept {
    if ([NSThread isMainThread] || AtomicLoad(&hostState.running) == 0) {
        function(context);
        return;
    }

    if (AtomicLoad(&hostState.closed) != 0) {
        Fatal("RunOnMainThread was called after the game thread body returned");
    }

    MainThreadCall call{function, context};
    dispatch_sync_f(dispatch_get_main_queue(), &call, &RunMainThreadCall);
}

} // namespace rocks::platform
