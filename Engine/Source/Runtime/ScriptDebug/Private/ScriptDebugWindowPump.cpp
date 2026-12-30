#include <PlatformWindow/Window.h>
#include <ScriptDebug/ScriptDebugWindowPump.h>

namespace rocks {

namespace {

// 창 메시지를 처리하는 간격이다(창을 옮기거나 가렸다 보일 때 끊겨 보이지 않는다).
constexpr uint32 PumpIntervalMilliseconds = 15;

} // namespace

bool ScriptDebugWindowPump::Wait() noexcept {
    // 창의 큐에 남은 입력이 있으면 platform::WaitForMessages는 바로 돌아온다. 그래서 자기 event로
    // 기다린다.
    const platform::WaitResult waited = event_.Wait(PumpIntervalMilliseconds);
    event_.Reset();
    platform::PumpMessages();
    if (IsQuitting()) {
        return false;
    }

    if (waited == platform::WaitResult::TimedOut) {
        Idle();
    }

    return true;
}

void ScriptDebugWindowPump::Wake() noexcept {
    event_.Signal();
}

} // namespace rocks
