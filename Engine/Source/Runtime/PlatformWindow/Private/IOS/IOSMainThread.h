#pragma once

#include <Base/Types.h>

// iOS backend 안에서 함께 쓰는 메인 스레드 호스트 상태다(Docs/Design/IosPlatform.ko.md 5절). C++만
// 들어 있어 .mm 파일 어디서나 include한다.
namespace rocks::platform::ios {

// scene 수명 신호다(Docs/Design/IosPlatform.ko.md 6.2절). scene delegate가 메인 스레드에서 보낸다.
enum class SceneSignal : uint8 {
    WillResignActive,
    DidBecomeActive,
    DidEnterBackground,
    WillEnterForeground,
    Disconnected,
};

// scene 수명 신호를 받는 쪽이다(창). 메인 스레드에서 불린다.
class SceneListener {
public:
    virtual ~SceneListener() = default;
    virtual void OnSceneSignal(SceneSignal signal) noexcept = 0;
};

// RunMainThreadHost가 UIApplicationMain을 돌고 있는지다(게임 스레드 본문이 도는 동안 true). false면
// UIKit 창을 만들 수 없다(시험 실행 파일 — simctl spawn).
bool IsHostRunning() noexcept;

// 연결된 UIWindowScene(UIWindowScene*)을 기다려 돌려준다. milliseconds 안에 scene이 연결되지 않으면
// nullptr다. 게임 스레드에서 부른다.
void* WaitForScene(uint32 milliseconds) noexcept;

// scene 수명 신호를 받는 쪽을 건다(nullptr이면 뗀다). 메인 스레드에서 부른다.
void SetSceneListener(SceneListener* listener) noexcept;

// 게임 스레드의 프레임 autorelease pool을 비우고 새로 연다(Window::TakeEvents가 프레임마다
// 부른다). 호스트가 없거나 메인 스레드에서 부르면 아무것도 하지 않는다.
void CycleFrameAutoreleasePool() noexcept;

} // namespace rocks::platform::ios
