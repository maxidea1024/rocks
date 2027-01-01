#include "../Private/AgentProtocol.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;

// 에이전트 연결이 말하는 MCP의 시험이다: 두 세대의 시작, 도구 목록, 도구 호출, 미룬 답,
// 잘못된 메시지.
namespace agent_protocol_tests_file {

using editor::AgentCall;
using editor::AgentCallStatus;
using editor::AgentProtocol;
using editor::AgentTool;

namespace {

constexpr uint64 Connection = 7;

// 받은 것을 그대로 답하는 도구 하나를 가진 상대다.
class EchoHost final : public editor::AgentToolHost {
public:
    Span<const AgentTool> Tools() const noexcept override {
        static constexpr AgentTool All[] = {
            {.name = "echo", .description = "Repeats text", .schema = R"({"type":"object"})"},
            {.name = "wait",
             .description = "Answers later",
             .schema = R"({"type":"object"})",
             .effect = editor::AgentToolEffect::Changes}};
        return All;
    }

    void WriteInstructions(uint64 connection, StringBuilderBase& out) noexcept override {
        static_cast<void>(out.TryAppendFormat("hello {}", connection));
    }

    AgentCallStatus Call(const AgentCall& call, StringBuilderBase& out) noexcept override {
        ticket = call.ticket;
        namesUse = call.toolUse == "toolu_1";
        if (call.name == "wait") {
            return AgentCallStatus::Deferred;
        }

        if (call.name != "echo") {
            return AgentCallStatus::UnknownTool;
        }

        const JsonValue text = call.arguments.IsValid() ? call.arguments.Find("text") : JsonValue();
        if (!text.IsString()) {
            static_cast<void>(out.TryAppend("text is missing"));
            return AgentCallStatus::Failed;
        }

        static_cast<void>(out.TryAppend(text.GetString()));
        return AgentCallStatus::Done;
    }

    void Cancel(uint64 cancelled) noexcept override {
        ++cancels;
        lastCancelled = cancelled;
    }

    bool Identify(uint64, StringView token) noexcept override {
        return token == "good";
    }

    uint64 ticket = 0;
    uint64 lastCancelled = 0;
    usize cancels = 0;
    bool namesUse = false;
};

using Outcome = AgentProtocol::Outcome;

struct Session {
    SystemAllocator allocator;
    EchoHost host;
    AgentProtocol protocol{allocator, host};
    StringBuilder<1024> answer{allocator};
    JsonDocument json{allocator};

    // message에 답이 있고 그 답이 한 줄 JSON이면 참이다.
    bool Ask(StringView message) noexcept {
        return protocol.Handle(Connection, message, answer) == Outcome::Answered && IsOneLine();
    }

    bool IsOneLine() noexcept {
        return !answer.View().Contains("\n") && json.Parse(answer.View()).Succeeded();
    }

    // 미룬 부름 하나를 넣는다. id는 JSON이다.
    bool Defer(StringView id, uint64 connection = Connection) noexcept {
        StringBuilder<256> line(allocator);
        line.Append(R"({"jsonrpc":"2.0","id":)").Append(id);
        line.Append(R"(,"method":"tools/call","params":{"name":"wait"}})");
        return protocol.Handle(connection, line.View(), answer) == Outcome::Silent &&
               answer.IsEmpty();
    }

    bool Finish(uint64 ticket, StringView text, uint64& connection) noexcept {
        editor::AgentFinishedCall call(allocator);
        call.ticket = ticket;
        return call.text.TryAssign(text) && protocol.Finish(call, connection, answer);
    }

    JsonValue Result() const noexcept {
        return json.Root().Find("result");
    }

    int64 ErrorNumber() const noexcept {
        const auto code = json.Root().Find("error").Find("code").TryGetInt64();
        return code ? code.Value() : 0;
    }
};

} // namespace

TEST(AgentProtocol_InitializeAgreesOnVersion) {
    Session session;
    REQUIRE(session.Ask(R"({"jsonrpc":"2.0","id":1,"method":"initialize",)"
                        R"("params":{"protocolVersion":"2025-06-18","capabilities":{}}})"));
    CHECK(session.Result().Find("protocolVersion").GetString() == "2025-06-18");
    CHECK(session.Result().Find("instructions").GetString() == "hello 7");
    CHECK(session.Result().Find("capabilities").Find("tools").IsObject());

    // 모르는 판이면 가장 새 옛 판을 권한다.
    REQUIRE(session.Ask(R"({"jsonrpc":"2.0","id":2,"method":"initialize",)"
                        R"("params":{"protocolVersion":"1999-01-01"}})"));
    CHECK(session.Result().Find("protocolVersion").GetString() == editor::AgentLegacyVersions[0]);
}

TEST(AgentProtocol_DiscoverTellsVersionAndState) {
    Session session;
    REQUIRE(session.Ask(R"({"jsonrpc":"2.0","id":"a","method":"server/discover","params":{"_meta":)"
                        R"({"io.modelcontextprotocol/protocolVersion":"2026-07-28"}}})"));
    CHECK(session.json.Root().Find("id").GetString() == "a");
    CHECK(session.Result().Find("supportedVersions").At(0).GetString() ==
          editor::AgentModernVersion);
    CHECK(session.Result().Find("instructions").GetString() == "hello 7");
}

TEST(AgentProtocol_RefusesUnknownModernVersion) {
    Session session;
    REQUIRE(session.Ask(R"({"jsonrpc":"2.0","id":1,"method":"tools/list","params":{"_meta":)"
                        R"({"io.modelcontextprotocol/protocolVersion":"2031-01-01"}}})"));
    CHECK(session.ErrorNumber() == -32022);
    const JsonValue data = session.json.Root().Find("error").Find("data");
    CHECK(data.Find("requested").GetString() == "2031-01-01");
    CHECK(data.Find("supported").Size() == 1);
}

TEST(AgentProtocol_ListsAndCallsTools) {
    Session session;
    REQUIRE(session.Ask(R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})"));
    const JsonValue tool = session.Result().Find("tools").At(0);
    CHECK(tool.Find("name").GetString() == "echo");
    CHECK(tool.Find("inputSchema").Find("type").GetString() == "object");
    CHECK(tool.Find("annotations").Find("readOnlyHint").GetBool());
    CHECK(!session.Result().Find("tools").At(1).Find("annotations").IsValid());

    REQUIRE(session.Ask(R"({"jsonrpc":"2.0","id":2,"method":"tools/call",)"
                        R"("params":{"name":"echo","arguments":{"text":"a\nb"}}})"));
    CHECK(session.Result().Find("content").At(0).Find("text").GetString() == "a\nb");
    CHECK(!session.Result().Find("isError").IsValid());

    // 도구의 실패는 에이전트가 읽는 결과이고, 모르는 도구는 프로토콜 오류다.
    REQUIRE(
        session.Ask(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"echo"}})"));
    CHECK(session.Result().Find("isError").GetBool());
    REQUIRE(session.Ask(
        R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"nothing"}})"));
    CHECK(session.ErrorNumber() == -32602);
}

TEST(AgentProtocol_AnswersBadMessages) {
    Session session;
    REQUIRE(session.Ask("{nonsense"));
    CHECK(session.ErrorNumber() == -32700);
    REQUIRE(session.Ask("[]"));
    CHECK(session.ErrorNumber() == -32600);
    REQUIRE(session.Ask(R"({"jsonrpc":"2.0","id":1,"method":"nothing/here"})"));
    CHECK(session.ErrorNumber() == -32601);
    // 알림에는 답하지 않는다.
    CHECK(session.protocol.Handle(Connection,
                                  R"({"jsonrpc":"2.0","method":"notifications/initialized"})",
                                  session.answer) == Outcome::Silent);
}

TEST(AgentProtocol_AnswersLater) {
    Session session;
    CHECK(
        session.protocol.Handle(
            Connection,
            R"({"jsonrpc":"2.0","id":"a","method":"tools/call","params":{"name":"wait","_meta":{"claudecode/toolUseId":"toolu_1"}}})",
            session.answer) == Outcome::Silent);
    CHECK(session.host.namesUse);
    const uint64 first = session.host.ticket;
    REQUIRE(session.Defer("2", 8));
    const uint64 second = session.host.ticket;
    CHECK(first != second);

    // 나중에 부른 것이 먼저 끝나도 ID와 연결이 맞는다.
    uint64 connection = 0;
    REQUIRE(session.Finish(second, "later", connection));
    REQUIRE(session.IsOneLine());
    CHECK(connection == 8 && session.json.Root().Find("id").TryGetInt64().Value() == 2);
    editor::AgentFinishedCall shot(session.allocator);
    shot.ticket = first;
    const uint8 bytes[] = {1, 2, 3};
    REQUIRE(shot.image.TryAppend(Span<const uint8>(bytes, 3)));
    REQUIRE(session.protocol.Finish(shot, connection, session.answer));
    REQUIRE(session.IsOneLine());
    CHECK(connection == Connection && session.json.Root().Find("id").GetString() == "a");
    const JsonValue image = session.Result().Find("content").At(0);
    CHECK(image.Find("type").GetString() == "image" && image.Find("data").GetString() == "AQID");
    // 한 번만 답한다.
    CHECK(!session.Finish(first, "again", connection));
}

TEST(AgentProtocol_ForgetsCancelledCalls) {
    Session session;
    REQUIRE(session.Defer("1"));
    const uint64 first = session.host.ticket;
    // 다른 연결의 같은 ID는 다른 부름이다. 글 "1"도 숫자 1이 아니다.
    for (const StringView id : {StringView("\"1\""), StringView("9")}) {
        StringBuilder<256> line(session.allocator);
        line.Append(
            R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":)");
        line.Append(id).Append("}}");
        CHECK(session.protocol.Handle(Connection, line.View(), session.answer) == Outcome::Silent);
    }

    constexpr StringView Cancel =
        R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":1}})";
    CHECK(session.protocol.Handle(8, Cancel, session.answer) == Outcome::Silent);
    CHECK(session.host.cancels == 0);
    CHECK(session.protocol.Handle(Connection, Cancel, session.answer) == Outcome::Silent);
    CHECK(session.host.cancels == 1 && session.host.lastCancelled == first);
    uint64 connection = 0;
    CHECK(!session.Finish(first, "late", connection));

    // 끊긴 연결의 것만 모두 거둔다.
    REQUIRE(session.Defer("3"));
    REQUIRE(session.Defer("4"));
    REQUIRE(session.Defer("5", 8));
    session.protocol.Forget(Connection);
    CHECK(session.host.cancels == 3);
    CHECK(session.Finish(session.host.ticket, "ok", connection) && connection == 8);
}

TEST(AgentProtocol_RefusesWrongTokens) {
    Session session;
    const auto tell = [&](StringView params) noexcept {
        StringBuilder<256> line(session.allocator);
        line.Append(R"({"jsonrpc":"2.0","method":"rocks/chat","params":)").Append(params);
        line.Append("}");
        return session.protocol.Handle(Connection, line.View(), session.answer);
    };
    CHECK(tell(R"({"token":"good"})") == Outcome::Silent);
    CHECK(tell(R"({"token":"bad"})") == Outcome::Refused);
    CHECK(tell(R"({"token":7})") == Outcome::Refused);
    CHECK(tell("[]") == Outcome::Refused);
}

} // namespace agent_protocol_tests_file
