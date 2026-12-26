#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Platform/Sync.h>

// 스크립트가 멈춰 있는 동안 게임 스레드가 기다리는 방법이다(Docs/Design/SparksDebugger.ko.md 5.3절
// DB-D10). 창이 있는 프로그램은 OS 메시지를 함께 처리해야 창이 "응답 없음"이 되지 않는다.
// ScriptDebugWindowPump가 그 구현이다.

namespace rocks {

// 게임 스레드가 기다리는 까닭이다. 글자는 Resumed까지만 쓴다.
struct ScriptDebugStop {
    // 멈춘 자리가 아직 없다: 디버거가 붙어 시작하라고 하기를 기다린다(WaitForStart).
    bool waiting = false;
    StringView path; // 모듈의 import 경로(`Game/Door.spark`)
    uint32 line = 0;
    StringView fault; // fault로 멈췄으면 그 종류다
};

class ScriptDebugPump {
public:
    virtual ~ScriptDebugPump() noexcept = default;

    // 멈췄다(게임 스레드). 이어서 Wait를 되풀이해 부른다.
    virtual void Stopped(const ScriptDebugStop& stop) noexcept {
        static_cast<void>(stop);
    }

    // Wake나 이 프로그램이 처리할 일이 있을 때까지 기다린다(게임 스레드). 까닭 없이 돌아와도 된다.
    // 이 안에서 World를 진행하거나 레벨을 바꾸면 안 된다. false면 프로그램이 끝나려 한다(창을
    // 닫았다): 제어기가 breakpoint를 지우고 이어 간다(ScriptDebugController::Abandon).
    virtual bool Wait() noexcept = 0;

    // Wait를 끝낸다(아무 스레드). Wait가 도는 중이 아니면 다음 Wait가 바로 돌아온다.
    virtual void Wake() noexcept = 0;

    // 이어서 실행한다(게임 스레드). stoppedNanoseconds는 멈춰 있던 시간이다. 멈춘 동안의 입력은
    // 여기서 버린다.
    virtual void Resumed(uint64 stoppedNanoseconds) noexcept {
        static_cast<void>(stoppedNanoseconds);
    }
};

// 창이 없는 프로그램(전용 서버, 시험)의 기다림이다.
class ScriptDebugEventPump final : public ScriptDebugPump {
public:
    bool Wait() noexcept override {
        static_cast<void>(event_.Wait());
        event_.Reset();
        return true;
    }

    void Wake() noexcept override {
        event_.Signal();
    }

private:
    platform::ManualResetEvent event_;
};

} // namespace rocks
