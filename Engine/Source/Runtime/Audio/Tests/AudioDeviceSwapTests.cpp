#include "../Private/OutputDeviceText.h"
#include "AudioTestSupport.h"

#include <Audio/AudioOutputDevice.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>
#include <string.h>

// AU9b 장치 교체 시험이다(Docs/Design/AudioSystem 3.50.8절): 믹서 유지(같은 voice가 이어 남),
// 옛 backend Stop·Close 뒤 새 Open·Start 순서(콜백 장벽), 열기 실패 → Null → 재시도 복귀, 다른
// 레이아웃 장치의 AC-3 이득 행렬, 주기가 다른 장치의 링 재생성, Int16 장치, Busy, 장치 이벤트 전달,
// 멈춘 콜백 감지(연속 두 번·경과 재설정), 스레드 렌더에서 Stop이 막혀도 부른 스레드가 막히지 않음.
// 수동 렌더는 요청 안에서 교체를 끝내고, 스레드 렌더는 gate 사건으로만 순서를 맞춘다(sleep 없음).
using namespace rocks;
namespace audio_device_swap_tests_file {

using namespace rocks::audio;

namespace {

constexpr uint32 Block = 256;
constexpr uint32 Rate = DefaultMixSampleRate;
constexpr uint32 ClipFrames = 48000;
constexpr float Tolerance = 1.0e-5f;
constexpr uint32 LongCallbackFrames = 4096;
constexpr uint64 StallNs = 5000000000ull;
constexpr uint32 GateTimeoutMs = 10000;
constexpr uint32 SpinLimit = 100000000;

// 가짜 backend 설정이다(교체 사이에 시험이 바꾼다).
struct SwapFakeState {
    ErrorCode openError = ErrorCode::None;
    // 다음 Start 한 번만 실패시킨다.
    ErrorCode startError = ErrorCode::None;
    // 0이면 요청 레이아웃 칸 그대로다(장치 위치 없음).
    uint32 deviceChannels = 0;
    AudioChannel positions[MaxDeviceChannels] = {};
    uint32 callbackFrames = Block;
    AudioSampleFormat sampleFormat = AudioSampleFormat::Float32;
    uint32 events = 0;
    // 호출 기록('O'pen·'S'tart·s'T'op·'C'lose).
    char calls[64] = {};
    uint32 count = 0;
    AudioOutputCallback* callback = nullptr;
    AudioOutputFormat format;
    // 여는 장치의 이름이다.
    const char* deviceName = "First Speakers";
    bool running = false;
    // 스레드 렌더 시험: Stop에 들어왔다는 알림, Stop을 막는 gate, Start 알림이다.
    platform::ManualResetEvent* stopping = nullptr;
    platform::ManualResetEvent* stopGate = nullptr;
    platform::ManualResetEvent* started = nullptr;

    void Add(char call) noexcept {
        if (count + 1 < sizeof(calls)) {
            calls[count++] = call;
        }
    }
};

class SwapFake final : public AudioOutputBackend {
public:
    explicit SwapFake(SwapFakeState& state) noexcept : state_(state) {
    }

    Result<AudioOutputFormat> Open(const AudioOutputRequest& request,
                                   AudioOutputCallback& callback) noexcept override {
        state_.Add('O');
        if (state_.openError != ErrorCode::None) {
            return Result<AudioOutputFormat>::Failure(state_.openError);
        }

        AudioOutputFormat format;
        format.sampleRate = request.sampleRate;
        format.layout = request.layout;
        format.callbackFrames = state_.callbackFrames;
        format.sampleFormat = state_.sampleFormat;
        if (request.deviceChannels && state_.deviceChannels != 0) {
            format.deviceChannels = state_.deviceChannels;
            for (uint32 index = 0; index < MaxDeviceChannels; ++index) {
                format.devicePositions[index] = state_.positions[index];
            }
        }

        state_.callback = &callback;
        state_.format = format;
        return Result<AudioOutputFormat>::Success(format);
    }

    Result<void> Start() noexcept override {
        state_.Add('S');
        if (state_.startError != ErrorCode::None) {
            const ErrorCode error = state_.startError;
            state_.startError = ErrorCode::None;
            return Result<void>::Failure(error);
        }

        state_.running = true;
        if (state_.started != nullptr) {
            state_.started->Signal();
        }

        return Result<void>::Success();
    }

    Result<void> Stop() noexcept override {
        state_.Add('T');
        if (state_.stopping != nullptr) {
            state_.stopping->Signal();
        }

        if (state_.stopGate != nullptr) {
            (void)state_.stopGate->Wait(GateTimeoutMs);
        }

        state_.running = false;
        return Result<void>::Success();
    }

    void Close() noexcept override {
        state_.Add('C');
        state_.callback = nullptr;
    }

    Result<uint32> EnumerateDevices(Span<AudioDeviceInfo> out) noexcept override {
        (void)out;
        return Result<uint32>::Success(0);
    }

    const char* Name() const noexcept override {
        return "SwapFake";
    }

    // 지금 열린 장치의 이름이다(닫혔으면 빈 글).
    usize DeviceName(Span<char> out) const noexcept override {
        const char* name = state_.callback != nullptr ? state_.deviceName : "";
        const usize length = strlen(name);
        if (length + 1 > out.Size()) {
            return AudioOutputBackend::DeviceName(out);
        }

        platform::MemoryCopy(out.Data(), name, length + 1);
        return length;
    }

    int32 LastNativeError() const noexcept override {
        return 0;
    }

    uint32 PollDeviceEvents() noexcept override {
        const uint32 events = state_.events;
        state_.events = 0;
        return events;
    }

private:
    SwapFakeState& state_;
};

AudioMixerConfig ConfigOf(ChannelLayout layout) noexcept {
    AudioMixerConfig config;
    config.blockFrames = Block;
    config.layout = layout;
    config.masterLimiterEnabled = false;
    config.maxVoices = 8;
    config.maxClips = 4;
    return config;
}

UniquePtr<AudioOutputDevice> OpenWithFake(SwapFakeState& state, ChannelLayout layout,
                                          AudioRenderMode mode, Allocator& allocator) noexcept {
    auto fake = UniquePtr<SwapFake>::TryMake(allocator, state);
    if (!fake) {
        platform::Fatal("Audio device swap test backend was not allocated");
    }

    AudioOutputRequest request;
    request.sampleRate = Rate;
    request.layout = layout;
    request.callbackFrames = Block;
    AudioOutputDeviceOptions options;
    options.renderMode = mode;
    options.nullMode = NullAudioOutputMode::Manual;
    auto opened = AudioOutputDevice::TryOpen(ConfigOf(layout),
                                             UniquePtr<AudioOutputBackend>(Move(fake.Value())),
                                             request, options, allocator);
    if (!opened) {
        platform::Fatal("Audio device swap test device did not open");
    }

    return Move(opened.Value());
}

// 칸 c가 levels[c]인 상수 clip을 loop로 튼다.
struct WideClip {
    WideClip(uint32 channelCount, const float* levels, Allocator& allocator) noexcept
        : samples(allocator), channels(channelCount) {
        if (!samples.TryResize(static_cast<usize>(channelCount) * ClipFrames)) {
            platform::Fatal("Audio device swap test clip allocation failed");
        }

        for (uint32 channel = 0; channel < channelCount; ++channel) {
            for (uint32 frame = 0; frame < ClipFrames; ++frame) {
                samples[static_cast<usize>(channel) * ClipFrames + frame] = levels[channel];
            }
        }
    }

    void Play(AudioOutputDevice& device) const noexcept {
        AudioClipDesc desc;
        desc.channelCount = channels;
        desc.frameCount = ClipFrames;
        desc.sampleRate = Rate;
        for (uint32 channel = 0; channel < channels; ++channel) {
            desc.channels[channel] = samples.Data() + static_cast<usize>(channel) * ClipFrames;
        }

        auto clip = device.Mixer().RegisterClip(desc);
        auto voice = device.Mixer().AcquireVoice();
        if (!clip || !voice) {
            platform::Fatal("Audio device swap test clip was rejected");
        }

        auto play = device.Mixer().PreparePlay(voice.Value(), clip.Value(), 0, true, {});
        if (!play || !device.Submit(play.Value())) {
            platform::Fatal("Audio device swap test play was rejected");
        }
    }

    Array<float> samples;
    uint32 channels;
};

// 수동 렌더: 링을 채우고 가짜 장치 콜백을 frames만큼 부른 뒤 마지막 frame의 칸 값을 돌려준다.
void PumpFake(AudioOutputDevice& device, SwapFakeState& state, uint32 frames,
              float* last) noexcept {
    device.RenderAvailable();
    const uint32 channels = state.format.deviceChannels != 0 ? state.format.deviceChannels
                                                             : ChannelCount(state.format.layout);
    float floats[LongCallbackFrames * MaxOutputChannels] = {};
    int16 shorts[LongCallbackFrames * MaxOutputChannels] = {};
    AudioOutputView view;
    view.frames = frames;
    view.channels = channels;
    view.format = state.format.sampleFormat;
    view.data = view.format == AudioSampleFormat::Float32 ? static_cast<void*>(floats)
                                                          : static_cast<void*>(shorts);
    state.callback->Fill(view);
    for (uint32 channel = 0; channel < channels && last != nullptr; ++channel) {
        const usize at = static_cast<usize>(frames - 1) * channels + channel;
        last[channel] = view.format == AudioSampleFormat::Float32
                            ? floats[at]
                            : static_cast<float>(shorts[at]) / 32767.0f;
    }

    device.RenderAvailable();
}

// 열 때 미리 채운 무음 칸을 지나도록 링 칸 수보다 두 번 더 부른다.
void PumpSettled(AudioOutputDevice& device, SwapFakeState& state, float* last) noexcept {
    for (uint32 round = 0; round < device.Info().bufferCount + 2; ++round) {
        PumpFake(device, state, Block, last);
    }
}

bool Near(float actual, float expected, float tolerance = Tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

} // namespace

// 수동 렌더 교체: 옛 backend Stop·Close 뒤 새 Open·Start이고, 믹서·voice가 남아 같은 값이 이어
// 난다. 끝난 교체는 PollSwap이 한 번 Succeeded로 알리고 장치 정보가 바뀐다. 끝나기 전 두 번째
// 요청은 Busy다.
TEST(Audio_DeviceSwap_KeepsMixerAndVoice) {
    SystemAllocator allocator;
    SwapFakeState state;
    UniquePtr<AudioOutputDevice> device =
        OpenWithFake(state, ChannelLayout::Stereo, AudioRenderMode::Manual, allocator);
    CHECK(device->HasBackend() && !device->Info().usingNull);
    const float one[] = {0.4f};
    const WideClip clip(1, one, allocator);
    clip.Play(*device);
    float values[MaxOutputChannels] = {};
    PumpSettled(*device, state, values);
    CHECK(Near(values[0], 0.2f) && Near(values[1], 0.2f));

    state.count = 0;
    state.calls[0] = 0;
    CHECK(strcmp(device->Info().deviceName, "First Speakers") == 0);
    state.deviceName = "Second Speakers";
    REQUIRE(device->RequestSwap(AudioDeviceId{}, AudioDeviceSwapReason::Requested));
    CHECK(device->RequestSwap(AudioDeviceId{}, AudioDeviceSwapReason::Requested).Error() ==
          ErrorCode::Busy);
    CHECK(device->PollSwap() == AudioDeviceSwapStatus::Succeeded);
    CHECK(device->PollSwap() == AudioDeviceSwapStatus::Idle);
    CHECK(strcmp(device->Info().deviceName, "Second Speakers") == 0);
    CHECK(platform::MemoryCompare(state.calls, "TCOS", sizeof("TCOS")) == 0);
    CHECK(device->Info().swaps == 1 &&
          device->Info().lastSwapReason == AudioDeviceSwapReason::Requested);
    PumpFake(*device, state, Block, values);
    PumpFake(*device, state, Block, values);
    CHECK(Near(values[0], 0.2f) && Near(values[1], 0.2f));
}

// 열기 실패 → Null(FellBackToNull, swapFailures) → 재시도가 성공하면 실 장치로 돌아간다.
TEST(Audio_DeviceSwap_NullFallbackAndRetry) {
    SystemAllocator allocator;
    SwapFakeState state;
    UniquePtr<AudioOutputDevice> device =
        OpenWithFake(state, ChannelLayout::Stereo, AudioRenderMode::Manual, allocator);
    state.openError = ErrorCode::NotFound;
    REQUIRE(device->RequestSwap(AudioDeviceId{}, AudioDeviceSwapReason::DeviceLost));
    CHECK(device->PollSwap() == AudioDeviceSwapStatus::FellBackToNull);
    CHECK(device->Info().usingNull && device->NullOutput() != nullptr);
    CHECK(device->Info().swapFailures == 1);
    CHECK(device->Info().deviceName[0] == '\0');
    CHECK(device->PollDeviceEvents() == 0);
    state.openError = ErrorCode::None;
    REQUIRE(device->RequestSwap(AudioDeviceId{}, AudioDeviceSwapReason::Retry));
    CHECK(device->PollSwap() == AudioDeviceSwapStatus::Succeeded);
    CHECK(!device->Info().usingNull && device->NullOutput() == nullptr);
    CHECK(strcmp(device->Info().deviceName, "First Speakers") == 0);
}

// 로그에 쓰는 장치 이름과 고른 방법이다(3.68.2절).
TEST(Audio_DeviceLogText) {
    AudioOutputDeviceInfo info;
    CHECK(strcmp(OutputDeviceLabel(info), "unknown") == 0);
    CHECK(strcmp(OutputDeviceChoice(info), "system default") == 0);
    const char name[] = "Speakers";
    platform::MemoryCopy(info.deviceName, name, sizeof(name));
    info.device.text[0] = 'x';
    CHECK(strcmp(OutputDeviceLabel(info), "Speakers") == 0);
    CHECK(strcmp(OutputDeviceChoice(info), "selected") == 0);
    // Null이면 앞에 연 장치의 이름과 고른 장치가 남아 있어도 쓰지 않는다.
    info.usingNull = true;
    CHECK(strcmp(OutputDeviceLabel(info), "none") == 0);
    CHECK(strcmp(OutputDeviceChoice(info), "no output") == 0);
}

// 다른 레이아웃 장치(5.1 믹서 → stereo 장치): 콜백이 AC-3 이득 행렬로 줄인다(FL + 0.707 FC + 0.707
// SL). 주기가 긴 장치(4096 frame)로 바꾸면 링을 다시 만들어 한 콜백을 underrun 없이 채운다.
TEST(Audio_DeviceSwap_LayoutMatrixAndRingRebuild) {
    SystemAllocator allocator;
    SwapFakeState state;
    UniquePtr<AudioOutputDevice> device =
        OpenWithFake(state, ChannelLayout::Surround51, AudioRenderMode::Manual, allocator);
    const float levels[] = {0.1f, 0.2f, 0.05f, 0.03f, 0.04f, 0.06f};
    const WideClip clip(6, levels, allocator);
    clip.Play(*device);
    float values[MaxOutputChannels] = {};
    PumpSettled(*device, state, values);

    const uint32 oldBuffers = device->Info().bufferCount;
    const uint64 renderSamplesBefore = device->RenderTimingSnapshot().render.samples;
    state.deviceChannels = 2;
    state.positions[0] = AudioChannel::FrontLeft;
    state.positions[1] = AudioChannel::FrontRight;
    state.callbackFrames = LongCallbackFrames;
    REQUIRE(device->RequestSwap(AudioDeviceId{}, AudioDeviceSwapReason::DefaultChanged));
    CHECK(device->PollSwap() == AudioDeviceSwapStatus::Succeeded);
    CHECK(device->Info().deviceLayout == ChannelLayout::Stereo);
    CHECK(device->Info().format.layout == ChannelLayout::Surround51);
    CHECK(device->Info().bufferCount > oldBuffers);
    // 링을 다시 만들어도 렌더 시간 누계는 이어진다(AudioRT 객체는 그대로 — 3.50.10절).
    CHECK(device->RenderTimingSnapshot().render.samples >= renderSamplesBefore);
    CHECK(device->RenderTimingSnapshot().render.samples ==
          device->RenderCountersSnapshot().renderedBlocks);
    const uint64 underrunBefore = device->RingCountersSnapshot().underrunFrames;
    PumpFake(*device, state, LongCallbackFrames, values);
    CHECK(device->RingCountersSnapshot().underrunFrames == underrunBefore);
    CHECK(Near(values[0], 0.1f + 0.707f * 0.05f + 0.707f * 0.04f));
    CHECK(Near(values[1], 0.2f + 0.707f * 0.05f + 0.707f * 0.06f));
}

// Int16 장치로 바꿔도 같은 값(32767 배율)이다.
TEST(Audio_DeviceSwap_Int16Device) {
    SystemAllocator allocator;
    SwapFakeState state;
    UniquePtr<AudioOutputDevice> device =
        OpenWithFake(state, ChannelLayout::Stereo, AudioRenderMode::Manual, allocator);
    const float one[] = {0.4f};
    const WideClip clip(1, one, allocator);
    clip.Play(*device);
    float values[MaxOutputChannels] = {};
    PumpSettled(*device, state, values);
    state.sampleFormat = AudioSampleFormat::Int16;
    REQUIRE(device->RequestSwap(AudioDeviceId{}, AudioDeviceSwapReason::Requested));
    CHECK(device->PollSwap() == AudioDeviceSwapStatus::Succeeded);
    PumpFake(*device, state, Block, values);
    CHECK(Near(values[0], 0.2f, 1.0e-4f) && Near(values[1], 0.2f, 1.0e-4f));
}

// 장치 이벤트는 실 backend가 돌 때 그대로 전달되고(교체 중·Null은 0), 멈춘 콜백 감지는 수동
// 렌더에서 보지 않는다.
TEST(Audio_DeviceSwap_EventsAndManualStall) {
    SystemAllocator allocator;
    SwapFakeState state;
    UniquePtr<AudioOutputDevice> device =
        OpenWithFake(state, ChannelLayout::Stereo, AudioRenderMode::Manual, allocator);
    state.events = AudioDeviceEventLost | AudioDeviceEventRerouted;
    CHECK(device->PollDeviceEvents() == (AudioDeviceEventLost | AudioDeviceEventRerouted));
    CHECK(device->PollDeviceEvents() == 0);
    CHECK(!device->CheckStall(1, StallNs));
    CHECK(!device->CheckStall(StallNs * 3, StallNs));
}

// 스레드 렌더: 소비가 멈춘 채 기준을 넘고 다음 확인에서도 그대로면 멈춤이다(연속 두 번). 확인
// 사이가 기준보다 길면 기준을 다시 잡는다. Stop이 gate에 막혀도 RequestSwap은 바로 돌아오고 진행
// 중이며, gate를 열면 작업 스레드가 끝낸다.
TEST(Audio_DeviceSwap_ThreadStallAndBlockingStop) {
    SystemAllocator allocator;
    SwapFakeState state;
    UniquePtr<AudioOutputDevice> device =
        OpenWithFake(state, ChannelLayout::Stereo, AudioRenderMode::Thread, allocator);
    const uint64 t0 = 1000;
    CHECK(!device->CheckStall(t0, StallNs));
    CHECK(!device->CheckStall(t0 + StallNs / 2, StallNs));
    CHECK(!device->CheckStall(t0 + StallNs, StallNs));
    CHECK(device->CheckStall(t0 + StallNs + StallNs / 2, StallNs));
    // 큰 경과(중단·절전)는 기준 재설정이다.
    CHECK(!device->CheckStall(t0 + StallNs * 10, StallNs));
    CHECK(!device->CheckStall(t0 + StallNs * 10 + StallNs / 2, StallNs));

    platform::ManualResetEvent gate;
    platform::ManualResetEvent started;
    state.stopGate = &gate;
    state.started = &started;
    REQUIRE(device->RequestSwap(AudioDeviceId{}, AudioDeviceSwapReason::Stalled));
    CHECK(device->IsSwapping());
    CHECK(device->PollSwap() == AudioDeviceSwapStatus::InProgress);
    CHECK(device->PollDeviceEvents() == 0);
    gate.Signal();
    REQUIRE(started.Wait(GateTimeoutMs) == platform::WaitResult::Signaled);
    AudioDeviceSwapStatus status = AudioDeviceSwapStatus::InProgress;
    for (uint32 spin = 0; spin < SpinLimit && status == AudioDeviceSwapStatus::InProgress; ++spin) {
        status = device->PollSwap();
        platform::YieldThread();
    }

    CHECK(status == AudioDeviceSwapStatus::Succeeded);
    CHECK(device->Info().lastSwapReason == AudioDeviceSwapReason::Stalled);
    state.stopGate = nullptr;
    device->Close();
}

// 멈춤: backend만 멈추고 장치는 연 채다. 소비가 없으면 믹서 시계가 멈추고, 다시 시작하면 같은
// voice가 멈춘 표본 바로 다음부터 이어진다. 멈춘 동안 교체 요청과 이벤트, 멈춘 콜백 감지는 쉰다.
TEST(Audio_DeviceSuspend_KeepsPosition) {
    SystemAllocator allocator;
    SwapFakeState state;
    UniquePtr<AudioOutputDevice> device =
        OpenWithFake(state, ChannelLayout::Stereo, AudioRenderMode::Manual, allocator);
    // 표본마다 값이 달라야 이어진 자리가 보인다.
    constexpr float RampPeak = 0.8f;
    constexpr float MonoToStereo = 0.5f;
    const float zero[] = {0.0f};
    WideClip clip(1, zero, allocator);
    for (uint32 at = 0; at < ClipFrames; ++at) {
        clip.samples[at] = RampPeak * static_cast<float>(at) / static_cast<float>(ClipFrames);
    }

    clip.Play(*device);
    float values[MaxOutputChannels] = {};
    PumpSettled(*device, state, values);
    const float before = values[0];
    CHECK(before > 0.0f);

    state.count = 0;
    CHECK(device->Suspend(0) && device->IsSuspended() && !state.running);
    CHECK(device->Suspend(0) && state.count == 1);
    const uint64 frame = device->Mixer().CompletedMixFrame();
    device->RenderAvailable();
    CHECK(device->Mixer().CompletedMixFrame() == frame);
    state.events = AudioDeviceEventLost;
    CHECK(device->PollDeviceEvents() == 0 && device->PollSwap() == AudioDeviceSwapStatus::Idle);
    CHECK(device->RequestSwap(AudioDeviceId{}, AudioDeviceSwapReason::Requested).Error() ==
          ErrorCode::NotReady);

    device->Resume();
    CHECK(!device->IsSuspended() && state.running);
    CHECK(device->PollSwap() == AudioDeviceSwapStatus::Succeeded);
    CHECK(state.count == 2 && state.calls[0] == 'T' && state.calls[1] == 'S');
    CHECK(device->Info().swaps == 0);
    // 멈춘 동안 온 장치 이벤트는 돌아온 뒤 보인다.
    CHECK(device->PollDeviceEvents() == AudioDeviceEventLost);
    PumpFake(*device, state, Block, values);
    const float expected = before + MonoToStereo * RampPeak * static_cast<float>(Block) /
                                        static_cast<float>(ClipFrames);
    CHECK(Near(values[0], expected) && Near(values[1], expected));
    CHECK(device->Mixer().CompletedMixFrame() > frame);
}

// 멈춘 사이 장치가 사라졌으면 기본 장치로 다시 열고, 그것도 안 되면 Null이다.
TEST(Audio_DeviceSuspend_ReopensLostDevice) {
    SystemAllocator allocator;
    SwapFakeState state;
    UniquePtr<AudioOutputDevice> device =
        OpenWithFake(state, ChannelLayout::Stereo, AudioRenderMode::Manual, allocator);
    CHECK(strcmp(device->Info().deviceName, "First Speakers") == 0);
    CHECK(device->Suspend(0));
    state.startError = ErrorCode::NotFound;
    state.deviceName = "Second Speakers";
    device->Resume();
    CHECK(device->PollSwap() == AudioDeviceSwapStatus::Succeeded);
    CHECK(strcmp(device->Info().deviceName, "Second Speakers") == 0);
    CHECK(device->Info().swaps == 1 && !device->Info().usingNull &&
          device->Info().lastSwapReason == AudioDeviceSwapReason::Resumed);

    CHECK(device->Suspend(0));
    state.startError = ErrorCode::NotFound;
    state.openError = ErrorCode::NotFound;
    device->Resume();
    CHECK(device->PollSwap() == AudioDeviceSwapStatus::FellBackToNull && device->Info().usingNull);

    // Null도 멈추고 다시 시작한다.
    CHECK(device->Suspend(0));
    device->Resume();
    CHECK(device->PollSwap() == AudioDeviceSwapStatus::Succeeded && device->Info().usingNull);
    // 이름은 열려 있는 장치를 따라간다(Null은 빈 글).
    CHECK(device->Info().deviceName[0] == '\0');
    device->Close();
    // 닫은 장치에는 멈출 것이 없다.
    CHECK(device->Suspend(0) && !device->IsSuspended());
}

// 실 backend 없이 연 장치(Null만)도 멈추고 다시 시작하며 교체로 세지 않는다.
TEST(Audio_DeviceSuspend_WithoutBackend) {
    SystemAllocator allocator;
    AudioOutputRequest request;
    request.sampleRate = Rate;
    request.layout = ChannelLayout::Stereo;
    request.callbackFrames = Block;
    AudioOutputDeviceOptions options;
    options.renderMode = AudioRenderMode::Manual;
    options.nullMode = NullAudioOutputMode::Manual;
    auto opened =
        AudioOutputDevice::TryOpen(ConfigOf(ChannelLayout::Stereo), UniquePtr<AudioOutputBackend>(),
                                   request, options, allocator);
    REQUIRE(opened);
    AudioOutputDevice& device = *opened.Value();
    REQUIRE(!device.HasBackend() && device.Info().usingNull);
    CHECK(device.Suspend(0));
    device.Resume();
    CHECK(device.PollSwap() == AudioDeviceSwapStatus::Succeeded && !device.IsSwapping());
    CHECK(device.Info().usingNull && device.Info().swaps == 0);
}

// 앞 멈춤의 늦은 끝을 새 멈춤의 끝으로 보지 않는다: 시간을 넘긴 멈춤이 Stop 안에 있을 때 재개하고
// 다시 멈추면, 두 번째 Stop까지 끝나야 true다.
TEST(Audio_DeviceSuspend_WaitsForOwnRequest) {
    SystemAllocator allocator;
    SwapFakeState state;
    UniquePtr<AudioOutputDevice> device =
        OpenWithFake(state, ChannelLayout::Stereo, AudioRenderMode::Thread, allocator);
    platform::ManualResetEvent gate;
    platform::ManualResetEvent stopping;
    state.count = 0;
    state.stopGate = &gate;
    state.stopping = &stopping;
    CHECK(!device->Suspend(0));
    REQUIRE(stopping.Wait(GateTimeoutMs) == platform::WaitResult::Signaled);
    device->Resume();
    gate.Signal();
    CHECK(device->Suspend(GateTimeoutMs));
    CHECK(state.count == 3 && !state.running);
    CHECK(state.calls[0] == 'T' && state.calls[1] == 'S' && state.calls[2] == 'T');
    device->Close();
}

// 스레드 렌더: 진행 중인 교체가 끝난 뒤 멈춘다. 기다리는 시간이 지나도 일은 이어지고, 그 사이의
// Resume은 멈춤을 취소한다. 멈추는 중의 Resume은 멈춤이 끝난 뒤 다시 시작한다.
TEST(Audio_DeviceSuspend_ThreadOrder) {
    SystemAllocator allocator;
    SwapFakeState state;
    UniquePtr<AudioOutputDevice> device =
        OpenWithFake(state, ChannelLayout::Stereo, AudioRenderMode::Thread, allocator);
    platform::ManualResetEvent gate;
    platform::ManualResetEvent started;
    const auto finish = [&device]() noexcept {
        AudioDeviceSwapStatus status = AudioDeviceSwapStatus::InProgress;
        for (uint32 spin = 0; spin < SpinLimit && status == AudioDeviceSwapStatus::InProgress;
             ++spin) {
            status = device->PollSwap();
            platform::YieldThread();
        }

        return status;
    };

    // 교체가 Stop에서 막힌 동안 멈춤을 요청했다가 취소한다.
    state.count = 0;
    state.stopGate = &gate;
    state.started = &started;
    REQUIRE(device->RequestSwap(AudioDeviceId{}, AudioDeviceSwapReason::Requested));
    CHECK(!device->Suspend(0) && device->IsSuspended());
    device->Resume();
    CHECK(!device->IsSuspended());
    gate.Signal();
    CHECK(finish() == AudioDeviceSwapStatus::Succeeded);
    CHECK(state.count == 4 && state.calls[3] == 'S');

    // 멈춤이 끝나기를 기다린다.
    CHECK(device->Suspend(GateTimeoutMs) && !state.running);
    started.Reset();
    device->Resume();
    REQUIRE(started.Wait(GateTimeoutMs) == platform::WaitResult::Signaled);
    CHECK(finish() == AudioDeviceSwapStatus::Succeeded && state.running);
    CHECK(state.count == 6);

    // 멈춘 채 닫는다.
    CHECK(device->Suspend(GateTimeoutMs));
    device->Close();
}

} // namespace audio_device_swap_tests_file
