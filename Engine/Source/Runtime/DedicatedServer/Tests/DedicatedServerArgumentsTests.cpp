#include <Base/InitializerList.h>
#include <DedicatedServer/DedicatedServerHost.h>
#include <NetGame/NetGameSettings.h>
#include <TestSupport/Test.h>

// 서버 실행 파일의 명령줄 시험이다(Docs/Design/BuildTargets 3.7절 BS7c).
using namespace rocks;
namespace dedicated_server_arguments_tests_file {

TEST(DedicatedServerArguments_DefaultsRunUntilStopped) {
    StringView rejected;
    auto parsed = ParseDedicatedServerArguments({}, rejected);
    REQUIRE(parsed);
    CHECK(parsed.Value().frames == 0 && parsed.Value().configPath == nullptr);
    CHECK(parsed.Value().metricsPath.IsEmpty() && parsed.Value().levelsPath.IsEmpty());
    CHECK(parsed.Value().bots.IsEmpty() && !parsed.Value().exitsOnInputEnd);
}

// 배포한 서버는 이 인자를 모른다.
TEST(DedicatedServerArguments_ReadsTheBots) {
    for (const StringView count : {"0", "200", "10000", "10001", "-1", "x", ""}) {
        const StringView arguments[] = {"--net-bots", count};
        const bool isGood =
            count == StringView("0") || count == StringView("200") || count == StringView("10000");
        StringView rejected;
        auto parsed = ParseDedicatedServerArguments(arguments, rejected);
        CHECK(parsed.IsOk() == (isGood && ROCKS_WITH_NET_BOTS != 0));
        CHECK(parsed ? parsed.Value().bots == count : rejected == StringView("--net-bots"));
    }

    const StringView alone[] = {"--net-bots"};
    StringView rejected;
    CHECK(!ParseDedicatedServerArguments(alone, rejected));
}

TEST(DedicatedServerArguments_ReadsKnownArguments) {
    const StringView arguments[] = {
        "--set=net.tick.rate=30",  "--frames",           "120",
        "--trace=default",         "--config",           "Server.json5",
        "--device-profile=Server", "--net-metrics-file", "Saved/metrics.jsonl",
        "--net-levels-file",       "Saved/levels.json",  "--exit-on-input-end"};
    StringView rejected;
    auto parsed = ParseDedicatedServerArguments(arguments, rejected);
    REQUIRE(parsed);
    CHECK(parsed.Value().frames == 120);
    CHECK(StringView(parsed.Value().configPath) == StringView("Server.json5"));
    CHECK(parsed.Value().metricsPath == StringView("Saved/metrics.jsonl"));
    CHECK(parsed.Value().levelsPath == StringView("Saved/levels.json"));
    CHECK(parsed.Value().exitsOnInputEnd && rejected.IsEmpty());
}

TEST(DedicatedServerArguments_RejectsUnknownAndIncomplete) {
    struct Case {
        StringView arguments[2];
        usize count;
    };

    const Case cases[] = {{{"--window", ""}, 1},
                          {{"--frames", ""}, 1},
                          {{"--frames", "0"}, 2},
                          {{"--frames", "x"}, 2},
                          {{"--frames", "-1"}, 2},
                          {{"--config", ""}, 1},
                          {{"--net-metrics-file", ""}, 1},
                          {{"--net-metrics-file", ""}, 2},
                          {{"--net-levels-file", ""}, 1},
                          {{"--net-levels-file", ""}, 2},
                          {{"--config", ""}, 2},
                          {{"Map", ""}, 1},
                          {{"--set", ""}, 1}};
    for (const Case& test : cases) {
        StringView rejected;
        auto parsed = ParseDedicatedServerArguments(
            Span<const StringView>(test.arguments, test.count), rejected);
        CHECK(!parsed && parsed.Error() == ErrorCode::InvalidArgument);
        CHECK(rejected == test.arguments[0]);
    }
}

} // namespace dedicated_server_arguments_tests_file
