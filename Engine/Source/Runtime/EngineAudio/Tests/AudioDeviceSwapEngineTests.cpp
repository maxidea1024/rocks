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
    audio::AudioDeviceId lastRequested;
};

EngineFakeState FakeState;

class EngineFake final : public audio::AudioOutputBackend {
public:
    Result<audio::AudioOutputFormat> Open(const audio::AudioOutputRequest& request,
                                          audio::AudioOutputCallback& callback) noexcept override {
        (void)callback;
        ++FakeState.opens;
        FakeState.lastRequested = request.device;
        audio::AudioOutputFormat format;
        format.sampleRate = request.sampleRate != 0 ? request.sampleRate : TestRate;
        format.layout = request.layout;
        format.callbackFrames = request.callbackFrames;
        return Result<audio::AudioOutputFormat>::Success(format);
    }

    Result<void> Start() noexcept override {
        return Result<void>::Success();
    }

    Result<void> Stop() noexcept override {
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
