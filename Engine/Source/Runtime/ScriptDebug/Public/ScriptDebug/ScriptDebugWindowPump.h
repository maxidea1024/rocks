#pragma once

#include <Platform/Sync.h>
#include <ScriptDebug/ScriptDebugPump.h>

namespace rocks {

// 창이 있는 프로그램의 기다림이다(Docs/Design/SparksDebugger.ko.md 5.3절 DB-D10): 멈춰 있는 동안 OS
// 창 메시지를 처리해 창이 "응답 없음"이 되지 않게 한다. 창에 온 입력은 창의 큐에 남고, 이어 갈 때
// 버리는 일은 큐를 읽는 쪽이 EngineLoopHooks::OnExecutionResumed에서 한다.
//
// 멈춰 있는 동안 창을 닫으면 게임이 이어 가서 끝나야 한다. 창을 아는 프로그램이 IsQuitting을
// 채운다.
//
// 사용 예:
//   class Pump final : public ScriptDebugWindowPump {
//       bool IsQuitting() noexcept override { return window->IsCloseRequested(); }
//   };
//   ScriptDebugService debugging(allocator, pump);
class ROCKS_SCRIPTDEBUG_API ScriptDebugWindowPump : public ScriptDebugPump {
public:
    bool Wait() noexcept override;
    void Wake() noexcept override;

protected:
    // 프로그램을 끝내라는 요청이 왔는지다. 메시지를 처리한 뒤에 부른다.
    virtual bool IsQuitting() noexcept = 0;

    // 처리할 요청 없이 한 간격을 기다렸다. 화면을 그리는 프로그램이 여기서 그린다. 디버거의 요청이
    // 그리기를 기다리지 않도록 요청이 왔을 때는 부르지 않는다.
    virtual void Idle() noexcept {
    }

private:
    platform::ManualResetEvent event_;
};

} // namespace rocks
