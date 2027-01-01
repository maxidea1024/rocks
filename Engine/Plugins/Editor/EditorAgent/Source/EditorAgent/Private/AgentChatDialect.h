#pragma once

#include "AgentChatCommand.h"
#include "AgentChatRequest.h"
#include "AgentChatSay.h"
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
//   (void)dialect.Open(command, out);              // 프로그램을 띄운 바로 뒤
//   (void)dialect.Read(line, signals, out);        // 받은 줄마다. Ready가 오면 말할 수 있다
//   (void)dialect.Say({.text = "Hello"}, out);
class AgentChatDialect {
public:
    virtual ~AgentChatDialect() noexcept = default;

    // 새 프로그램과 말하기 시작한다. 앞 프로그램의 상태는 버린다.
    virtual Result<void> Open(const AgentChatCommand& command, StringBuilderBase& out) noexcept = 0;
    // Ready 신호가 온 뒤에만 부른다. 답이 끝나면 Finished가 온다.
    virtual Result<void> Say(const AgentChatSay& say, StringBuilderBase& out) noexcept = 0;
    virtual Result<void> Read(StringView line, Array<AgentChatSignal>& signals,
                              StringBuilderBase& out) noexcept = 0;
    // Asked로 온 물음에 답한다. answer는 request.answers의 하나이고 nullptr이면 답하지 않겠다는
    // 뜻이다. note는 거절하는 까닭이다(받지 않는 규격은 버린다). 이미 끝난 물음이면 아무 일도 없다.
    virtual Result<void> Answer(const AgentChatRequest& request, const AgentChatAnswer* answer,
                                StringView note, StringBuilderBase& out) noexcept = 0;
    // Options로 온 선택을 바꾼다. 결과는 OptionSet이나 OptionRefused로 온다.
    virtual Result<void> Choose(StringView option, StringView value,
                                StringBuilderBase& out) noexcept = 0;
    // about에 맞는 제목을 지어 달라고 한다. 되면 Title이 온다. 지을 수 없으면 아무 일도 없다.
    virtual Result<void> NameChat(StringView about, StringBuilderBase& out) noexcept = 0;
    // 답을 그만하라고 말한다. 거짓이면 그런 말을 할 수 없으므로 프로그램을 끝내야 한다. 참이면
    // Finished가 온다.
    virtual bool Cancel(StringBuilderBase& out) noexcept = 0;
    // 그림을 받는지다. Ready 뒤에 정해진다.
    virtual bool TakesImages() const noexcept = 0;
    // 프로그램을 끝냈다가 같은 대화를 이을 수 있는지다. Ready 뒤에 정해진다.
    virtual bool CanResume() const noexcept = 0;
};

} // namespace rocks::editor
