#include "AgentChatFakeLink.h"

#include "../Private/AgentChat.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;

// 대화 창의 대화 시험이다: Claude Code의 줄, ACP의 차례, 허락, 멈춤, 끝난 프로그램.
namespace agent_chat_tests_file {

using editor::AgentChat;
using editor::AgentChatEntryKind;
using editor::AgentChatFault;
using editor::AgentChatProblem;

namespace {

struct ChatScene {
    explicit ChatScene(bool useAcp) noexcept : acp(useAcp) {
    }

    AgentChatProblem Prepare(StringView session, editor::AgentChatCommand& command) noexcept {
        command.acp = acp;
        command.editorProcess = 42;
        const bool made = command.bridge.TryAssign("/engine/RocksAgent") &&
                          command.directory.TryAssign("/project") &&
                          command.session.TryAssign(session);
        return made ? problem : AgentChatProblem::Failed;
    }

    // 프로그램이 line을 쓴 것처럼 한다.
    bool Hear(StringView line) noexcept {
        const bool put = link.Say(line);
        chat.Update();
        return put;
    }

    const editor::AgentChatEntry& Last() const noexcept {
        return chat.Entries()[chat.Entries().Size() - 1];
    }

    // ACP 대화를 준비된 데까지 이끈다. 첫 말을 보낸 뒤 부른다.
    bool Greet() noexcept {
        return Hear(
                   R"({"jsonrpc":"2.0","id":1,"result":{"protocolVersion":1,"agentCapabilities":{}}})") &&
               Hear(R"({"jsonrpc":"2.0","id":2,"result":{"sessionId":"s1"}})");
    }

    SystemAllocator allocator;
    bool acp;
    AgentChatProblem problem = AgentChatProblem::None;
    agent_chat_test::FakeLink link{allocator};
    AgentChat chat{allocator, link, AgentChat::Prepare::CreateRaw(this, &ChatScene::Prepare)};
};

} // namespace

TEST(AgentChat_ShowsClaudeAnswerAsWritten) {
    ChatScene scene(false);
    CHECK(!scene.chat.Send("   "));
    REQUIRE(scene.chat.Send(" Add a \"lamp\" "));
    CHECK(scene.link.TookSent("{\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":\"Add "
                              "a \\\"lamp\\\"\"}}\n"));
    CHECK(!scene.chat.Send("again"));

    REQUIRE(scene.Hear(
        R"({"type":"system","subtype":"init","session_id":"a","mcp_servers":[{"name":"rocks","status":"connected"}]})"));
    REQUIRE(scene.Hear(
        R"({"type":"stream_event","event":{"delta":{"type":"text_delta","text":"Do"}}})"));
    REQUIRE(scene.Hear(
        R"({"type":"stream_event","event":{"delta":{"type":"text_delta","text":"ne"}}})"));
    REQUIRE(scene.chat.Entries().Size() == 2);
    CHECK(scene.Last().kind == AgentChatEntryKind::Agent);
    CHECK(scene.Last().text.View() == "Done");

    REQUIRE(scene.Hear(
        R"({"type":"assistant","message":{"content":[{"type":"text","text":"Done."},{"type":"tool_use","name":"mcp__rocks__edit","input":{"a":1}}]}})"));
    REQUIRE(scene.chat.Entries().Size() == 3);
    CHECK(scene.chat.Entries()[1].text.View() == "Done.");
    CHECK(scene.Last().kind == AgentChatEntryKind::Tool);
    CHECK(scene.Last().text.View().StartsWith("edit {"));

    REQUIRE(scene.Hear(
        R"({"type":"result","subtype":"success","is_error":false,"usage":{"input_tokens":5,"cache_read_input_tokens":90,"cache_creation_input_tokens":10,"output_tokens":7}})"));
    CHECK(!scene.chat.IsWaiting());
    CHECK(scene.chat.LastTokens().read == 105);
    CHECK(scene.chat.LastTokens().cached == 90);
    CHECK(scene.chat.LastTokens().written == 7);
    CHECK(scene.link.running);
}

TEST(AgentChat_TellsWhyClaudeCouldNotAnswer) {
    ChatScene scene(false);
    REQUIRE(scene.chat.Send("hi"));
    REQUIRE(scene.Hear(
        R"({"type":"system","subtype":"init","session_id":"a","mcp_servers":[{"name":"rocks","status":"failed"}]})"));
    CHECK(scene.Last().fault == AgentChatFault::NoEditor);
    REQUIRE(scene.Hear(R"({"type":"system","subtype":"api_retry","error":"overloaded"})"));
    CHECK(scene.chat.IsRetrying());
    REQUIRE(scene.Hear(
        R"({"type":"result","subtype":"success","is_error":true,"result":"Please run /login"})"));
    CHECK(scene.Last().fault == AgentChatFault::Reported);
    CHECK(scene.Last().text.View() == "Please run /login");
    CHECK(!scene.chat.IsWaiting());
    CHECK(!scene.chat.IsRetrying());
}

TEST(AgentChat_OpensAcpSessionThenSends) {
    ChatScene scene(true);
    REQUIRE(scene.chat.Send("hello"));
    // 준비되기 전에는 인사만 보낸다.
    CHECK(!scene.link.sent.View().Contains("hello"));
    CHECK(scene.link.TookSent("\"method\":\"initialize\""));
    // 셸이 쓴 줄은 건너뛴다.
    REQUIRE(scene.Hear("Welcome to zsh"));
    REQUIRE(scene.Hear(
        R"({"jsonrpc":"2.0","id":1,"result":{"protocolVersion":1,"agentCapabilities":{}}})"));
    CHECK(scene.link.sent.View().Contains(R"("cwd":"/project")"));
    CHECK(scene.link.sent.View().Contains(
        R"("command":"/engine/RocksAgent","args":["--process","42"],"env":[])"));
    CHECK(scene.link.TookSent("\"method\":\"session/new\""));
    REQUIRE(scene.Hear(R"({"jsonrpc":"2.0","id":2,"result":{"sessionId":"s1"}})"));
    CHECK(scene.link.TookSent(
        R"("params":{"sessionId":"s1","prompt":[{"type":"text","text":"hello"}]})"));

    REQUIRE(scene.Hear(
        R"({"jsonrpc":"2.0","method":"session/update","params":{"sessionId":"s1","update":{"sessionUpdate":"tool_call","toolCallId":"t","title":"Read level"}}})"));
    CHECK(scene.Last().text.View() == "Read level");
    REQUIRE(scene.Hear(
        R"({"jsonrpc":"2.0","method":"session/update","params":{"sessionId":"s1","update":{"sessionUpdate":"agent_message_chunk","content":{"type":"text","text":"Hi"}}}})"));
    CHECK(scene.Last().text.View() == "Hi");
    REQUIRE(scene.Hear(R"({"jsonrpc":"2.0","id":3,"result":{"stopReason":"end_turn"}})"));
    CHECK(!scene.chat.IsWaiting());

    // 다음 말은 바로 간다.
    REQUIRE(scene.chat.Send("more"));
    CHECK(scene.link.TookSent("\"method\":\"session/prompt\""));
    REQUIRE(scene.Hear(R"({"jsonrpc":"2.0","id":4,"result":{"stopReason":"refusal"}})"));
    CHECK(scene.Last().fault == AgentChatFault::StoppedEarly);
    CHECK(scene.link.starts == 1);
}

TEST(AgentChat_AsksUserForAcpPermission) {
    ChatScene scene(true);
    REQUIRE(scene.chat.Send("hello"));
    REQUIRE(scene.Greet());
    scene.link.sent.Clear();
    REQUIRE(scene.Hear(
        R"({"jsonrpc":"2.0","id":"q-1","method":"session/request_permission","params":{"sessionId":"s1","toolCall":{"toolCallId":"t","title":"rm file"},"options":[{"optionId":"y","name":"Allow","kind":"allow_once"},{"optionId":"n","name":"Reject","kind":"reject_once"}]}})"));
    REQUIRE(scene.Hear(
        R"({"jsonrpc":"2.0","id":7,"method":"session/request_permission","params":{"sessionId":"s1","toolCall":{"toolCallId":"u"},"options":[{"optionId":"z","name":"Ok","kind":"allow_once"}]}})"));
    // 대신 답하지 않는다.
    CHECK(scene.link.sent.IsEmpty());
    REQUIRE(scene.chat.Request() != nullptr);
    CHECK(scene.chat.Request()->title.View() == "rm file");
    REQUIRE(scene.chat.Request()->options.Size() == 2);
    CHECK(scene.chat.Request()->options[1].View() == "Reject");

    scene.chat.Answer(1);
    CHECK(scene.link.TookSent(
        "{\"jsonrpc\":\"2.0\",\"id\":\"q-1\",\"result\":{\"outcome\":{\"outcome\":\"selected\","
        "\"optionId\":\"n\"}}}\n"));
    REQUIRE(scene.chat.Request() != nullptr);
    CHECK(scene.chat.Request()->title.View() == "u");

    // 멈추면 남은 물음은 취소로 답하고 에이전트가 끝내기를 기다린다.
    scene.chat.Stop();
    CHECK(scene.chat.Request() == nullptr);
    CHECK(scene.chat.IsStopping());
    CHECK(
        scene.link.sent.View().Contains(R"("id":7,"result":{"outcome":{"outcome":"cancelled"}})"));
    CHECK(scene.link.TookSent("\"method\":\"session/cancel\""));
    REQUIRE(scene.Hear(R"({"jsonrpc":"2.0","id":3,"result":{"stopReason":"cancelled"}})"));
    CHECK(!scene.chat.IsWaiting());
    CHECK(scene.link.running);

    // 물을 수 없는 요청은 거절한다.
    REQUIRE(scene.Hear(R"({"jsonrpc":"2.0","id":9,"method":"fs/read_text_file","params":{}})"));
    CHECK(scene.link.TookSent("\"code\":-32601"));
}

TEST(AgentChat_EndsAgentThatDoesNotStop) {
    ChatScene scene(true);
    REQUIRE(scene.chat.Send("hello"));
    // 준비되기 전에는 그만하라고 말할 수 없다.
    scene.chat.Stop();
    CHECK(!scene.link.running);
    CHECK(!scene.chat.IsWaiting());

    REQUIRE(scene.chat.Send("hello"));
    CHECK(scene.link.starts == 2);
    REQUIRE(scene.Hear(R"({"jsonrpc":"2.0","id":2,"result":{"protocolVersion":1}})"));
    REQUIRE(scene.Hear(R"({"jsonrpc":"2.0","id":3,"result":{"sessionId":"s2"}})"));
    scene.chat.Stop();
    CHECK(scene.link.running);
    scene.chat.Stop();
    CHECK(!scene.link.running);
    CHECK(!scene.chat.IsWaiting());
}

TEST(AgentChat_StartsAgainAfterSignIn) {
    ChatScene scene(true);
    REQUIRE(scene.chat.Send("hello"));
    REQUIRE(scene.Hear(R"({"jsonrpc":"2.0","id":1,"result":{"protocolVersion":1}})"));
    REQUIRE(scene.link.Say(
        R"({"jsonrpc":"2.0","id":2,"error":{"code":-32000,"message":"Authentication required"}})"));
    REQUIRE(scene.Hear("late line"));
    CHECK(scene.Last().fault == AgentChatFault::SignIn);
    CHECK(!scene.link.running);
    CHECK(!scene.chat.IsWaiting());
    REQUIRE(scene.chat.Send("hello"));
    CHECK(scene.link.starts == 2);
}

TEST(AgentChat_ContinuesAcpSession) {
    ChatScene scene(true);
    REQUIRE(scene.chat.Send("hello"));
    REQUIRE(scene.Greet());
    REQUIRE(scene.link.End("crashed"));
    scene.chat.Update();
    CHECK(scene.Last().fault == AgentChatFault::Ended);
    CHECK(scene.Last().text.View() == "crashed");

    // 이어 갈 수 있는 에이전트에는 앞 대화를 말한다.
    REQUIRE(scene.chat.Send("again"));
    scene.link.sent.Clear();
    REQUIRE(scene.Hear(
        R"({"jsonrpc":"2.0","id":4,"result":{"protocolVersion":1,"agentCapabilities":{"sessionCapabilities":{"resume":{}}}}})"));
    CHECK(scene.link.TookSent(R"("method":"session/resume","params":{"sessionId":"s1")"));
    // 없어진 대화면 새로 시작하고 알린다.
    REQUIRE(scene.Hear(R"({"jsonrpc":"2.0","id":5,"error":{"code":-32602,"message":"unknown"}})"));
    CHECK(scene.Last().fault == AgentChatFault::Forgot);
    CHECK(scene.link.TookSent("\"method\":\"session/new\""));
    REQUIRE(scene.Hear(R"({"jsonrpc":"2.0","id":6,"result":{"sessionId":"s2"}})"));
    CHECK(scene.link.TookSent("again"));
}

TEST(AgentChat_TellsWhenProgramDoesNotStart) {
    ChatScene scene(true);
    REQUIRE(scene.chat.Send("hello"));
    REQUIRE(scene.link.End("command not found: gemini"));
    scene.chat.Update();
    CHECK(scene.Last().fault == AgentChatFault::NotStarted);
    CHECK(!scene.chat.IsWaiting());

    scene.problem = AgentChatProblem::BridgeMissing;
    const usize shown = scene.chat.Entries().Size();
    CHECK(!scene.chat.Send("hello"));
    CHECK(scene.chat.Problem() == AgentChatProblem::BridgeMissing);
    CHECK(scene.chat.Entries().Size() == shown);
    scene.chat.Clear();
    CHECK(scene.chat.Entries().IsEmpty());
    CHECK(scene.chat.Problem() == AgentChatProblem::None);
}

} // namespace agent_chat_tests_file
