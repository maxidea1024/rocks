#include <TestSupport/Test.h>
#include <NetBase/NetMemory.h>
#include <NetCommandlets/NetQueryCommandlet.h>

namespace rocks::net::test {
namespace net_query_tests_file {
namespace {

struct Captured {
    Captured() noexcept {
        output.context = this;
        output.write = [](void* context, CommandletStream stream,
                          StringView text) noexcept -> Result<void> {
            Captured& self = *static_cast<Captured*>(context);
            return (stream == CommandletStream::Output ? self.text : self.errors).TryAppend(text);
        };
    }

    StringBuilder<> text{NetAllocator()};
    StringBuilder<> errors{NetAllocator()};
    CommandletOutput output;
};

int32 RunQueryCommand(Span<const StringView> args, Captured& captured) noexcept {
    auto code = RunNetQueryCommand(nullptr, args, captured.output);
    CHECK(code);
    return code ? code.Value() : -1;
}

} // namespace

TEST(NetQuery_RejectsBadArguments) {
    const StringView cases[][3] = {
        {"", "", ""},
        {"--lan", "127.0.0.1", ""},
        {"127.0.0.1", "127.0.0.2", ""},
        {"127.0.0.1", "--port", "5"},
        {"127.0.0.1", "--format", "xml"},
        {"--lan", "--port", "65536"},
        {"--lan", "--port", "0"},
        {"--lan", "--port", "65535"},
        {"--lan", "--port-count", "65"},
        {"--lan", "--port", ""},
        {"127.0.0.1", "--unknown", "1"},
    };
    for (const auto& arguments : cases) {
        usize count = 0;
        while (count < 3 && !arguments[count].IsEmpty()) {
            ++count;
        }

        Captured captured;
        CHECK(RunQueryCommand(Span<const StringView>(arguments, count), captured) == 2);
        CHECK(captured.errors.View().StartsWith("usage: net-query"));
        CHECK(captured.text.View().IsEmpty());
    }
}

TEST(NetQuery_WritesTheStatus) {
    NetServerStatus status;
    status.name = "Friday";
    status.worldName = "/Game/Maps/Arena";
    status.buildId = "main-7";
    status.protocolVersion = 1;
    status.players = 3;
    status.maxPlayers = 16;
    status.tickRate = 60;
    status.requiresPassword = true;
    status.publicKey.bytes[0] = 0xAB;
    status.schemaHash.bytes[0] = 0xCD;
    status.contentHash.bytes[0] = 0xEF;
    REQUIRE(status.attributes.TryAdd("mode", "ctf"));
    StringBuilder<> text(NetAllocator());
    REQUIRE(AppendServerStatusText(
        NetFoundServer{status, NetAddress::Ipv4Loopback(7777), 2'500'000}, text));
    CHECK(text.View() ==
          StringView("127.0.0.1:7777  Friday\n"
                     "  world /Game/Maps/Arena, players 3/16, rtt 2.5 ms, tick rate 60, build "
                     "main-7, protocol 1, password required\n"
                     "  key ab00000000000000000000000000000000000000000000000000000000000000\n"
                     "  schema cd00000000000000000000000000000000000000000000000000000000000000\n"
                     "  content ef00000000000000000000000000000000000000000000000000000000000000\n"
                     "  mode = ctf\n"));
}

} // namespace net_query_tests_file
} // namespace rocks::net::test
