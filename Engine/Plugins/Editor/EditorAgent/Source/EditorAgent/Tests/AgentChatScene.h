#pragma once

#include "../Private/AgentChat.h"
#include "AgentChatFakeLink.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/Test.h>

namespace rocks::agent_chat_test {

// 시험이 정하는 시각이다. 시험은 한 번에 하나만 돈다.
struct FakeTime {
    static uint64& Now() noexcept {
        static uint64 now = 1000;
        return now;
    }

    static uint64 Milliseconds() noexcept {
        return Now();
    }

    static DateTime Date() noexcept {
        return {};
    }
};

// 프로그램이 할 말을 시험이 대신 넣는 대화 하나다.
struct ChatScene {
    explicit ChatScene(bool useAcp) noexcept : acp(useAcp) {
        FakeTime::Now() = 1000;
    }

    editor::AgentChatProblem Prepare(editor::AgentChatCommand& command) noexcept {
        command.acp = acp;
        command.editorProcess = 42;
        bypassed = command.bypass;
        const bool made =
            resumed.TryAssign(command.session.View()) &&
            command.bridge.TryAssign("/engine/RocksAgent") &&
            command.directory.TryAssign("/project") && command.token.TryAssign("tok") &&
            command.introduction.TryAssign(introduction) && command.shown.TryAssign("/bin/agent");
        return made ? problem : editor::AgentChatProblem::Failed;
    }

    bool Send(StringView text) noexcept {
        return chat.Send(text, Array<editor::AgentChatAttachment>(allocator));
    }

    // 프로그램이 line을 쓴 것처럼 한다.
    bool Hear(StringView line) noexcept {
        const bool put = link.Say(line);
        chat.Update();
        return put;
    }

    // 마지막으로 보낸 요청에 답한다. body는 응답 객체다.
    bool ReplyToClaude(StringView body) noexcept {
        StringBuilder<512> line(allocator);
        line.Append(R"({"type":"control_response","response":{"subtype":"success","request_id":")")
            .Append(link.LastText("\"control_request\",\"request_id\":\"", "\""))
            .Append(R"(","response":)")
            .Append(body)
            .Append("}}");
        return line.Status() && Hear(line.View());
    }

    bool ReplyToAcp(StringView result) noexcept {
        StringBuilder<512> line(allocator);
        line.Append(R"({"jsonrpc":"2.0","id":)")
            .Append(link.LastText("\"id\":", ","))
            .Append(R"(,"result":)")
            .Append(result)
            .Append("}");
        return line.Status() && Hear(line.View());
    }

    // ACP의 마지막 요청이 실패한다. error는 JSON-RPC의 오류 객체다.
    bool ReplyWithError(StringView error) noexcept {
        StringBuilder<512> line(allocator);
        line.Append(R"({"jsonrpc":"2.0","id":)").Append(link.LastText("\"id\":", ","));
        line.Append(R"(,"error":)").Append(error).Append("}");
        return line.Status() && Hear(line.View());
    }

    // 띄운 프로그램을 말할 수 있는 데까지 이끈다.
    bool Ready() noexcept {
        if (!acp) {
            return ReplyToClaude(Models) &&
                   ReplyToClaude(R"({"applied":{"model":"big-1","effort":"high"}})");
        }

        return ReplyToAcp(R"({"protocolVersion":1,"agentCapabilities":{}})") &&
               ReplyToAcp(R"({"sessionId":"s1"})");
    }

    bool FinishTurn() noexcept {
        return acp ? FinishTurnAs("end_turn")
                   : Hear(R"({"type":"result","subtype":"success","is_error":false})");
    }

    // ACP의 차례를 끝낸다. 말을 보낸 뒤 다른 요청을 보냈어도 말의 답이다.
    bool FinishTurnAs(StringView reason) noexcept {
        StringBuilder<256> line(allocator);
        const StringView id = link.LastTextBefore("\"method\":\"session/prompt\"", "\"id\":", ",");
        line.Append(R"({"jsonrpc":"2.0","id":)").Append(id);
        line.Append(R"(,"result":{"stopReason":")").Append(reason).Append("\"}}");
        return line.Status() && Hear(line.View());
    }

    const editor::AgentChatEntry& Last() const noexcept {
        return chat.Entries()[chat.Entries().Size() - 1];
    }

    usize Count(editor::AgentChatEntryKind kind) const noexcept {
        usize count = 0;
        for (const editor::AgentChatEntry& entry : chat.Entries()) {
            count += entry.kind == kind ? 1 : 0;
        }

        return count;
    }

    static constexpr StringView Models =
        R"({"models":[{"value":"default","displayName":"Default","resolvedModel":"big-1",)"
        R"("supportsAutoMode":true,"supportedEffortLevels":["low","high"]},)"
        R"({"value":"small","displayName":"Small","resolvedModel":"small-1"}]})";

    SystemAllocator allocator;
    bool acp;
    bool bypassed = false;
    StringView introduction;
    String resumed{allocator};
    editor::AgentChatProblem problem = editor::AgentChatProblem::None;
    FakeLink link{allocator};
    editor::AgentChat chat{allocator, link,
                           editor::AgentChat::Prepare::CreateRaw(this, &ChatScene::Prepare),
                           editor::AgentChatClock{&FakeTime::Milliseconds, &FakeTime::Date}};
};

} // namespace rocks::agent_chat_test
