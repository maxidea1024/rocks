#pragma once

#include <Platform/AppLifecycle.h>

namespace rocks {

class Engine;

// 앱 수명 이벤트를 엔진에 넘기고, 앱이 뒤로 간 동안 게임 루프를 세우는 호스트 도구다
// (Docs/Design/AudioSystem 3.62.5절 — UE FAppEventManager::Tick). 창을 쓰는 호스트가 하나 두고
// PumpEvents에서 부른다. 게임 스레드에서만 쓴다.
//
// 사용 예(호스트의 PumpEvents):
//   lifecycle_.Dispatch(engine);
//   PumpWindow();                                     // 창 메시지, 잃은 surface 놓기
//   lifecycle_.WaitWhileInBackground(engine, *this);  // 뒤로 갔으면 돌아올 때까지 여기서 기다린다
class ROCKS_ENGINE_API AppLifecyclePump {
public:
    // 기다리는 동안 부르는 창 쪽 일이다.
    class Host {
    public:
        // 창 메시지를 한 번 처리한다. Android와 iOS는 뒤로 간 뒤에 창 surface를 놓으라고 한다.
        virtual void PumpWindow() noexcept = 0;
        // 창 메시지나 새 앱 수명 이벤트가 올 때까지 잔다. 부르기 전에 온 것이 있으면 바로 돌아와야
        // 한다(platform::WaitForMessages와 SetAppLifecycleWake(&platform::WakeMessageWait)).
        virtual void WaitForWork() noexcept = 0;
        // 프로그램이 끝나야 하는지다(launch::IsTerminationRequested, 창 닫기).
        virtual bool IsExitRequested() noexcept = 0;

    protected:
        ~Host() = default;
    };

    // queue는 시험이 준다. nullptr이면 프로세스 큐다.
    explicit AppLifecyclePump(platform::AppLifecycleQueue* queue = nullptr) noexcept
        : queue_(queue) {
    }

    // 쌓인 이벤트를 차례대로 Engine::DispatchAppLifecycleEvent로 넘긴다. surface를 놓았다고 OS에
    // 알리기 전에도 부른다 — 알린 뒤에는 OS가 앱을 바로 멈출 수 있어, 저장과 소리 멈추기가 그
    // 전에 끝나야 한다.
    void Dispatch(Engine& engine) noexcept;
    // 앱이 뒤에 있으면 돌아오거나 끝날 때까지 기다린다. 기다린 시간은 프레임 delta에서 뺀다. 이미
    // 끝나야 하면 기다리지 않는다.
    void WaitWhileInBackground(Engine& engine, Host& host) noexcept;

    bool IsInBackground() const noexcept {
        return background_;
    }

private:
    platform::AppLifecycleQueue* queue_ = nullptr;
    // 앞서 본 합쳐진 이벤트 수다.
    uint64 merged_ = 0;
    bool background_ = false;
};

} // namespace rocks
