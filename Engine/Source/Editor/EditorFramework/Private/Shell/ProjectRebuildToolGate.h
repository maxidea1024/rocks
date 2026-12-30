#pragma once

#include "ProjectRebuildPrompt.h"

namespace rocks::editor {

class ShellSparksSave;

// 다시 빌드 창과 Sparks 저장 compile이 SDK 빌드 도구를 하나씩 쓰게 하는 붙잡기다(Docs/Design/
// ScriptRuntime/35-EI6f.ko.md 32.97절 b-D7, 32.98절 c-D8). Rebuild를 누르면 저장 compile을
// 붙잡고(돌던 compile은 취소), 그 도구가 끝난 것을 본 뒤에야 빌드 도구를 띄운다. 놓는 때는 창
// 단계와 빌드 도구로만 정한다: 단계가 Prompt·RelaunchFailed이고 빌드 도구가 돌지 않을 때다(창을
// 닫아 취소한 빌드는 끝까지 붙잡는다). Relaunching은 셸이 닫히므로 놓지 않는다.
//
// 사용 예(ProjectRebuildWindow):
//   if (!gate_.Acquire()) { /* Building·기다림 표시 */ return; }
//   LaunchTool();
//   ... Tick: if (gate_.TakeReady()) { LaunchTool(); }
//   ... 단계를 바꿀 때마다·빌드가 끝날 때: gate_.Update(phase_, rebuild_.State() == Running);
//
// 수명: save는 이 객체보다 오래 살거나 null이다. UI 스레드 전용이다.
class ProjectRebuildToolGate final {
public:
    // 저장 compile을 단다(없으면 null — 붙잡을 것이 없다).
    void SetSave(ShellSparksSave* save) noexcept {
        save_ = save;
    }

    // 빌드 도구를 쓰려 한다: 저장 compile을 붙잡는다. 지금 띄워도 되면 참, 저장 compile 도구가
    // 끝나기를 기다려야 하면 거짓이다(Waiting).
    bool Acquire() noexcept;

    // 기다리던 저장 compile 도구가 끝났으면 기다림을 풀고 참이다(한 번만).
    bool TakeReady() noexcept;

    // 창 단계나 빌드 도구 상태가 바뀌었다(놓을 때면 놓는다 — 기다림도 끝낸다).
    void Update(ProjectRebuildPhase phase, bool toolRunning) noexcept;

    // 저장 compile 도구가 끝나기를 기다리는지다.
    bool IsWaiting() const noexcept {
        return waiting_;
    }

    // 저장 compile을 붙잡았는지다.
    bool IsHeld() const noexcept {
        return held_;
    }

private:
    ShellSparksSave* save_ = nullptr;
    bool held_ = false;
    bool waiting_ = false;
};

} // namespace rocks::editor
