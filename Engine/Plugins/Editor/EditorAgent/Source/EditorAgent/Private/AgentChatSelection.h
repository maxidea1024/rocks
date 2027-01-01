#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

// 고를 수 있는 에이전트 하나다.
struct AgentChatAgent {
    explicit AgentChatAgent(Allocator& allocator) noexcept : name(allocator), command(allocator) {
    }

    String name;
    // ACP로 말하게 띄우는 명령줄이다. 비면 Claude Code다.
    String command;
};

// 대화 창이 고를 에이전트 목록과 고른 것이다. 처음부터 있는 것 뒤에 사용자 설정
// (AgentChatUserSettings)이 더한 것이 온다. 고른 것은 사용자 설정에 저장한다.
//
// 게임 스레드 전용이다.
//
// 사용 예:
//   AgentChatSelection agents(allocator);
//   if (agents.Update(services->settings)) { chat.Clear(); }   // 프레임마다
//   StringView command = agents.Chosen().command.View();
class AgentChatSelection final {
public:
    explicit AgentChatSelection(Allocator& allocator) noexcept;
    AgentChatSelection(const AgentChatSelection&) = delete;
    AgentChatSelection& operator=(const AgentChatSelection&) = delete;

    // 설정을 다시 읽는다. 고른 에이전트가 바뀌었으면(이름이나 명령) 참이다. config는 다음
    // Update까지 유효해야 한다. nullptr이면 처음부터 있는 것만 있고 고른 것은 이번 실행 동안만
    // 남는다.
    bool Update(config::ConfigContext* config) noexcept;
    // index번째를 고르고 저장한다. 다음 Update가 참을 돌려준다.
    void Choose(usize index) noexcept;

    // 메모리가 모자라 목록을 만들지 못한 때가 아니면 비지 않는다.
    Span<const AgentChatAgent> Agents() const noexcept {
        return agents_.View();
    }

    // name의 에이전트를 설치하는 명령이나 안내 주소다. 모르면 빈 글이다.
    static StringView InstallHelp(StringView name) noexcept;

    // 터미널에 붙여 넣어 로그인하는 명령을 쓴다. command는 그 대화의 명령줄이고 program은 띄운
    // 프로그램의 표기(AgentChat::ProgramShown)다. 모르면 아무것도 쓰지 않는다.
    static void WriteSignIn(StringView name, StringView command, StringView program,
                            StringBuilderBase& out) noexcept;

    usize ChosenIndex() const noexcept;
    const AgentChatAgent& Chosen() const noexcept {
        return chosen_;
    }

    // 목록이나 고른 것이 바뀔 때마다 커진다.
    uint64 Revision() const noexcept {
        return revision_;
    }

private:
    bool ReadList(config::ConfigContext* config, Array<AgentChatAgent>& out) noexcept;

    Allocator& allocator_;
    config::ConfigContext* config_ = nullptr;
    Array<AgentChatAgent> agents_;
    AgentChatAgent chosen_;
    // 설정이 없거나 저장하지 못했을 때 고른 이름이다.
    String unsaved_;
    uint64 revision_ = 1;
    // 프로젝트가 정한 에이전트를 쓰지 않음을 이미 알렸다.
    bool ignoredNoted_ = false;
};

} // namespace rocks::editor
