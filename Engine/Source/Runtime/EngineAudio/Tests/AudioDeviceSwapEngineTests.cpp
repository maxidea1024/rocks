#include "AudioEngineTestSupport.h"

#include <Config/ConsoleSettings.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// AU9b 엔진 장치 교체 시험이다(Docs/Design/AudioSystem 3.50.8절): 시험 factory 훅으로 가짜
// backend를 꽂아 프레임 시작의 계기(장치 잃음 > 기본 변경 > reroute)가 교체를 일으키고 장치
// 정보(교체 수· 사유)가 바뀌는지, 콘솔 audio.devices·audio.device가 장치 목록과 교체 요청을
// 다루는지, 실 backend 없는 엔진의 SwapDevice가 NotReady인지 본다. 렌더는 수동이라 교체가 요청
// 안에서 끝난다.
using namespace rocks;
namespace audio_device_swap_engine_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr uint32 FakeDeviceCount = 2;

// 가짜 backend 상태다(factory가 함수 포인터라 파일 정적 — 시험마다 다시 채운다).
struct EngineFakeState {
    uint32 events = 0;
    uint32 opens = 0;
    uint32 starts = 0;
    uint32 stops = 0;
    // 참이면 Open이 Busy다(다른 앱이 소리를 쥠).
    bool busy = false;
    audio::AudioDeviceId lastRequested;
};

EngineFakeState FakeState;

// 가짜 오디오 포커스가 받은 부름 수다.
struct FocusCalls {
    uint32 requests = 0;
    uint32 releases = 0;
};

class EngineFake final : public audio::AudioOutputBackend {
public:
    Result<audio::AudioOutputFormat> Open(const audio::AudioOutputRequest& request,
                                          audio::AudioOutputCallback& callback) noexcept override {
        (void)callback;
        ++FakeState.opens;
        FakeState.lastRequested = request.device;
        if (FakeState.busy) {
            return Result<audio::AudioOutputFormat>::Failure(ErrorCode::Busy);
        }

        audio::AudioOutputFormat format;
        format.sampleRate = request.sampleRate != 0 ? request.sampleRate : TestRate;
        format.layout = request.layout;
        format.callbackFrames = request.callbackFrames;
        return Result<audio::AudioOutputFormat>::Success(format);
    }

    Result<void> Start() noexcept override {
        ++FakeState.starts;
        return Result<void>::Success();
    }

    Result<void> Stop() noexcept override {
        ++FakeState.stops;
        return Result<void>::Success();
    }

    void Close() noexcept override {
    }

    Result<uint32> EnumerateDevices(Span<audio::AudioDeviceInfo> out) noexcept override {
        const char* names[FakeDeviceCount] = {"Speakers", "Headphones"};
        const char* ids[FakeDeviceCount] = {"fake-0", "fake-1"};
        for (uint32 index = 0; index < FakeDeviceCount && index < out.Size(); ++index) {
            platform::MemoryCopy(out[index].name, names[index],
                                 StringView(names[index]).ByteCount());
            platform::MemoryCopy(out[index].id.text, ids[index],
                                 StringView(ids[index]).ByteCount());
            out[index].isDefault = index == 0;
        }

        return Result<uint32>::Success(FakeDeviceCount);
    }

    const char* Name() const noexcept override {
        return "EngineFake";
    }

    int32 LastNativeError() const noexcept override {
        return 0;
    }

    uint32 PollDeviceEvents() noexcept override {
        const uint32 events = FakeState.events;
        FakeState.events = 0;
        return events;
    }
};

Result<UniquePtr<audio::AudioOutputBackend>> MakeEngineFake(Allocator& allocator) noexcept {
    auto made = UniquePtr<EngineFake>::TryMake(allocator);
    if (!made) {
        return Result<UniquePtr<audio::AudioOutputBackend>>::Failure(made.Error());
    }

    return Result<UniquePtr<audio::AudioOutputBackend>>::Success(
        UniquePtr<audio::AudioOutputBackend>(Move(made.Value())));
}

AudioEngineHostOptions FakeOptions() noexcept {
    FakeState = EngineFakeState{};
    AudioEngineHostOptions options = DeterministicOptions(true);
    options.useBackend = true;
    options.backendFactory = &MakeEngineFake;
    return options;
}

struct Transcript final : config::ConsoleSink {
    explicit Transcript(Allocator& allocator) noexcept : text(allocator) {
    }

    Result<void> Write(StringView value) noexcept override {
        return text.TryAppend(value);
    }

    String text;
};

} // namespace

// 계기: 장치 잃음과 기본 변경이 함께 오면 잃음이 사유이고, 그다음 reroute도 교체를 일으킨다. 교체는
// 기본 장치(빈 id)로 열고 장치 정보의 교체 수·사유가 바뀐다.
TEST(EngineAudio_DeviceSwapTriggers) {
    AudioEngine fixture(FakeOptions());
    REQUIRE(fixture.initialized);
    const audio::AudioOutputDeviceInfo* info = fixture.audio->OutputDeviceInfo();
    REQUIRE(info != nullptr && !info->usingNull);
    CHECK(FakeState.opens == 1);

    FakeState.events = audio::AudioDeviceEventLost | audio::AudioDeviceEventDefaultChanged;
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    info = fixture.audio->OutputDeviceInfo();
    CHECK(FakeState.opens == 2 && FakeState.lastRequested.IsDefault());
    CHECK(info->swaps == 1 && info->lastSwapReason == audio::AudioDeviceSwapReason::DeviceLost);

    FakeState.events = audio::AudioDeviceEventRerouted;
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    info = fixture.audio->OutputDeviceInfo();
    CHECK(info->swaps == 2 && info->lastSwapReason == audio::AudioDeviceSwapReason::Rerouted);
}

// 앱이 뒤로 가면 장치가 멈추고 묶음을 보내지 않는다. 그동안의 재생 명령과 장치 이벤트는 돌아온 뒤에
// 처리한다. 활성만 잃은 것은 장치를 멈추지 않는다.
TEST(EngineAudio_BackgroundSuspendsDevice) {
    AudioEngine fixture(FakeOptions());
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    fixture.engine.DispatchAppLifecycleEvent(platform::AppLifecycleEvent::Deactivated);
    CHECK(FakeState.stops == 0);

    fixture.engine.DispatchAppLifecycleEvent(platform::AppLifecycleEvent::EnteredBackground);
    CHECK(FakeState.stops == 1 && FakeState.starts == 1);
    const uint64 submitted = fixture.audio->Stats().submittedBatches;
    const SoundSourceRef sound =
        MakeSound(fixture.allocator, MakeConstantPcm(fixture.allocator, 0.5f, TestRate), true);
    auto played = fixture.audio->Play2D(sound);
    REQUIRE(played);
    FakeState.events = audio::AudioDeviceEventLost;
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    CHECK(fixture.audio->Stats().submittedBatches == submitted && FakeState.opens == 1);

    fixture.engine.DispatchAppLifecycleEvent(platform::AppLifecycleEvent::EnteredForeground);
    CHECK(FakeState.starts == 2 && FakeState.opens == 1);
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    CHECK(fixture.audio->Stats().submittedBatches > submitted);
    CHECK(fixture.audio->Status(played.Value()) != PlaybackStatus::Finished);
    // 멈춘 동안 온 장치 이벤트가 이제 교체를 일으켰다.
    CHECK(FakeState.opens == 2);
}

// audio.otherapps.interrupt가 1이면 포커스를 한 번 요청하고, 잃은 동안 주 이득이 0이다. 뒤로 가거나
// 설정을 끄거나 엔진이 끝나면 놓는다. 사용자가 돌아오면 다시 요청한다.
TEST(EngineAudio_AudioFocusSilencesAndReleases) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    FocusCalls calls;
    AudioEngineHostOptions options = FakeOptions();
    options.focus.user = &calls;
    options.focus.request = [](void* user) noexcept { ++static_cast<FocusCalls*>(user)->requests; };
    options.focus.release = [](void* user) noexcept { ++static_cast<FocusCalls*>(user)->releases; };
    AudioEngine fixture(options, &context);
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    auto made = SharedPtr<Transcript>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(made);
    const SharedPtr<Transcript> transcript = made.Value();
    // 기본은 다른 앱과 함께 낸다. 요청하지 않은 포커스의 알림은 소리를 바꾸지 않는다.
    CHECK(calls.requests == 0 && calls.releases == 0);
    const uint64 before = fixture.audio->ControlStats().masterGainCommands;
    fixture.engine.DispatchAppLifecycleEvent(platform::AppLifecycleEvent::AudioFocusLost);
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    CHECK(fixture.audio->ControlStats().masterGainCommands == before);

    REQUIRE(context.ExecuteConsoleLine("audio.otherapps.interrupt 1", transcript));
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    CHECK(calls.requests == 1 && calls.releases == 0);

    // 잃으면 이득 명령이 하나 간다. OS가 스스로 줄이는 Duck은 아무것도 바꾸지 않는다.
    fixture.engine.DispatchAppLifecycleEvent(platform::AppLifecycleEvent::AudioFocusDuck);
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    CHECK(fixture.audio->ControlStats().masterGainCommands == before);
    fixture.engine.DispatchAppLifecycleEvent(platform::AppLifecycleEvent::AudioFocusLost);
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    CHECK(fixture.audio->ControlStats().masterGainCommands == before + 1);
    CHECK(calls.requests == 1);

    // 사용자가 돌아오면 다시 요청한다. 받을 때까지 조용하다.
    fixture.engine.DispatchAppLifecycleEvent(platform::AppLifecycleEvent::Activated);
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    CHECK(calls.requests == 2);
    CHECK(fixture.audio->ControlStats().masterGainCommands == before + 1);
    fixture.engine.DispatchAppLifecycleEvent(platform::AppLifecycleEvent::AudioFocusGained);
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    CHECK(fixture.audio->ControlStats().masterGainCommands == before + 2);

    fixture.engine.DispatchAppLifecycleEvent(platform::AppLifecycleEvent::EnteredBackground);
    CHECK(calls.releases == 1);
    fixture.engine.DispatchAppLifecycleEvent(platform::AppLifecycleEvent::EnteredForeground);
    REQUIRE(fixture.engine.RunFrame());
    CHECK(calls.requests == 3);
    REQUIRE(context.ExecuteConsoleLine("audio.otherapps.interrupt 0", transcript));
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    CHECK(calls.requests == 3 && calls.releases == 2);
    REQUIRE(context.ExecuteConsoleLine("audio.otherapps.interrupt 1", transcript));
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    CHECK(fixture.engine.Shutdown());
    CHECK(calls.requests == 4 && calls.releases == 3);
}

// iOS는 뒤로 간 앱의 소리를 OS가 끄므로 놓지 않는다. 끝날 때는 놓는다.
TEST(EngineAudio_AudioFocusStaysInBackground) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    FocusCalls calls;
    AudioEngineHostOptions options = FakeOptions();
    options.focus.user = &calls;
    options.focus.request = [](void* user) noexcept { ++static_cast<FocusCalls*>(user)->requests; };
    options.focus.release = [](void* user) noexcept { ++static_cast<FocusCalls*>(user)->releases; };
    options.focus.keepInBackground = true;
    AudioEngine fixture(options, &context);
    REQUIRE(fixture.initialized);
    auto made = SharedPtr<Transcript>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(made);
    REQUIRE(context.ExecuteConsoleLine("audio.otherapps.interrupt 1", made.Value()));
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    CHECK(calls.requests == 1);
    fixture.engine.DispatchAppLifecycleEvent(platform::AppLifecycleEvent::EnteredBackground);
    fixture.engine.DispatchAppLifecycleEvent(platform::AppLifecycleEvent::EnteredForeground);
    REQUIRE(fixture.engine.RunFrame());
    CHECK(calls.requests == 1 && calls.releases == 0);
    CHECK(fixture.engine.Shutdown());
    CHECK(calls.releases == 1);
}

// 인터럽션(iOS 전화): 장치를 잃고 다시 열지 못하는 동안 Null로 시간이 흐른다. 끝 알림이 오면 재시도
// 간격을 기다리지 않고 연다.
TEST(EngineAudio_InterruptionReopensAtOnce) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(FakeOptions(), &context);
    REQUIRE(fixture.initialized);
    auto made = SharedPtr<Transcript>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(made);
    // 시험이 도는 동안 재시도 간격이 차지 않게 한다.
    REQUIRE(context.ExecuteConsoleLine("audio.device.retryms 60000", made.Value()));
    REQUIRE(fixture.engine.RunFrame());
    FakeState.busy = true;
    FakeState.events = audio::AudioDeviceEventLost;
    fixture.engine.DispatchAppLifecycleEvent(platform::AppLifecycleEvent::AudioFocusLostTransient);
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    CHECK(fixture.audio->OutputDeviceInfo()->usingNull && FakeState.opens == 2);

    FakeState.busy = false;
    fixture.engine.DispatchAppLifecycleEvent(platform::AppLifecycleEvent::AudioFocusGained);
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    CHECK(!fixture.audio->OutputDeviceInfo()->usingNull && FakeState.opens == 3);
    // 한 번만 한다.
    REQUIRE(fixture.engine.RunFrame());
    CHECK(FakeState.opens == 3);
}

// 뒤에 있는 채 끝나도 닫는다.
TEST(EngineAudio_ShutsDownInBackground) {
    AudioEngine fixture(FakeOptions());
    REQUIRE(fixture.initialized);
    fixture.engine.DispatchAppLifecycleEvent(platform::AppLifecycleEvent::EnteredBackground);
    CHECK(fixture.engine.Shutdown());
}

// 콘솔: audio.devices가 목록을, audio.device 1이 그 장치로의 교체를, 범위 밖 index는 NotFound를
// 낸다.
TEST(EngineAudio_DeviceSwapConsole) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(FakeOptions(), &context);
    REQUIRE(fixture.initialized);
    // 명령 대상 묶기는 다음 Sync에 반영된다(엔진 프레임 하나).
    REQUIRE(fixture.engine.RunFrame());
    auto made = SharedPtr<Transcript>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(made);
    const SharedPtr<Transcript> transcript = made.Value();
    REQUIRE(context.ExecuteConsoleLine("audio.devices", transcript));
    REQUIRE(context.ExecuteConsoleLine("audio.device 7", transcript));
    REQUIRE(fixture.engine.RunFrame());
    // 교체는 수동 렌더라 그 명령 안에서 끝나고 다음 프레임 시작에 거둔다(그 전 요청은 Busy).
    REQUIRE(context.ExecuteConsoleLine("audio.device 1", transcript));
    REQUIRE(fixture.engine.RunFrame());
    REQUIRE(fixture.engine.RunFrame());
    const StringView text = transcript->text.View();
    CHECK(text.Find(StringView("device 0 Speakers (default)"), StringComparison::CaseSensitive) !=
          IndexNone);
    CHECK(text.Find(StringView("2 devices"), StringComparison::CaseSensitive) != IndexNone);
    CHECK(text.Find(StringView("audio.device: command failed (NotFound)"),
                    StringComparison::CaseSensitive) != IndexNone);
    CHECK(StringView(FakeState.lastRequested.text) == StringView("fake-1"));
    CHECK(fixture.audio->OutputDeviceInfo()->lastSwapReason ==
          audio::AudioDeviceSwapReason::Requested);
}

// 실 backend가 없는 엔진(Null만)은 교체할 수 없다.
TEST(EngineAudio_DeviceSwapWithoutBackend) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    CHECK(fixture.audio->SwapDevice(audio::AudioDeviceId{}).Error() == ErrorCode::NotReady);
}

} // namespace audio_device_swap_engine_tests_file
