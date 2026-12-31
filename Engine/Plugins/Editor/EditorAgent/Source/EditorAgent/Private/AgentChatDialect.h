#pragma once

#include "AgentChatCommand.h"
#include "AgentChatSignal.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 에이전트 프로그램과 말하는 규격이다. 프로그램을 띄우거나 읽고 쓰지 않는다. 보낼 줄은 out 뒤에
// '\n'까지 붙여 쓰고, 받은 줄은 신호로 바꾼다. out에 쓴 것은 부른 쪽이 바로 보낸다.
//
// 실패는 모두 할당 오류다. 모르는 줄은 건너뛴다(판이 오르며 종류가 는다).
//
// 사용 예:
//   StringBuilder<1024> out(allocator);
//   (void)dialect.Open(command, out);           // 프로그램을 띄운 바로 뒤
//   (void)dialect.Say("Hello", out);            // 준비되기 전이어도 된다
//   (void)dialect.Read(line, signals, out);     // 받은 줄마다
class AgentChatDialect {
public:
    virtual ~AgentChatDialect() noexcept = default;

    // 새 프로그램과 말하기 시작한다. 앞 프로그램의 상태는 버린다.
    virtual Result<void> Open(const AgentChatCommand& command, StringBuilderBase& out) noexcept = 0;
    virtual Result<void> Say(StringView text, StringBuilderBase& out) noexcept = 0;
    virtual Result<void> Read(StringView line, Array<AgentChatSignal>& signals,
                              StringBuilderBase& out) noexcept = 0;
    // 가장 먼저 온 Permission에 option번째로 답한다. 없는 번호면 거절이다.
    virtual Result<void> Answer(usize option, StringBuilderBase& out) noexcept = 0;
    // 답을 그만하라고 말한다. 거짓이면 그런 말이 없으므로 프로그램을 끝내야 한다. 참이면 Finished가
    // 온다.
    virtual bool Cancel(StringBuilderBase& out) noexcept = 0;
};

} // namespace rocks::editor
