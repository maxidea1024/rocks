#pragma once

#include <Base/Types.h>
#include <Localization/Text.h>

namespace rocks::editor {

class EditorLevelSession;

// LevelScriptWaitTask::Try의 결과다.
enum class LevelScriptWaitResult : uint8 {
    // 아직 할 수 없다. 다음 프로그램이 적용되면 다시 해 본다.
    Pending,
    // World가 바쁘다. 다음 프레임에 다시 해 본다.
    Busy,
    // 했다. 알림을 성공으로 끝낸다.
    Done,
    // 다시 해도 되지 않는다. 알림을 실패로 끝낸다.
    Failed,
    // 할 까닭이 없어졌다. 조용히 끝낸다.
    Obsolete
};

// 저장한 원문이 컴파일되면 할 일이다(LevelScriptWait가 쥔다 — Docs/Design/LevelScript 11.10절
// "열기 명령", "참조와 이벤트 추가"). UI 스레드 전용이다.
class LevelScriptWaitTask {
public:
    virtual ~LevelScriptWaitTask() = default;

    // 기다리는 동안과 한 뒤의 알림 글이다.
    virtual Text WaitingText() const noexcept = 0;
    virtual Text DoneText() const noexcept = 0;

    // Failed로 끝난 알림의 글이다. Failed를 돌려주지 않는 일은 비워 둔다.
    virtual Text FailedText() const noexcept {
        return {};
    }

    // 사용자가 그사이 다른 것을 골라 할 까닭이 없어졌는지다. 프레임마다 묻는다. levels에 기다리던
    // 레벨이 열려 있다.
    virtual bool IsObsolete(EditorLevelSession& levels) const noexcept = 0;

    // 컴파일된 프로그램으로 일을 해 본다. levels에 기다리던 레벨이 열려 있고 Transaction과
    // Tryout은 없다. Pending이나 Failed의 까닭이 있으면 problem에 둔다.
    virtual LevelScriptWaitResult Try(EditorLevelSession& levels, Text& problem) noexcept = 0;
};

} // namespace rocks::editor
