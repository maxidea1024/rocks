#include "../Private/AgentServer.h"

#include <Core/Memory/SystemAllocator.h>
#include <Platform/Process.h>
#include <Platform/Sync.h>
#include <TestSupport/ProcessProbe.h>
#include <TestSupport/Test.h>

using namespace rocks;

// 에이전트를 받는 서버의 시험이다. 실제 로컬 채널로 이 프로세스 안에서 붙는다.
namespace agent_server_tests_file {

using editor::AgentChannelPrefix;
using editor::AgentEvent;
using editor::AgentEventKind;
using editor::AgentServer;

namespace {

// 다른 스레드의 일을 기다리는 상한이다. 다 되면 바로 깨어난다.
constexpr uint32 WaitMilliseconds = 30'000;

// 받는 스레드가 사건을 넣을 때마다 켠다. 시험은 한 번에 하나만 돈다.
platform::ManualResetEvent& Queued() noexcept {
    static platform::ManualResetEvent event;
    return event;
}

void SignalQueued() noexcept {
    Queued().Signal();
}

bool TakeNext(AgentServer& server, AgentEvent& event) noexcept {
    for (;;) {
        Queued().Reset();
        if (server.TryTake(event)) {
            return true;
        }

        if (Queued().Wait(WaitMilliseconds) != platform::WaitResult::Signaled) {
            return false;
        }
    }
}

bool Connect(platform::LocalConnection& client) noexcept {
    return static_cast<bool>(client.Connect(AgentChannelPrefix.Data(),
                                            AgentChannelPrefix.ByteCount(),
                                            platform::CurrentProcessId(), WaitMilliseconds));
}

bool WriteText(platform::LocalConnection& client, StringView text) noexcept {
    return static_cast<bool>(client.Write(text.Data(), text.ByteCount()).status);
}

// 줄 하나를 읽는다('\n'은 뺀다).
bool ReadLine(platform::LocalConnection& client, String& line) noexcept {
    line.Clear();
    for (;;) {
        char character = 0;
        if (!client.Read(&character, 1).status) {
            return false;
        }

        if (character == '\n') {
            return true;
        }

        if (!line.TryAppend(StringView(&character, 1))) {
            return false;
        }
    }
}

} // namespace

TEST(AgentServer_CarriesLinesBothWays) {
    if (!test::ProcessSpawnExpected()) {
        return;
    }

    SystemAllocator allocator;
    AgentServer server(allocator, &SignalQueued);
    REQUIRE(server.Open().IsOk());
    platform::LocalConnection client;
    REQUIRE(Connect(client));

    // 한 줄이 나뉘어 오거나 두 줄이 붙어 와도 줄마다 하나다.
    REQUIRE(WriteText(client, "fir"));
    REQUIRE(WriteText(client, "st\nsecond\n"));
    AgentEvent event(allocator);
    REQUIRE(TakeNext(server, event));
    CHECK(event.kind == AgentEventKind::Message);
    CHECK(event.message.View() == "first");
    const uint64 connection = event.connection;
    REQUIRE(TakeNext(server, event));
    CHECK(event.message.View() == "second");
    CHECK(event.connection == connection);

    REQUIRE(server.Send(connection, "answer").IsOk());
    String line(allocator);
    REQUIRE(ReadLine(client, line));
    CHECK(line.View() == "answer");

    client.Close();
    REQUIRE(TakeNext(server, event));
    CHECK(event.kind == AgentEventKind::Disconnected);
    CHECK(event.connection == connection);
    // 끊긴 연결의 답은 버린다.
    CHECK(server.Send(connection, "late").IsOk());
}

TEST(AgentServer_CloseEndsOpenConnections) {
    if (!test::ProcessSpawnExpected()) {
        return;
    }

    SystemAllocator allocator;
    AgentServer server(allocator, &SignalQueued);
    REQUIRE(server.Open().IsOk());
    CHECK(server.Open().Error() == ErrorCode::WrongContext);
    platform::LocalConnection client;
    REQUIRE(Connect(client));
    REQUIRE(WriteText(client, "hello\n"));
    AgentEvent event(allocator);
    REQUIRE(TakeNext(server, event));

    server.Close();
    CHECK(!server.IsOpen());
    String line(allocator);
    CHECK(!ReadLine(client, line));
    client.Close();
    // 다시 열 수 있다.
    CHECK(server.Open().IsOk());
}

} // namespace agent_server_tests_file
