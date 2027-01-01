#include "AudioEngineTestSupport.h"

#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <TestSupport/Test.h>

// 비활성 창 음량 로그 시험이다(Docs/Design/AudioSystem 3.68.2절): 음량이 바뀌기 시작할 때와 끝날 때
// 한 번씩만 남고, 소리를 내지 않는 엔진은 남기지 않는다.
using namespace rocks;
namespace audio_unfocused_log_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr const char* LoweredTemplate =
    "Audio output volume is multiplied by {Volume} while the window is not in the foreground "
    "(audio.unfocused.volume)";
constexpr const char* RestoredTemplate =
    "Audio output volume is back to normal: the window is in the foreground or "
    "audio.unfocused.volume is 1";

// 두 기록의 수를 센다.
class UnfocusedLogCapture final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.messageTemplate == LoweredTemplate) {
            ++lowered;
        } else if (event.messageTemplate == RestoredTemplate) {
            ++restored;
        }

        return Result<void>::Success();
    }

    uint32 lowered = 0;
    uint32 restored = 0;
};

// 로그를 모으는 엔진이다. sink와 LogSystem이 엔진보다 먼저 만들어지고 뒤에 파괴된다.
struct LoggedAudio {
    explicit LoggedAudio(const AudioEngineHostOptions& options,
                         config::ConfigContext* settings = nullptr) noexcept
        : logs(logAllocator, ManualLog()),
          ready(logs.Start().IsOk() && logs.AddSink(capture).IsOk()), installed(logs),
          fixture(options, settings) {
        ready = ready && fixture.initialized;
    }

    static LogSystemConfig ManualLog() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        return config;
    }

    // 전경 상태를 바꾸고 프레임 셋을 돈 뒤 기록의 수를 견준다.
    bool After(bool foreground, uint32 lowered, uint32 restored) noexcept {
        fixture.audio->SetApplicationForeground(foreground);
        const bool ran = fixture.Frames(3);
        (void)logs.Pump();
        return ran && capture.lowered == lowered && capture.restored == restored;
    }

    UnfocusedLogCapture capture;
    SystemAllocator logAllocator;
    LogSystem logs;
    bool ready;
    LogInstallScope installed;
    AudioEngine fixture;
};

} // namespace

TEST(EngineAudio_UnfocusedVolumeLoggedOnChange) {
    LoggedAudio audio(DeterministicOptions(true));
    REQUIRE(audio.ready);
    CHECK(audio.After(true, 0, 0));
    CHECK(audio.After(false, 1, 0));
    CHECK(audio.After(false, 1, 0));
    CHECK(audio.After(true, 1, 1));
    CHECK(audio.After(false, 2, 1));
}

// 소리를 내지 않는 실행은 창과 상관없이 조용하므로 남기지 않는다.
TEST(EngineAudio_UnfocusedVolumeNotLoggedWhenMuted) {
    LoggedAudio audio(DeterministicOptions(true, true));
    REQUIRE(audio.ready);
    CHECK(audio.After(false, 0, 0));
    CHECK(audio.After(true, 0, 0));
}

// 값이 1이면 창이 바뀌어도 음량이 그대로다.
TEST(EngineAudio_UnfocusedVolumeNotLoggedAtFullVolume) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(
        context.AddAssignment(config::ConfigLayer::Session, "test", "audio.unfocused.volume", "1"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    LoggedAudio audio(DeterministicOptions(true), &context);
    REQUIRE(audio.ready);
    CHECK(audio.After(false, 0, 0));
    CHECK(audio.After(true, 0, 0));
}

} // namespace audio_unfocused_log_tests_file
