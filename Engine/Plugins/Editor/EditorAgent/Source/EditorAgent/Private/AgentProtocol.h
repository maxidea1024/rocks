#pragma once

#include "AgentToolHost.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 요청마다 판을 싣는 MCP 판이다(initialize가 없다).
inline constexpr StringView AgentModernVersion = "2026-07-28";
// initialize로 시작하는 MCP 판이다. 앞이 가장 새 판이다.
inline constexpr StringView AgentLegacyVersions[] = {"2025-11-25", "2025-06-18", "2025-03-26",
                                                     "2024-11-05"};

// MCP(Model Context Protocol) 서버의 말하기 쪽이다. 메시지 한 줄을 읽어 답 한 줄을 쓴다. 연결마다
// 기억하는 것은 미룬 부름뿐이므로 두 세대(요청마다 판을 싣는 쪽, initialize로 시작하는 쪽)를 한 객체가
// 받는다.
//
// 사용 예:
//   AgentProtocol protocol(allocator, tools);
//   StringBuilder<1024> answer(allocator);
//   if (protocol.Handle(connection, line, answer) == AgentProtocol::Outcome::Answered) {
//       (void)server.Send(connection, answer.View());
//   }
class AgentProtocol final {
public:
    AgentProtocol(Allocator& allocator, AgentToolHost& host) noexcept;
    AgentProtocol(const AgentProtocol&) = delete;
    AgentProtocol& operator=(const AgentProtocol&) = delete;

    enum class Outcome : uint8 {
        Answered,  // answer를 보낸다
        Silent,    // 보낼 것이 없다(알림, 미룬 답, 할당 실패)
        Refused    // 이 연결을 끊는다
    };

    // message에 답한다. answer는 줄바꿈이 없는 한 줄이다. 할당 실패는 로그를 남기고 Silent다.
    Outcome Handle(uint64 connection, StringView message, StringBuilderBase& answer) noexcept;
    // 미룬 부름의 답을 쓴다. 거두었거나 연결이 끊긴 부름이면 거짓이다. 참이면 connection에 보낸다.
    bool Finish(const AgentFinishedCall& call, uint64& connection,
                StringBuilderBase& answer) noexcept;
    // 끊긴 연결의 미룬 부름을 모두 거둔다.
    void Forget(uint64 connection) noexcept;

private:
    class Reply;
    struct Request;

    // 답을 미루는 부름 하나다.
    struct Pending {
        explicit Pending(Allocator& allocator) noexcept : id(allocator) {
        }

        uint64 connection = 0;
        uint64 ticket = 0;
        // 요청의 ID를 JSON 그대로 적은 것이다.
        String id;
    };

    // 답을 미뤘으면 거짓이다.
    bool Dispatch(uint64 connection, const Request& request, Reply& reply) noexcept;
    void Initialize(uint64 connection, const Request& request, Reply& reply) noexcept;
    void Discover(uint64 connection, Reply& reply) noexcept;
    void ListTools(const Request& request, Reply& reply) noexcept;
    // 답을 미뤘으면 거짓이다.
    bool CallTool(uint64 connection, const Request& request, Reply& reply) noexcept;
    void Cancel(uint64 connection, JsonValue params) noexcept;
    bool Notified(uint64 connection, const Request& request) noexcept;
    static void WriteCallResult(Reply& reply, bool failed, StringView text,
                                StringView image) noexcept;
    bool Close(uint64 connection, Reply& reply, const StringBuilderBase& line,
               StringBuilderBase& answer) noexcept;
    void WriteInstructions(uint64 connection, Reply& reply) noexcept;

    Allocator& allocator_;
    AgentToolHost& host_;
    Array<Pending> pending_;
    uint64 lastTicket_ = 0;
};

} // namespace rocks::editor
