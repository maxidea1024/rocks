#pragma once

#include <Base/Types.h>
#include <Platform/Sync.h>

namespace rocks::platform {

// 앱 수명 이벤트다(Docs/Design/PlatformLayer.ko.md "앱 수명 이벤트", UE FCoreDelegates의
// ApplicationWillEnterBackgroundDelegate 등). 창 하나의 포커스(Window::HasFocus)와 달리 앱 전체의
// 상태다. 플랫폼마다 내는 이벤트가 다르다. 데스크톱은 Activated와 Deactivated를 내고, macOS는
// WillTerminate도 낸다.
enum class AppLifecycleEvent : uint8 {
    // 사용자의 앞 앱이 되었다.
    Activated,
    // 앞 앱이 아니게 되었다. 화면에는 보일 수 있다.
    Deactivated,
    // 화면에서 사라졌다(모바일). OS가 곧 앱을 멈출 수 있으므로 저장할 것을 저장한다.
    EnteredBackground,
    EnteredForeground,
    // OS가 앱을 곧 끝낸다(로그아웃, 액티비티 파괴). 종료 요청(launch::RequestTermination)도 함께
    // 온다. 사용자가 앱 안에서 끝낼 때(창 닫기, Quit 메뉴)는 종료 요청만 온다.
    WillTerminate,
    // 다른 앱이 소리를 가져갔다. OS가 돌려주지 않는다(다시 요청해야 한다).
    AudioFocusLost,
    // 전화처럼 잠깐 가져갔다. 끝나면 AudioFocusGained가 온다.
    AudioFocusLostTransient,
    // 다른 앱이 짧은 소리를 낸다. 함께 내되 작게 낸다.
    AudioFocusDuck,
    AudioFocusGained,
    // 메모리가 모자란다. 다시 만들 수 있는 것을 놓는다.
    LowMemory
};

inline constexpr uint32 AppLifecycleEventCount = 10;

// 로그에 쓰는 이름이다(예: "EnteredBackground").
ROCKS_PLATFORMBASE_API const char* AppLifecycleEventName(AppLifecycleEvent event) noexcept;

// 지금 앱 상태다. 앱은 앞에 있는 것으로 시작한다. 앞 앱이 아닌 채 시작한 데스크톱 앱은 처음 앞으로
// 나왔다가 물러날 때 첫 Deactivated를 낸다.
struct AppLifecycleState {
    bool active = true;
    bool background = false;
    // 소리를 낼 수 있는지다. 포커스를 다루지 않는 플랫폼은 늘 참이다.
    bool audioFocus = true;
};

// 앱 수명 이벤트의 고정 크기 큐다. OS 콜백은 넣기만 하고, 게임 스레드가 프레임 처음에 꺼낸다. 앱은
// 아래 프로세스 공용 함수를 쓰고, 이 클래스를 직접 만드는 것은 시험이다.
//
// 차면 같은 묶음(활성, 배경, 오디오 포커스, 메모리, 종료)마다 마지막 이벤트만 남긴다. 묶음 수가 칸
// 수보다 적으므로 늘 자리가 나고, 꺼낸 쪽이 보는 마지막 상태는 늘 옳다. 합친 뒤에는 받는 쪽이 이미
// 아는 상태를 다시 알리는 이벤트가 나올 수 있다.
class ROCKS_PLATFORMBASE_API AppLifecycleQueue {
public:
    static constexpr uint32 Capacity = 32;

    constexpr AppLifecycleQueue() noexcept = default;
    AppLifecycleQueue(const AppLifecycleQueue&) = delete;
    AppLifecycleQueue& operator=(const AppLifecycleQueue&) = delete;

    // 어느 스레드에서든 부른다. 활성과 배경의 상태를 바꾸지 않는 이벤트는 넣지 않는다(Windows는
    // 같은 알림을 창마다 보내고, Android는 처음 시작할 때도 onResume을 보낸다).
    void Post(AppLifecycleEvent event) noexcept;
    // 넣은 차례로 out에 최대 capacity개를 꺼내고 꺼낸 수를 돌려준다.
    uint32 Take(AppLifecycleEvent* out, uint32 capacity) noexcept;
    // 넣은 이벤트를 모두 반영한 상태다(아직 꺼내지 않은 것도 든다).
    AppLifecycleState State() const noexcept;
    // 차서 합쳐진 이벤트 수다.
    uint64 MergedCount() const noexcept;

private:
    void MergeLocked() noexcept ROCKS_REQUIRES(gate_);

    mutable Mutex gate_;
    AppLifecycleEvent events_[Capacity] ROCKS_GUARDED_BY(gate_) = {};
    uint32 count_ ROCKS_GUARDED_BY(gate_) = 0;
    uint64 merged_ ROCKS_GUARDED_BY(gate_) = 0;
    AppLifecycleState state_ ROCKS_GUARDED_BY(gate_);
};

// 이벤트를 프로세스 큐에 넣는다. 플랫폼 계층(창, 액티비티, 오디오 세션)의 OS 콜백이 부른다. 어느
// 스레드에서든 되고 곧 돌아온다.
ROCKS_PLATFORMBASE_API void PostAppLifecycleEvent(AppLifecycleEvent event) noexcept;

// 프로세스 큐에서 꺼낸다. 이벤트는 한 번만 나오므로 부르는 곳은 프로세스에 하나(엔진 호스트의 게임
// 스레드)다. 다른 코드는 엔진이 넘기는 알림(EngineSubsystem::OnAppLifecycleEvent)을 받는다.
//
// 사용 예:
//   platform::AppLifecycleEvent events[platform::AppLifecycleQueue::Capacity];
//   const uint32 count = platform::TakeAppLifecycleEvents(events,
//   platform::AppLifecycleQueue::Capacity); for (uint32 index = 0; index < count; ++index) {
//       engine.DispatchAppLifecycleEvent(events[index]);
//   }
ROCKS_PLATFORMBASE_API uint32 TakeAppLifecycleEvents(AppLifecycleEvent* out,
                                                     uint32 capacity) noexcept;

// 프로세스 큐가 차서 합쳐진 이벤트 수다(AppLifecycleQueue::MergedCount). AppLifecyclePump가 늘면
// Warning을 남긴다.
ROCKS_PLATFORMBASE_API uint64 MergedAppLifecycleEventCount() noexcept;

// 프로세스 큐에 이벤트가 들어온 뒤 부를 함수다(nullptr이면 부르지 않는다). 뒤로 간 앱의 게임
// 스레드가 창 메시지를 기다리며 자므로, 호스트가 그 대기를 깨우는 함수를 건다. 이벤트를 넣은
// 스레드에서 불린다. 거는 함수는 프로세스 끝까지 유효해야 한다.
//
// 사용 예:
//   platform::SetAppLifecycleWake(&platform::WakeMessageWait);
using AppLifecycleWake = void (*)() noexcept;
ROCKS_PLATFORMBASE_API void SetAppLifecycleWake(AppLifecycleWake wake) noexcept;

} // namespace rocks::platform
