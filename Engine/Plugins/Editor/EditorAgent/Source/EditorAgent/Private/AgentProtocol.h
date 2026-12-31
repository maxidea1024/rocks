#pragma once

#include "AgentToolHost.h"

#include <Core/Memory/Allocator.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 요청마다 판을 싣는 MCP 판이다(initialize가 없다).
inline constexpr StringView AgentModernVersion = "2026-07-28";
// initialize로 시작하는 MCP 판이다. 앞이 가장 새 판이다.
inline constexpr StringView AgentLegacyVersions[] = {"2025-11-25", "2025-06-18", "2025-03-26",
                                                     "2024-11-05"};

// MCP(Model Context Protocol) 서버의 말하기 쪽이다. 메시지 한 줄을 읽어 답 한 줄을 쓴다. 연결마다
// 기억하는 것이 없으므로 두 세대(요청마다 판을 싣는 쪽, initialize로 시작하는 쪽)를 한 객체가
// 받는다.
//
// 사용 예:
//   AgentProtocol protocol(allocator, tools);
//   StringBuilder<1024> answer(allocator);
//   if (protocol.Handle(connection, line, answer)) { (void)server.Send(connection, answer.View());
//   }
class AgentProtocol final {
public:
    AgentProtocol(Allocator& allocator, AgentToolHost& host) noexcept;
    AgentProtocol(const AgentProtocol&) = delete;
    AgentProtocol& operator=(const AgentProtocol&) = delete;

    // message에 답한다. answer는 줄바꿈이 없는 한 줄이다. 답이 없는 메시지(알림)면 거짓이다. 할당
    // 실패도 거짓이다(로그를 남긴다).
    bool Handle(uint64 connection, StringView message, StringBuilderBase& answer) noexcept;

private:
    class Reply;
    struct Request;

    void Dispatch(uint64 connection, const Request& request, Reply& reply) noexcept;
    void Initialize(uint64 connection, const Request& request, Reply& reply) noexcept;
    void Discover(uint64 connection, Reply& reply) noexcept;
    void ListTools(const Request& request, Reply& reply) noexcept;
    void CallTool(uint64 connection, const Request& request, Reply& reply) noexcept;
    void WriteInstructions(uint64 connection, Reply& reply) noexcept;

    Allocator& allocator_;
    AgentToolHost& host_;
};

} // namespace rocks::editor
