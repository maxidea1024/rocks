#pragma once

#include <Core/Text/StringView.h>

// session의 모듈이 게임 것인지 밖에서 들어온 것인지와, 내리는 중인지다(Docs/Design/
// SparksRelease.ko.md 7.6절).
namespace rocks {

enum class ScriptModuleStanding : uint8 {
    // 게임이 가진 모듈이다. 출처를 두지 않은 session의 모듈은 모두 이것이다.
    Game,
    // 게임 밖에서 적재한 모듈이다. 그 클래스의 Actor는 World 상태로 저장하지 않는다.
    External,
    // 내리는 중인 외부 모듈이다. 그 클래스의 객체를 새로 만들지 못한다(ShuttingDown).
    Closing
};

// 모듈 경로의 상태를 답하는 쪽이다. query가 null이면 모든 모듈이 Game이다. context는 이 값을 둔
// session보다 오래 살거나 먼저 빈 값으로 바꾼다. query는 게임 스레드에서 객체를 만들 때마다 불릴 수
// 있으므로 할당하지 않는다.
//
// 사용 예:
//   session.SetModuleStandingSource({&FindStanding, &modules});
struct ScriptModuleStandingSource {
    ScriptModuleStanding (*query)(void* context, StringView path) noexcept = nullptr;
    void* context = nullptr;
};

} // namespace rocks
