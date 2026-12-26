#pragma once

#include <Core/Result.h>

namespace rocks {

class TraceSession;

// trace 채널 `abilities`와 기록의 형 둘을 올리고 내린다(Docs/Design/Abilities 11.1.3절).
//
// Abilities.Effect는 효과의 알림과 거절이고, Abilities.Ability는 능력의 알림이다. 어떤 일인지,
// 까닭, 누구의 것인지는 모두 읽을 수 있는 글이다. 채널은 꺼진 채로 올라간다. `--trace=abilities`나
// 콘솔의 `trace.enable abilities`로 켠다. 명령줄은 이 모듈이 시작하기 전에 읽히지만, 세션이
// 기억했다가 채널이 올라올 때 켠다.
//
// Abilities 모듈이 시작할 때 실행 중인 세션에 올리므로 게임은 부를 일이 없다. 스스로 만든
// 세션(시험, 도구)에 올릴 때 쓴다. 한 프로세스에서 한 세션에만 올릴 수 있다.
//
// 사용 예:
//   TraceSession session;
//   session.Start(settings);
//   RegisterAbilityTraceTypes(session);
//   session.SetChannelEnabled(StringView("abilities"), true);
//   ...
//   UnregisterAbilityTraceTypes(session);
//
// 오류: 세션의 등록 오류다. 이미 올렸으면 AlreadyExists다. 실패하면 올린 것을 되돌린다.
ROCKS_ABILITIES_API Result<void> RegisterAbilityTraceTypes(TraceSession& session) noexcept;

// 오류: 세션의 해제 오류다. 올리지 않았으면 NotFound다.
ROCKS_ABILITIES_API Result<void> UnregisterAbilityTraceTypes(TraceSession& session) noexcept;

} // namespace rocks
