#include "AudioEngineTestSupport.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <TestSupport/Test.h>
#include <string.h>

// AU10f7a2 Debug Log 엔진 시험이다(Docs/Design/AudioSystem 3.57.44절): 그래프 Debug Log 기록을 제어
// 쪽이 묶음마다 꺼내 카테고리 SoundGraph Info `[<재생 id>] <값>`으로 쓰고(label이 비면 값만), 버린
// 기록은 없다.
using namespace rocks;
namespace audio_graph_debug_log_engine_tests_file {

using namespace rocks::engine_audio_test;
using namespace rocks::soundgraph;

namespace {

constexpr int32 LoggedInt = 7;
constexpr uint32 DebugLogSettleFrames = 4;
constexpr const char* GraphLogTemplate = "[{Playback}] {Message}";

// SoundGraph 카테고리 기록의 완성 메시지를 모은다.
class GraphLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 16;
    static constexpr usize TextBytes = 128;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category != "SoundGraph" || event.messageTemplate != GraphLogTemplate ||
            count == MaxRecords) {
            return Result<void>::Success();
        }

        const usize bytes =
            event.message.ByteCount() < TextBytes - 1 ? event.message.ByteCount() : TextBytes - 1;
        platform::MemoryCopy(messages[count], event.message.Data(), bytes);
        messages[count][bytes] = 0;
        ++count;
        return Result<void>::Success();
    }

    char messages[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// 오실레이터 → mono 출력, OnPlay → Debug Log(Int, Value To Log 7, label 없음)다.
SoundSourceRef DebugLogSound(Allocator& allocator) noexcept {
    SoundGraphBuilder builder(allocator);
    SoundNodeSettings settings;
    settings.ints[0] = static_cast<int32>(SoundPinType::Int);
    auto oscillator = builder.AddNode("Sound.Oscillator", {});
    auto log = builder.AddNode("Sound.DebugLog", settings);
    if (!oscillator || !log) {
        return SoundSourceRef{};
    }

    const bool ok = builder.SetDefault(log.Value(), 2, SoundValue::Int(LoggedInt)).IsOk() &&
                    builder.ConnectInput(SoundGraphOnPlayInput, log.Value(), 0).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, oscillator.Value(), 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        return SoundSourceRef{};
    }

    auto factory = SharedPtr<SoundGraphGeneratorFactory>::TryMake(allocator, allocator,
                                                                  Move(built.Value()), TestRate);
    if (!factory) {
        return SoundSourceRef{};
    }

    SoundPlayable playable;
    playable.generator = SharedPtr<SoundGeneratorFactory>(Move(factory.Value()));
    auto sound = SoundSourceRef::TryCreate(allocator, playable);
    return sound ? sound.Value() : SoundSourceRef{};
}

bool EndsWith(const char* text, const char* suffix) noexcept {
    const usize length = strlen(text);
    const usize tail = strlen(suffix);
    return length >= tail && strcmp(text + length - tail, suffix) == 0;
}

} // namespace

// OnPlay 블록의 기록 하나가 `[<재생 id>] 7` 한 줄이 된다.
TEST(EngineAudio_SoundGraphDebugLog) {
    // sink는 LogSystem보다 먼저 선언한다(뒤에 파괴된다).
    GraphLogCapture capture;
    SystemAllocator logAllocator;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, config);
    REQUIRE(logs.Start());
    REQUIRE(logs.AddSink(capture));
    LogInstallScope installed(logs);

    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundSourceRef sound = DebugLogSound(fixture.allocator);
    REQUIRE(sound.IsValid());
    const PlaybackHandle handle = fixture.audio->Play2D(sound).Value();
    REQUIRE(fixture.Frames(DebugLogSettleFrames));
    (void)logs.Pump();
    REQUIRE(capture.count == 1);
    CHECK(capture.messages[0][0] == '[');
    CHECK(EndsWith(capture.messages[0], "] 7"));
    CHECK(fixture.audio->ControlStats().graphLogDropped == 0);
    REQUIRE(fixture.audio->Stop(handle, 0));
    REQUIRE(fixture.RunUntilIdle());
}

} // namespace audio_graph_debug_log_engine_tests_file
