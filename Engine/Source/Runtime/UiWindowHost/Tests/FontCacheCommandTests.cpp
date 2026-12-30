#include "FontTextTestSupport.h"

#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWindowHost/Text/FontText.h>
#include <UiWindowHost/Text/UiFontSettings.h>

// 글리프 cache 콘솔 명령의 시험이다(Docs/Design/Font 13.3절): ui.font.flush_cache와
// ui.font.dump_cache_stats는 프로세스의 모든 FontText에 한 번씩 닿는다.

namespace rocks::ui {

namespace font_cache_command_tests_file {

namespace {

constexpr float LabelSize = 12.0f;

struct CommandAnswer final : config::ConsoleSink {
    explicit CommandAnswer(Allocator& allocator) noexcept : text(allocator) {
    }

    Result<void> Write(StringView value) noexcept override {
        return text.TryAppend(value);
    }

    String text;
};

// cache 내용 로그의 줄 수를 센다.
class CacheLogCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Info) {
            summaries += event.messageTemplate.StartsWith("Glyph cache: ") ? 1 : 0;
            faces += event.messageTemplate.StartsWith("Glyph cache face ") ? 1 : 0;
        }

        return Result<void>::Success();
    }

    uint32 summaries = 0;
    uint32 faces = 0;
};

LogSystemConfig MakeManualLogConfig() noexcept {
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Info;
    return config;
}

} // namespace

TEST(UiWindowHost_FontCacheCommandsReachEveryFont) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterUiFontSettings(context));
    REQUIRE(RegisterUiFontSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());

    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    FontText first(allocator, renderer);
    FontText second(allocator, renderer);
    REQUIRE(fonttexttest::InitializeRoboto(allocator, first));
    REQUIRE(fonttexttest::InitializeRoboto(allocator, second));
    TextLabel label(allocator);
    REQUIRE(first.SetText(label, "Hello", FontStyle{.size = LabelSize}));
    REQUIRE(first.SetText(label, "Hello", FontStyle{.size = LabelSize * 2}));
    const auto answer = SharedPtr<CommandAnswer>::TryMake(allocator, allocator);
    REQUIRE(answer);
    const auto run = [&](StringView line) noexcept {
        auto queued = context.ExecuteConsoleLine(line, answer.Value());
        return queued && queued.Value() == config::ConsoleLineResult::CommandQueued &&
               context.Sync().IsOk();
    };

    REQUIRE(run("ui.font.flush_cache"));
    CHECK(!answer.Value()->text.IsEmpty());
    // 명령 뒤에 만든 글꼴은 비우지 않는다.
    FontText later(allocator, renderer);
    REQUIRE(fonttexttest::InitializeRoboto(allocator, later));
    CHECK(first.BeginFrame() && second.BeginFrame() && !later.BeginFrame());
    CHECK(!first.BeginFrame() && !second.BeginFrame());

    REQUIRE(first.SetText(label, "Hello", FontStyle{.size = LabelSize}));
    REQUIRE(first.SetText(label, "Hello", FontStyle{.size = LabelSize * 2}));
    CacheLogCounter counter;
    LogSystem logs(allocator, MakeManualLogConfig());
    REQUIRE(logs.Start());
    REQUIRE(logs.AddSink(counter));
    const LogInstallScope installed(logs);
    REQUIRE(run("ui.font.dump_cache_stats"));
    // 내용을 남길 뿐 비우지 않는다. 크기 둘이라 face 줄도 둘이고, 빈 cache는 전체 줄만 남긴다.
    CHECK(!first.BeginFrame() && !second.BeginFrame());
    CHECK(!first.BeginFrame());
    (void)logs.Pump();
    CHECK(counter.summaries == 2);
    CHECK(counter.faces == 2);
}

} // namespace font_cache_command_tests_file

} // namespace rocks::ui
