#include "AudioEngineTestSupport.h"

#include <Audio/AudioPlatformData.h>
#include <AudioAssets/SoundCategoryChain.h>
#include <AudioAssets/SoundStreamData.h>
#include <AudioTools/AudioEncoder.h>
#include <AudioTools/AudioPlatformDataWriter.h>
#include <Base/Endian.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Math/MathUtility.h>
#include <EngineAudio/AudioAttenuation.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <EngineAudio/AudioSpatialization.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// AU9a1 엔진 다채널 시험이다(Docs/Design/AudioSystem 3.50절): audio.output.channels 강제 레이아웃,
// 잘못된 값의 장치 기본 대체, Null 장치 마스크로 레이아웃 고르기, 분류 center 전용, 다채널 사운드의
// 공간화 무시(감쇠는 받음).
using namespace rocks;
namespace audio_multichannel_engine_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr float SourceValue = 0.2f;
constexpr float DirectLevel = 0.1f;
constexpr float Tolerance = 1.0e-4f;
constexpr uint32 StartFrames = 6;
constexpr uint32 SampleFrame = 100;
constexpr uint32 Surround51Channels = 6;
constexpr uint64 CenterCategoryKey = 0x5101;
constexpr uint32 Surround71Channels = 8;
constexpr float CaptureSeconds = 0.0625f;
constexpr uint64 MaxWavBytes = 1u << 20;
constexpr usize ExtensibleHeaderBytes = 80;
constexpr const char* WideCapturePath = "AudioMultichannelCapture.wav";

bool Near(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= Tolerance;
}

// 한 프레임을 캡처해 frame SampleFrame의 칸 값을 돌려준다.
bool CaptureFrame(AudioEngine& fixture, uint32 channels, float* out) noexcept {
    Array<float> buffer(fixture.allocator);
    if (!buffer.TryResize(static_cast<usize>(PumpFrames) * channels)) {
        return false;
    }

    fixture.audio->Device()->NullOutput()->CaptureTo(Span<float>(buffer.Data(), buffer.Size()));
    if (!fixture.Frame()) {
        return false;
    }

    for (uint32 channel = 0; channel < channels; ++channel) {
        out[channel] = buffer[static_cast<usize>(SampleFrame) * channels + channel];
    }

    return true;
}

SoundCategoryChainRef CenterChain(Allocator& allocator) noexcept {
    auto made = SharedPtr<SoundCategoryChain>::TryMake(allocator);
    if (!made) {
        return {};
    }

    SoundCategoryChain& chain = *made.Value().Get();
    SoundCategoryLink& link = chain.links[chain.depth++];
    link.key = CenterCategoryKey;
    link.properties.centerChannelOnly = true;
    return made.Value();
}

// 칸 c가 levels[c]인 상수 다채널 PCM이다.
SharedPtr<const SoundPcm> MakeWidePcm(Allocator& allocator, uint32 channels,
                                      const float* levels) noexcept {
    auto pcm = SoundPcm::TryAllocate(allocator, channels, TestRate, TestRate);
    if (!pcm) {
        return {};
    }

    for (uint32 channel = 0; channel < channels; ++channel) {
        for (float& sample : pcm.Value()->MutableChannel(channel)) {
            sample = levels[channel];
        }
    }

    return SharedPtr<const SoundPcm>(Move(pcm.Value()));
}

// 칸 c가 levels[c]인 PCM16 스트림 데이터다(상주 — 스트림 링으로 재생, 3.40절).
SharedPtr<const SoundStreamData> MakeWideStream(Allocator& allocator, uint32 channels,
                                                const float* levels) noexcept {
    Array<float> samples(allocator);
    if (!samples.TryResize(static_cast<usize>(channels) * TestRate)) {
        return {};
    }

    audio::PlanarConstView view;
    view.channelCount = channels;
    view.frameCount = TestRate;
    for (uint32 channel = 0; channel < channels; ++channel) {
        float* data = samples.Data() + static_cast<usize>(channel) * TestRate;
        for (uint32 frame = 0; frame < TestRate; ++frame) {
            data[frame] = levels[channel];
        }

        view.channels[channel] = data;
    }

    audio::Pcm16AudioEncoder encoder;
    audio::EncodedAudio encoded(allocator);
    Array<uint8> bytes(allocator);
    if (!encoder.Encode(view, TestRate, audio::DefaultAudioChannelMask(channels), {}, encoded) ||
        !audio::WriteAudioPlatformData(encoded, audio::AudioPlatformDataOptions{}, bytes)) {
        return {};
    }

    auto made = SoundStreamData::TryCreate(allocator, bytes.View());
    return made ? SharedPtr<const SoundStreamData>(Move(made.Value()))
                : SharedPtr<const SoundStreamData>{};
}

SoundSourceRef StreamSound(Allocator& allocator, const SharedPtr<const SoundStreamData>& data,
                           bool looping) noexcept {
    SoundPlayable playable;
    playable.stream = data;
    playable.looping = looping;
    auto made = SoundSourceRef::TryCreate(allocator, playable);
    return made ? made.Value() : SoundSourceRef{};
}

} // namespace

// audio.output.channels 6이면 Null 장치가 5.1이고 mono 2D는 FL·FR 0.1이다. center 전용 분류의
// mono는 FC에만 0.2다.
TEST(EngineAudio_MultichannelOutputChannelsSetting) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(
        context.AddAssignment(config::ConfigLayer::Session, "test", "audio.output.channels", "6"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    CHECK(fixture.audio->Device()->Info().format.layout == audio::ChannelLayout::Surround51);
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(fixture.allocator, SourceValue, TestRate);
    auto plain = fixture.audio->Play2D(MakeSound(fixture.allocator, pcm, true));
    REQUIRE(plain);
    REQUIRE(fixture.Frames(StartFrames));
    float values[Surround51Channels] = {};
    REQUIRE(CaptureFrame(fixture, Surround51Channels, values));
    CHECK(Near(values[0], DirectLevel) && Near(values[1], DirectLevel));
    CHECK(Near(values[2], 0.0f) && Near(values[4], 0.0f) && Near(values[5], 0.0f));
    REQUIRE(fixture.audio->Stop(plain.Value()));
    REQUIRE(fixture.RunUntilIdle());

    PlayOptions options;
    options.category = CenterChain(fixture.allocator);
    REQUIRE(fixture.audio->Play2D(MakeSound(fixture.allocator, pcm, true), Move(options)));
    REQUIRE(fixture.Frames(StartFrames));
    REQUIRE(CaptureFrame(fixture, Surround51Channels, values));
    CHECK(Near(values[2], SourceValue));
    CHECK(Near(values[0], 0.0f) && Near(values[1], 0.0f));
}

// 1·2·4·6·8이 아닌 값은 Warning을 남기고 장치 기본이다(Null은 Stereo).
TEST(EngineAudio_MultichannelInvalidOutputChannels) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(
        context.AddAssignment(config::ConfigLayer::Session, "test", "audio.output.channels", "3"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    CHECK(fixture.audio->Device()->Info().format.layout == audio::ChannelLayout::Stereo);
}

// 장치 기본(설정 없음 — 0): Null 장치가 back 5.1 마스크를 돌려주면 5.1을 고르고 장치 칸이 6이다.
TEST(EngineAudio_MultichannelDeviceMask) {
    AudioEngineHostOptions options = DeterministicOptions(true);
    options.nullDeviceChannels = Surround51Channels;
    const audio::AudioChannel back51[] = {
        audio::AudioChannel::FrontLeft,   audio::AudioChannel::FrontRight,
        audio::AudioChannel::FrontCenter, audio::AudioChannel::LowFrequency,
        audio::AudioChannel::BackLeft,    audio::AudioChannel::BackRight};
    for (uint32 index = 0; index < Surround51Channels; ++index) {
        options.nullDevicePositions[index] = back51[index];
    }

    AudioEngine fixture(options);
    REQUIRE(fixture.initialized);
    CHECK(fixture.audio->Device()->Info().format.layout == audio::ChannelLayout::Surround51);
    CHECK(fixture.audio->Device()->Info().format.deviceChannels == Surround51Channels);
}

// 다채널 사운드는 방향을 받지 않고(UE IsUsing3DPanning) 거리 감쇠만 받는다.
TEST(EngineAudio_MultichannelIgnoresSpatialization) {
    SoundAttenuation attenuation;
    attenuation.distance.falloffDistance = 1000.0f;
    const SpatialParams wide = ComputeSpatialParams(attenuation, Surround51Channels, Vec3d(),
                                                    Quatd::Identity(), Vec3d(0.0, 500.0, 0.0));
    CHECK(!wide.azimuthPan);
    CHECK(wide.attenuationGain > 0.0f && wide.attenuationGain < 1.0f);
    const SpatialParams mono =
        ComputeSpatialParams(attenuation, 1, Vec3d(), Quatd::Identity(), Vec3d(0.0, 500.0, 0.0));
    CHECK(mono.azimuthPan);
    CHECK(Near(mono.attenuationGain, wide.attenuationGain));
}

// 위치 재생 다채널 사운드는 엔진이 방위각을 보내지 않으므로(공간화 무시 — 3.50.4절) 믹서의
// clampedParams가 오르지 않는다(리뷰 반영).
TEST(EngineAudio_MultichannelPositionedNoClamps) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const AudioSceneId scene = fixture.audio->RegisterScene();
    fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());
    const float levels[] = {0.1f, 0.1f, 0.05f, 0.0f, 0.02f, 0.02f};
    SoundPlayable playable;
    playable.pcm = MakeWidePcm(fixture.allocator, Surround51Channels, levels);
    playable.looping = true;
    SoundAttenuation attenuation;
    attenuation.distance.falloffDistance = 1000.0f;
    playable.attenuation = attenuation;
    auto sound = SoundSourceRef::TryCreate(fixture.allocator, playable);
    REQUIRE(sound);
    REQUIRE(fixture.audio->PlayAtInScene(scene, sound.Value(), Vec3d(0.0, 300.0, 0.0),
                                         Quatd::Identity()));
    REQUIRE(fixture.Frames(StartFrames * 2));
    CHECK(fixture.audio->ControlStats().activeVoices == 1);
    CHECK(fixture.audio->Device()->Mixer().CountersSnapshot().clampedParams == 0);
}

// 8채널 출력 캡처는 WAVE_FORMAT_EXTENSIBLE(마스크 0x63F, subformat IEEE float)이고 표준 순서(FL FR
// FC LFE BL BR SL SR)로 바꿔 쓴다(3.50.2절).
TEST(EngineAudio_MultichannelCaptureWav) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(
        context.AddAssignment(config::ConfigLayer::Session, "test", "audio.output.channels", "8"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->Device()->Info().format.layout == audio::ChannelLayout::Surround71);
    const float levels[] = {0.01f, 0.02f, 0.03f, 0.04f, 0.05f, 0.06f, 0.07f, 0.08f};
    REQUIRE(fixture.audio->Play2D(
        MakeSound(fixture.allocator, MakeWidePcm(fixture.allocator, 8, levels), true)));
    REQUIRE(fixture.Frames(StartFrames));
    REQUIRE(fixture.audio->StartOutputCapture(CaptureSeconds, WideCapturePath));
    for (uint32 frame = 0; frame < MaxTestFrames && fixture.audio->IsOutputCaptureActive();
         ++frame) {
        REQUIRE(fixture.Frame());
    }

    Array<uint8> bytes(fixture.allocator);
    bool existed = false;
    REQUIRE(ReadWholeFile(platform::PhysicalFileSystem(), StringView(WideCapturePath), MaxWavBytes,
                          bytes, existed));
    REQUIRE(existed && bytes.Size() > ExtensibleHeaderBytes);
    const uint8* header = bytes.Data();
    CHECK(LoadLittleEndian<uint32>(header + 16) == 40);
    CHECK(LoadLittleEndian<uint16>(header + 20) == 0xFFFE);
    CHECK(LoadLittleEndian<uint16>(header + 22) == Surround71Channels);
    CHECK(LoadLittleEndian<uint16>(header + 36) == 22);
    CHECK(LoadLittleEndian<uint32>(header + 40) == 0x63F);
    CHECK(LoadLittleEndian<uint32>(header + 44) == 3);
    CHECK(header[50] == 0x10 && header[52] == 0x80 && header[55] == 0xAA && header[59] == 0x71);
    CHECK(header[60] == 'f' && header[72] == 'd');
    // 첫 frame: 파일 칸 4·5 = 내부 BL·BR(0.07·0.08), 칸 6·7 = SL·SR(0.05·0.06).
    const auto sample = [&](uint32 channel) noexcept {
        return platform::BitCast<float>(
            LoadLittleEndian<uint32>(header + ExtensibleHeaderBytes + channel * sizeof(float)));
    };
    CHECK(Near(sample(0), 0.01f) && Near(sample(2), 0.03f));
    CHECK(Near(sample(4), 0.07f) && Near(sample(5), 0.08f));
    CHECK(Near(sample(6), 0.05f) && Near(sample(7), 0.06f));
    (void)platform::PhysicalFileSystem().Delete(WideCapturePath,
                                                StringView(WideCapturePath).ByteCount());
}

// 다채널 스트림(3.50.7절 AU9a2): 6채널 PCM16 스트림은 넓은 풀 슬롯 하나로 5.1 출력에 그대로 난다.
TEST(EngineAudio_MultichannelStreamWidePool) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(
        context.AddAssignment(config::ConfigLayer::Session, "test", "audio.output.channels", "6"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    const float levels[] = {0.1f, 0.2f, 0.05f, 0.03f, 0.04f, 0.06f};
    const SharedPtr<const SoundStreamData> data =
        MakeWideStream(fixture.allocator, Surround51Channels, levels);
    REQUIRE(data);
    REQUIRE(fixture.audio->Play2D(StreamSound(fixture.allocator, data, true)));
    REQUIRE(fixture.Frames(StartFrames * 2));
    const AudioControlStats stats = fixture.audio->ControlStats();
    CHECK(stats.activeStreams == 1 && stats.activeWideStreams == 1);
    float values[Surround51Channels] = {};
    REQUIRE(CaptureFrame(fixture, Surround51Channels, values));
    for (uint32 channel = 0; channel < Surround51Channels; ++channel) {
        CHECK(Near(values[channel], levels[channel]));
    }
}

// 넓은 풀이 없으면(audio.stream.widestreams 0) 다채널 스트림 one-shot은 VoiceLimit이고
// wideStreamSlotRejects가 오른다. 좁은 풀의 정지 중 스트림 voice는 끊지 않는다(다른 풀 — 교차 검증
// 반영, headroomCuts 0).
TEST(EngineAudio_MultichannelStreamWidePoolEmpty) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "audio.stream.widestreams",
                                  "0"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    const float mono[] = {0.05f};
    const SharedPtr<const SoundStreamData> narrow = MakeWideStream(fixture.allocator, 1, mono);
    REQUIRE(narrow);
    auto fading = fixture.audio->Play2D(StreamSound(fixture.allocator, narrow, true));
    REQUIRE(fading);
    REQUIRE(fixture.Frames(StartFrames));
    REQUIRE(fixture.audio->Stop(fading.Value(), TestRate * 10));
    REQUIRE(fixture.Frames(1));

    const float levels[] = {0.1f, 0.2f, 0.05f, 0.03f, 0.04f, 0.06f};
    const SharedPtr<const SoundStreamData> wide =
        MakeWideStream(fixture.allocator, Surround51Channels, levels);
    REQUIRE(wide);
    EventLog log(fixture.allocator);
    PlayOptions options;
    options.onEvent = log.Callback(fixture.allocator);
    REQUIRE(fixture.audio->Play2D(StreamSound(fixture.allocator, wide, false), Move(options)));
    REQUIRE(fixture.Frames(3));
    bool limited = false;
    for (const PlaybackEvent& event : log.events) {
        limited = limited || (event.kind == PlaybackEventKind::Ended &&
                              event.reason == PlaybackEndReason::VoiceLimit);
    }

    CHECK(limited);
    const AudioControlStats stats = fixture.audio->ControlStats();
    CHECK(stats.wideStreamSlotRejects >= 1);
    CHECK(stats.headroomCuts == 0);
}

// 같은 풀 끊기(교차 검증 반영): 넓은 풀이 하나뿐이고 그 슬롯의 voice가 긴 정지 fade 중이면 새
// 다채널 재생이 그 voice를 짧게 끊어(headroomCuts) 다음 묶음에 시작한다.
TEST(EngineAudio_MultichannelStreamWidePoolCut) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "audio.stream.widestreams",
                                  "1"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    const float levels[] = {0.1f, 0.2f, 0.05f, 0.03f, 0.04f, 0.06f};
    const SharedPtr<const SoundStreamData> wide =
        MakeWideStream(fixture.allocator, Surround51Channels, levels);
    REQUIRE(wide);
    auto fading = fixture.audio->Play2D(StreamSound(fixture.allocator, wide, true));
    REQUIRE(fading);
    REQUIRE(fixture.Frames(StartFrames));
    REQUIRE(fixture.audio->Stop(fading.Value(), TestRate * 10));
    REQUIRE(fixture.Frames(1));
    EventLog log(fixture.allocator);
    PlayOptions options;
    options.onEvent = log.Callback(fixture.allocator);
    REQUIRE(fixture.audio->Play2D(StreamSound(fixture.allocator, wide, true), Move(options)));
    bool started = false;
    for (uint32 frame = 0; frame < MaxTestFrames && !started; ++frame) {
        REQUIRE(fixture.Frame());
        started = log.Count(PlaybackEventKind::Started) == 1;
    }

    CHECK(started);
    CHECK(fixture.audio->ControlStats().headroomCuts >= 1);
    CHECK(log.Count(PlaybackEventKind::Ended) == 0);
}

// 빌려 쓰지 않음: 좁은 풀이 차면 넓은 풀이 비어 있어도 2채널 이하 스트림 one-shot은 VoiceLimit다.
TEST(EngineAudio_MultichannelNarrowPoolNoBorrow) {
    AudioEngineHostOptions options = DeterministicOptions(true);
    options.streamSlots = 1;
    AudioEngine fixture(options);
    REQUIRE(fixture.initialized);
    const float mono[] = {0.05f};
    const SharedPtr<const SoundStreamData> narrow = MakeWideStream(fixture.allocator, 1, mono);
    REQUIRE(narrow);
    REQUIRE(fixture.audio->Play2D(StreamSound(fixture.allocator, narrow, true)));
    REQUIRE(fixture.Frames(2));
    EventLog log(fixture.allocator);
    PlayOptions second;
    second.onEvent = log.Callback(fixture.allocator);
    REQUIRE(fixture.audio->Play2D(StreamSound(fixture.allocator, narrow, false), Move(second)));
    REQUIRE(fixture.Frames(3));
    bool limited = false;
    for (const PlaybackEvent& event : log.events) {
        limited = limited || (event.kind == PlaybackEventKind::Ended &&
                              event.reason == PlaybackEndReason::VoiceLimit);
    }

    CHECK(limited);
    const AudioControlStats stats = fixture.audio->ControlStats();
    CHECK(stats.activeWideStreams == 0 && stats.wideStreamSlotRejects == 0);
    CHECK(stats.streamSlotRejects >= 1);
}

} // namespace audio_multichannel_engine_tests_file
