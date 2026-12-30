#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// Play 요청 하나를 이번 Tick에 어떻게 할지다(ShellTryoutPlayRequests::Next).
enum class TryoutPlayStep : uint8 {
    // 요청이 없다(호출자는 할 일이 없다).
    None,
    // 지금 시작한다: 요청을 소비했고 기다렸다면 기다림도 끝났다(호출자는 대기 표시를 닫고
    // 세션을 연다).
    Start,
    // 저장 compile을 기다리기 시작했다: 요청은 남는다(호출자는 대기 표시를 한 번 띄운다).
    WaitBegan,
    // 앞 Tick부터 계속 기다린다: 요청은 남는다(호출자는 할 일이 없다 — 표시는 이미 떠 있다).
    Waiting,
};

// 셸 Tryout의 Play 요청·Sparks 저장 compile 대기·재시작 상태다(Docs/Design/ScriptRuntime/
// 35-EI6f.ko.md 32.98절 c-D4·c-D5, 32.101절 — UE RequestPlaySession·StartQueuedPlaySessionRequest의
// 요청 한 칸). 판정만 하고 알림·로그·compile 호출은 ShellTryout이 한다.
//
// 사용 예(ShellTryout Tick):
//   switch (requests.Next(save.IsDirty())) {
//   case TryoutPlayStep::Start: StartSession(); break;
//   case TryoutPlayStep::WaitBegan: /* 대기 알림 */ break;
//   default: break;
//   }
//   ... 세션을 놓은 뒤: if (requests.TakeRestart()) { RequestPlay(); }
//
// UI 스레드 전용이다.
class ShellTryoutPlayRequests final {
public:
    // Play를 요청한다(다음 Next가 판정한다).
    void RequestPlay() noexcept {
        requested_ = true;
    }

    // Stop·레벨 바뀜이다: 요청·대기·재시작을 모두 지운다. 기다리던 중이었으면 참이다(호출자는
    // 참일 때만 대기 표시를 닫고 "기다림을 끝냈다" Info를 남긴다 — 거짓이면 기다린 적이 없다).
    bool Cancel() noexcept;

    // 세션을 놓은 뒤 Play를 요청하게 한다(재시작 — Cancel 뒤에 부른다).
    void RequestRestartAfterStop() noexcept {
        restart_ = true;
    }

    // 이번 Tick의 판정이다. dirty는 저장 compile이 아직 끝나지 않았는지다(표시 대기·compile 중).
    TryoutPlayStep Next(bool dirty) noexcept;

    // 세션을 놓았다: 재시작을 요청했었으면 한 번 참이다(호출자가 Play를 요청한다).
    bool TakeRestart() noexcept;

    // Play 요청이 있는지다(기다리는 중 포함).
    bool IsRequested() const noexcept {
        return requested_;
    }

    // 저장 compile을 기다리는지다(Stop으로 끝낼 수 있다).
    bool IsWaiting() const noexcept {
        return waiting_;
    }

private:
    bool requested_ = false;
    bool waiting_ = false;
    bool restart_ = false;
};

} // namespace rocks::editor
