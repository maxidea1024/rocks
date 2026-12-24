#include "AudioEngineTestSupport.h"

#include <AudioAssets/SignalBus/SignalBusData.h>
#include <Core/Math/MathUtility.h>
#include <EngineAudio/SignalBusListener.h>
#include <TestSupport/Test.h>

// 게임 스레드의 신호 버스 듣기 시험이다(Docs/Design/AudioSystem 3.60c.6절): 재생의 send가 들림,
// 채널 배치, 읽지 않아 넘침, 놓은 뒤 버스 칸이 빠짐, 버스 칸과 patch 칸이 모자람, 엔진이 먼저 끝남.
// 최종 출력 듣기(3.61.5절)도 본다: 장치로 나간 값과 같음, 오류, 놓은 뒤 칸이 빠짐.
namespace signal_bus_listener_tests_file {

using namespace rocks;
using namespace rocks::engine_audio_test;

namespace {

constexpr uint64 BusKey = 0x4c495354454e3031ull;
constexpr float SourceLevel = 0.25f;
constexpr float LevelTolerance = 0.001f;
constexpr uint32 Capacity = TestRate;
// send가 믹서에 닿고 시작 fade가 끝날 만큼의 프레임이다.
constexpr uint32 SettleFrames = 6;
// 놓은 patch와 버스 칸이 빠질 만큼의 프레임이다.
constexpr uint32 ReleaseFrames = 6;

SignalBusTarget Target(uint32 channels = 1, uint64 key = BusKey) noexcept {
    return SignalBusTarget{key, channels};
}

Result<PlaybackHandle> PlaySource(AudioEngine& fixture, const SignalBusTarget& bus) noexcept {
    PlayOptions options;
    options.signalBusSendCount = 1;
    options.signalBusSends[0] = PlaySignalBusSend{bus, audio::AudioSignalStage::PostEffect, 1.0f};
    return fixture.audio->Play2D(
        MakeSound(fixture.allocator, MakeConstantPcm(fixture.allocator, SourceLevel, TestRate),
                  true),
        Move(options));
}

// 읽을 수 있는 것을 모두 꺼내 마지막 frame을 준다.
struct LastFrame {
    float left = 0.0f;
    float right = 0.0f;
    uint32 frames = 0;
};

LastFrame ReadAll(SignalBusListener& listener) noexcept {
    float left[PumpFrames] = {};
    float right[PumpFrames] = {};
    float* const targets[] = {left, right};
    LastFrame last;
    for (;;) {
        const uint32 read = listener.Read(targets, 2, PumpFrames);
        if (read == 0) {
            return last;
        }

        last.left = left[read - 1];
        last.right = right[read - 1];
        last.frames += read;
    }
}

} // namespace

TEST(EngineAudio_SignalBusListenerHearsPlaybackSends) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto made = fixture.audio->ListenSignalBus(Target(), Capacity);
    REQUIRE(made);
    SignalBusListener listener = Move(made.Value());
    CHECK(listener.IsValid() && !made.Value().IsValid());
    CHECK(listener.Channels() == 1 && listener.SampleRate() == TestRate);
    CHECK(listener.AvailableFrames() == 0);

    // send가 없어도 버스가 있고 무음이 온다.
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(fixture.audio->ControlStats().signalBuses == 1);
    CHECK(fixture.audio->ControlStats().signalBusListeners == 1);
    const LastFrame silent = ReadAll(listener);
    CHECK(silent.frames != 0 && silent.left == 0.0f);

    auto source = PlaySource(fixture, Target());
    REQUIRE(source);
    REQUIRE(fixture.Frames(SettleFrames));
    // mono 버스라 요청한 오른쪽 채널은 0이다. 프레임마다 장치가 가져간 만큼 온다.
    const LastFrame heard = ReadAll(listener);
    CHECK(math::Abs(heard.left - SourceLevel) < LevelTolerance && heard.right == 0.0f);
    CHECK(heard.frames == SettleFrames * PumpFrames);
    CHECK(listener.DroppedBlocks() == 0 && !listener.HasFailed());

    // 멈추면 다시 무음이다.
    REQUIRE(fixture.audio->Stop(source.Value(), 0));
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(ReadAll(listener).left == 0.0f);
}

TEST(EngineAudio_SignalBusListenerDropsWhatIsNotRead) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto made = fixture.audio->ListenSignalBus(Target(2), PumpFrames);
    REQUIRE(made);
    SignalBusListener& listener = made.Value();
    REQUIRE(PlaySource(fixture, Target(2)));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(listener.AvailableFrames() == PumpFrames);
    const uint64 dropped = listener.DroppedBlocks();
    CHECK(dropped != 0);

    // 비우면 다시 이어서 온다.
    (void)ReadAll(listener);
    REQUIRE(fixture.Frame());
    const LastFrame heard = ReadAll(listener);
    CHECK(heard.frames == PumpFrames && listener.DroppedBlocks() == dropped);
    CHECK(heard.left > LevelTolerance && math::Abs(heard.left - heard.right) < LevelTolerance);
}

TEST(EngineAudio_SignalBusListenerReleasesItsBus) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    PlaybackHandle source;
    {
        auto first = fixture.audio->ListenSignalBus(Target(), Capacity);
        auto second = fixture.audio->ListenSignalBus(Target(), Capacity);
        REQUIRE(first && second);
        auto played = PlaySource(fixture, Target());
        REQUIRE(played);
        source = played.Value();
        REQUIRE(fixture.Frames(SettleFrames));
        // 같은 버스를 둘이 따로 듣는다.
        CHECK(fixture.audio->ControlStats().signalBuses == 1);
        CHECK(fixture.audio->ControlStats().signalBusListeners == 2);
        CHECK(ReadAll(first.Value()).left > LevelTolerance);

        // 새 듣기로 바꾸면 앞의 것을 놓는다.
        first.Value() = Move(second.Value());
        CHECK(ReadAll(first.Value()).left > LevelTolerance);
        REQUIRE(fixture.Frames(ReleaseFrames));
        CHECK(fixture.audio->ControlStats().signalBusListeners == 1);
    }

    // 재생이 버스를 쥔다.
    REQUIRE(fixture.Frames(ReleaseFrames));
    CHECK(fixture.audio->ControlStats().signalBusListeners == 0);
    CHECK(fixture.audio->ControlStats().signalBuses == 1);
    REQUIRE(fixture.audio->Stop(source, 0));
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(ReleaseFrames));
    CHECK(fixture.audio->ControlStats().signalBuses == 0);

    // 명령이 가기 전에 놓으면 칸을 잡지 않는다.
    {
        auto made = fixture.audio->ListenSignalBus(Target(), Capacity);
        REQUIRE(made);
    }

    REQUIRE(fixture.Frames(1));
    CHECK(fixture.audio->ControlStats().signalBuses == 0);
    CHECK(fixture.audio->ControlStats().signalBusListeners == 0);
}

TEST(EngineAudio_SignalBusListenerReportsFailures) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    AudioEngineSubsystem& subsystem = *fixture.audio;
    CHECK(subsystem.ListenSignalBus(Target(1, 0), Capacity).Error() == ErrorCode::InvalidArgument);
    CHECK(subsystem.ListenSignalBus(Target(3), Capacity).Error() == ErrorCode::InvalidArgument);
    CHECK(subsystem.ListenSignalBus(Target(), 1).Error() == ErrorCode::InvalidArgument);

    // 버스 칸이 다 찼다.
    for (uint32 index = 0; index < audio::MaxSignalBuses; ++index) {
        REQUIRE(subsystem.StartSignalBus(Target(1, BusKey + 1 + index)));
    }

    auto made = subsystem.ListenSignalBus(Target(), Capacity);
    REQUIRE(made);
    CHECK(!made.Value().HasFailed());
    REQUIRE(fixture.Frames(2));
    CHECK(made.Value().HasFailed() && ReadAll(made.Value()).frames == 0);
    CHECK(subsystem.ControlStats().signalBusListeners == 0);

    // 빈 손잡이는 아무것도 하지 않는다.
    SignalBusListener none;
    CHECK(!none.IsValid() && !none.HasFailed() && none.Channels() == 0);
    CHECK(ReadAll(none).frames == 0 && none.DroppedBlocks() == 0);
}

TEST(EngineAudio_OutputListenerHearsTheOutput) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    AudioEngineSubsystem& subsystem = *fixture.audio;
    CHECK(subsystem.ListenOutput(1).Error() == ErrorCode::InvalidArgument);
    {
        auto made = subsystem.ListenOutput(Capacity);
        REQUIRE(made);
        SignalBusListener& listener = made.Value();
        CHECK(listener.Channels() == subsystem.Device()->Mixer().OutputChannelCount());
        CHECK(listener.SampleRate() == TestRate);
        REQUIRE(PlaySource(fixture, Target()));
        REQUIRE(fixture.Frames(SettleFrames));
        CHECK(!listener.HasFailed() && listener.DroppedBlocks() == 0);
        // 버스 듣기와 같은 수에 들고 신호 버스는 재생의 send 것 하나뿐이다.
        CHECK(subsystem.ControlStats().signalBusListeners == 1);
        CHECK(subsystem.ControlStats().signalBuses == 1);

        Array<float> chunk(fixture.allocator);
        REQUIRE(chunk.TryResize(static_cast<usize>(PumpFrames) * 2));
        const StereoPeak output = CapturePeak(fixture, chunk);
        const LastFrame heard = ReadAll(listener);
        CHECK(output.left > LevelTolerance);
        CHECK(math::Abs(heard.left - output.left) < LevelTolerance);
        CHECK(math::Abs(heard.right - output.right) < LevelTolerance);
    }

    REQUIRE(fixture.Frames(ReleaseFrames));
    CHECK(subsystem.ControlStats().signalBusListeners == 0);

    // 버스 듣기가 patch 칸을 다 쓰면 실패를 알린다.
    SignalBusListener listeners[audio::MaxSignalPatches];
    for (SignalBusListener& listener : listeners) {
        auto made = subsystem.ListenSignalBus(Target(), PumpFrames);
        REQUIRE(made);
        listener = Move(made.Value());
    }

    auto over = subsystem.ListenOutput(PumpFrames);
    REQUIRE(over);
    REQUIRE(fixture.Frames(2));
    CHECK(over.Value().HasFailed() && ReadAll(over.Value()).frames == 0);
    CHECK(subsystem.ControlStats().signalBusListeners == audio::MaxSignalPatches);
}

TEST(EngineAudio_OutputListenerNeedsDevice) {
    AudioEngine fixture(DeterministicOptions(false));
    REQUIRE(fixture.initialized);
    CHECK(fixture.audio->ListenOutput(Capacity).Error() == ErrorCode::NotReady);
}

TEST(EngineAudio_SignalBusListenerNeedsPatchSlots) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    AudioEngineSubsystem& subsystem = *fixture.audio;
    SignalBusListener listeners[audio::MaxSignalPatches];
    for (SignalBusListener& listener : listeners) {
        auto made = subsystem.ListenSignalBus(Target(), PumpFrames);
        REQUIRE(made);
        listener = Move(made.Value());
    }

    REQUIRE(fixture.Frames(2));
    CHECK(subsystem.ControlStats().signalBusListeners == audio::MaxSignalPatches);
    CHECK(subsystem.ControlStats().graphBusRejected == 0);
    CHECK(!listeners[audio::MaxSignalPatches - 1].HasFailed());

    auto over = subsystem.ListenSignalBus(Target(), PumpFrames);
    REQUIRE(over);
    REQUIRE(fixture.Frames(2));
    CHECK(over.Value().HasFailed());
    CHECK(subsystem.ControlStats().graphBusRejected == 1);
    CHECK(subsystem.ControlStats().signalBusListeners == audio::MaxSignalPatches);

    // 하나를 놓으면 다음 듣기가 그 칸을 쓴다.
    listeners[0] = SignalBusListener{};
    REQUIRE(fixture.Frames(ReleaseFrames));
    auto again = subsystem.ListenSignalBus(Target(), PumpFrames);
    REQUIRE(again);
    REQUIRE(fixture.Frames(2));
    CHECK(!again.Value().HasFailed());
    CHECK(subsystem.ControlStats().signalBusListeners == audio::MaxSignalPatches);
}

TEST(EngineAudio_SignalBusListenerNeedsOutput) {
    AudioEngine fixture(DeterministicOptions(false));
    REQUIRE(fixture.initialized);
    CHECK(fixture.audio->ListenSignalBus(Target(), Capacity).Error() == ErrorCode::NotReady);
}

TEST(EngineAudio_SignalBusListenerOutlivesTheEngine) {
    SignalBusListener listener;
    {
        AudioEngine fixture(DeterministicOptions(true));
        REQUIRE(fixture.initialized);
        auto made = fixture.audio->ListenSignalBus(Target(), Capacity);
        REQUIRE(made);
        listener = Move(made.Value());
        REQUIRE(PlaySource(fixture, Target()));
        REQUIRE(fixture.Frames(SettleFrames));
        REQUIRE(fixture.engine.Shutdown());
        // 엔진이 끝나도 받은 표본은 남는다. 링은 fixture의 allocator에서 왔으므로 그 안에서 놓는다.
        CHECK(ReadAll(listener).frames != 0);
        CHECK(ReadAll(listener).frames == 0);
        listener = SignalBusListener{};
    }

    CHECK(!listener.IsValid());
}

} // namespace signal_bus_listener_tests_file
