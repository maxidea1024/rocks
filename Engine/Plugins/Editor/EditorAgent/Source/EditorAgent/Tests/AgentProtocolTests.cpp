#include "../Private/AgentProtocol.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;

// 에이전트 연결이 말하는 MCP의 시험이다: 두 세대의 시작, 도구 목록, 도구 호출, 잘못된 메시지.
namespace agent_protocol_tests_file {

using editor::AgentCallStatus;
using editor::AgentProtocol;
using editor::AgentTool;

namespace {

constexpr uint64 Connection = 7;

// 받은 것을 그대로 답하는 도구 하나를 가진 상대다.
class EchoHost final : public editor::AgentToolHost {
public:
    Span<const AgentTool> Tools() const noexcept override {
        static constexpr AgentTool All[] = {{.name = "echo",
                                             .description = "Repeats text",
                                             .schema = R"({"type":"object"})",
                                             .readOnly = true}};
        return All;
    }

    void WriteInstructions(uint64 connection, StringBuilderBase& out) noexcept override {
        static_cast<void>(out.TryAppendFormat("hello {}", connection));
    }

    AgentCallStatus Call(uint64, StringView name, JsonValue arguments,
                         StringBuilderBase& out) noexcept override {
        if (name != "echo") {
            return AgentCallStatus::UnknownTool;
        }

        const JsonValue text = arguments.IsValid() ? arguments.Find("text") : JsonValue();
        if (!text.IsString()) {
            static_cast<void>(out.TryAppend("text is missing"));
            return AgentCallStatus::Failed;
        }

        static_cast<void>(out.TryAppend(text.GetString()));
        return AgentCallStatus::Done;
    }
};

struct Session {
    SystemAllocator allocator;
    EchoHost host;
    AgentProtocol protocol{allocator, host};
    StringBuilder<1024> answer{allocator};
    JsonDocument json{allocator};

    // message에 답이 있고 그 답이 한 줄 JSON이면 참이다.
    bool Ask(StringView message) noexcept {
        return protocol.Handle(Connection, message, answer) && !answer.View().Contains("\n") &&
               json.Parse(answer.View()).Succeeded();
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
    CHECK(!session.protocol.Handle(
        Connection, R"({"jsonrpc":"2.0","method":"notifications/initialized"})", session.answer));
}

} // namespace agent_protocol_tests_file
