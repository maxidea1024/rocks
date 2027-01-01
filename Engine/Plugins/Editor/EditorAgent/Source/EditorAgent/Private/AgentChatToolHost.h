#pragma once

#include "AgentChatConnections.h"
#include "AgentToolHost.h"
#include "AgentTools.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 도구 앞의 문이다(Docs/Design/EditorAgent/02-AssistantChat.ko.md 2.4절). 대화의 모드가 막으면
// 거절하고, 묻는 모드면 사용자가 정할 때까지 답을 미룬다. 레벨을 고친 것은 그 대화의 차례에 적는다.
//
// 밖에서 붙은 에이전트는 대화가 없으므로 문이 없다. 다만 Plan으로 일하는 대화가 있는 동안에는
// 사용자에게 묻는다. 그 대화의 에이전트가 새로 붙어 문을 피하지 못하게 한다.
//
// 게임 스레드 전용이다. tools와 chats는 이 객체보다 오래 산다.
//
// 사용 예:
//   AgentChatToolHost host(allocator, tools, library);
//   AgentProtocol protocol(allocator, host);
//   host.Update(now);   // 프레임마다
//   for (const AgentFinishedCall& call : host.Finished()) { protocol.Finish(call, ...); }
//   host.ClearFinished();
class AgentChatToolHost final : public AgentToolHost {
public:
    // 밖에서 붙을 수 있는 에이전트의 수다.
    static constexpr usize MaxOutsideConnections = 4;

    AgentChatToolHost(Allocator& allocator, AgentTools& tools,
                      AgentChatConnections& chats) noexcept;
    AgentChatToolHost(const AgentChatToolHost&) = delete;
    AgentChatToolHost& operator=(const AgentChatToolHost&) = delete;

    Span<const AgentTool> Tools() const noexcept override;
    void WriteInstructions(uint64 connection, StringBuilderBase& out) noexcept override;
    AgentCallStatus Call(const AgentCall& call, StringBuilderBase& out) noexcept override;
    void Cancel(uint64 ticket) noexcept override;
    bool Identify(uint64 connection, StringView token) noexcept override;

    // 처음 말하는 연결을 센다. 밖에서 붙은 것이 너무 많으면 거짓이고 부른 쪽이 끊는다.
    bool Admit(uint64 connection) noexcept;
    // 끊긴 연결을 잊는다. 미룬 부름은 프로토콜이 먼저 거둔다.
    void Forget(uint64 connection) noexcept;

    // 허락받은 부름을 실행하고 기다리던 그림을 나아가게 한다. 사용자가 고치는 중이면 실행은 다음에
    // 한다. now는 커지기만 하는 ms다.
    void Update(uint64 now) noexcept;
    // Update가 할 일이나 보낼 답이 있는지다.
    bool NeedsUpdate() const noexcept;

    Span<const AgentFinishedCall> Finished() const noexcept {
        return finished_.View();
    }

    void ClearFinished() noexcept {
        finished_.Clear();
    }

private:
    // 답을 미룬 부름이다.
    struct Held {
        explicit Held(Allocator& allocator) noexcept
            : name(allocator), arguments(allocator), toolUse(allocator) {
        }

        uint64 connection = 0;
        uint64 ticket = 0;
        // 물은 대화와 그 물음의 번호다. 묻지 않았으면 0이다.
        AgentChat* asked = nullptr;
        uint64 request = 0;
        // 부를 때 열려 있던 World다.
        uint64 world = 0;
        bool allowed = false;
        String name;
        String arguments;
        String toolUse;
    };

    // 그림을 기다리는 부름이다. 다 되면 대화의 도구 줄에도 보인다.
    struct Picture {
        explicit Picture(Allocator& allocator) noexcept : toolUse(allocator) {
        }

        uint64 connection = 0;
        uint64 ticket = 0;
        String toolUse;
    };

    AgentCallStatus Run(const AgentCall& call, StringBuilderBase& out) noexcept;
    void KeepPicture(const AgentCall& call) noexcept;
    void ForgetPicture(uint64 ticket) noexcept;
    // 끝난 그림을 그것을 부른 대화에 보인다.
    void ShowPicture(const AgentFinishedCall& call) noexcept;
    // 부름을 옮겨 적고 미룬다. chat이 있으면 그 대화에서 묻는다.
    AgentCallStatus Hold(const AgentCall& call, AgentChat* chat, StringBuilderBase& out) noexcept;
    bool Ask(Held& held, const AgentCall& call, AgentChat& chat) noexcept;
    // 부른 연결의 대화가 지금 레벨에서 한 거래를 붙인 부름이다. done은 부르는 동안 산다.
    AgentCall WithDone(const AgentCall& call, Array<uint64>& done) noexcept;
    void RunHeld(const Held& held) noexcept;
    void Finish(uint64 ticket, bool failed, StringView text) noexcept;
    usize IndexOf(uint64 ticket) const noexcept;
    void OnAnswered(uint64 ticket, AgentChatAnswerRole role, StringView note) noexcept;

    Allocator& allocator_;
    AgentTools& tools_;
    AgentChatConnections& chats_;
    Array<Held> held_;
    Array<Picture> pictures_;
    Array<AgentFinishedCall> finished_;
    Array<uint64> known_;
};

} // namespace rocks::editor
