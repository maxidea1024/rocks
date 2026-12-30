#include "../Private/AudioEngineSettingsInternal.h"
#include "AudioEngineTestSupport.h"

#include <Audio/AudioStreamService.h>
#include <Base/InitializerList.h>
#include <Config/ConsoleSettings.h>
#include <Config/DeviceProfileSettings.generated.h>
#include <Config/DeviceProfiles.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <HostConfig/HostSettings.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// AU9c 품질 프로필 시험이다(Docs/Design/AudioSystem 3.50.9절): 실효 voice 상한 식(UE
// GetMaxChannels와 같은 버림·자르기), 실행 중 audio.voices.scale을 낮추면 상한 밖 one-shot은
// VoiceLimit로 끝나고 loop는 voice 없이 남았다가 올리면 다시 실현되며 always-play는 남는지,
// quality.audio 등급이 scale을 펼치고 콘솔 직접 값이 이기는지, 기기 프로필의 메모리 등급 값이
// 오디오 부팅 변수에 들어가고 GPU 특성으로 뒤늦게 골라진 프로필의 부팅 값은 무시되는지 본다.
using namespace rocks;
namespace audio_voice_quality_engine_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr uint32 DefaultVoiceLimit = 32;
// 상한을 채우는 재생 구성이다(합 32 = audio.voices.max 기본).
constexpr uint32 AlwaysPlayShots = 8;
constexpr uint32 QualityLoops = 12;
constexpr uint32 QualityShots = 12;
// 낮춘 배율의 상한(32 × 0.5)과 그때 voice 없이 남는 loop 수(16 − 8 always-play = 8 loop 자리)다.
constexpr uint32 HalfVoiceLimit = 16;
constexpr uint32 VoicelessLoopsAtHalf = QualityLoops - (HalfVoiceLimit - AlwaysPlayShots);
// 원본 길이다(시험 프레임 안에 끝나지 않게 4 s).
constexpr uint32 SourceFrames = TestRate * 4;
// loop W(10)가 one-shot W(1)보다 높고, always-play는 낮은 우선순위라도 앞이다.
constexpr float LoopPriority = 10.0f;
constexpr float AlwaysPlayPriority = 0.1f;
// 배율을 바꾼 뒤 결과가 게임에 닿기까지의 프레임 수다(묶음 → 배정 → 다음 묶음 수거 → 전달).
constexpr uint32 SettleFrames = 4;
// 배율을 내리고 올리기를 되풀이하는 횟수다(hysteresis 없음 — 매번 같은 결과).
constexpr uint32 ToggleCycles = 3;

SoundSourceRef MakeWeighted(Allocator& allocator, const SharedPtr<const SoundPcm>& pcm,
                            bool looping, float priority) noexcept {
    SoundPlayable playable;
    playable.pcm = pcm;
    playable.looping = looping;
    playable.priority = priority;
    auto made = SoundSourceRef::TryCreate(allocator, playable);
    return made ? made.Value() : SoundSourceRef{};
}

PlaybackEndReason EndOf(const EventLog& log, PlaybackHandle handle) noexcept {
    for (const PlaybackEvent& event : log.events) {
        if (event.handle == handle && event.kind == PlaybackEventKind::Ended) {
            return event.reason;
        }
    }

    return PlaybackEndReason::None;
}

struct Transcript final : config::ConsoleSink {
    explicit Transcript(Allocator& allocator) noexcept : text(allocator) {
    }

    Result<void> Write(StringView value) noexcept override {
        return text.TryAppend(value);
    }

    String text;
};

// 설정 문맥을 시작까지 준비한다(audio 설정 등록 → Sync → 시작 완료).
void StartSettings(config::ConfigContext& context) noexcept {
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
}

// 콘솔 한 줄을 실행하고 다음 Sync(엔진 프레임)에 반영한다.
void Console(AudioEngine& fixture, config::ConfigContext& context, StringView line,
             uint32 frames = SettleFrames) noexcept {
    auto made = SharedPtr<Transcript>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(made);
    REQUIRE(context.ExecuteConsoleLine(line, made.Value()));
    REQUIRE(fixture.Frames(frames));
}

// 저장소 Engine/Config/DeviceProfiles.json5(배포 파일)을 읽는다.
bool ReadShippedProfiles(Allocator& allocator, Array<uint8>& out) noexcept {
    constexpr usize PathCapacity = 4096;
    constexpr uint64 MaxProfileBytes = 1024 * 1024;
    char engine[PathCapacity];
    auto found = FindEngineDirectory(Span<char>(engine, PathCapacity));
    if (!found) {
        return false;
    }

    StringBuilder<PathCapacity + 64> path(allocator);
    bool existed = false;
    return path.TryAppendFormat("{}/Config/DeviceProfiles.json5",
                                StringView(engine, found.Value())) &&
           ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxProfileBytes, out,
                         existed) &&
           existed;
}

} // namespace

// 식: count가 0보다 크면 count, 아니면 max에 scale을 곱해 버리고 [1, max]로 자른다.
TEST(EngineAudio_VoiceLimitFormula) {
    CHECK(ComputeEffectiveVoiceLimit(32, 0, 1.0f) == 32);
    CHECK(ComputeEffectiveVoiceLimit(24, 0, 0.75f) == 18);
    CHECK(ComputeEffectiveVoiceLimit(24, 0, 0.01f) == 1);
    CHECK(ComputeEffectiveVoiceLimit(32, 0, 0.0f) == 1);
    CHECK(ComputeEffectiveVoiceLimit(32, 16, 1.0f) == 16);
    CHECK(ComputeEffectiveVoiceLimit(32, 16, 0.5f) == 8);
    // count는 시작 상한을 늘리지 않는다.
    CHECK(ComputeEffectiveVoiceLimit(32, 64, 1.0f) == 32);
    // 범위 밖 scale은 [0, 1]로 자른다.
    CHECK(ComputeEffectiveVoiceLimit(32, 0, 2.0f) == 32);
    CHECK(ComputeEffectiveVoiceLimit(32, 0, -1.0f) == 1);
    CHECK(ComputeEffectiveVoiceLimit(0, 0, 1.0f) == 1);
}

// 실행 중 배율을 낮추면 상한 밖 순위가 빠진다: one-shot은 VoiceLimit로 끝나고, loop는 voice 없이
// 남으며, always-play는 남는다. 다시 올리면 loop가 voice를 되찾는다. 되풀이해도 같다.
TEST(EngineAudio_VoiceScaleLowersLimit) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    StartSettings(context);
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.Frame());
    CHECK(fixture.audio->ControlStats().effectiveVoiceLimit == DefaultVoiceLimit);

    const SharedPtr<const SoundPcm> silent = MakeConstantPcm(fixture.allocator, 0.0f, SourceFrames);
    const SoundSourceRef always =
        MakeWeighted(fixture.allocator, silent, false, AlwaysPlayPriority);
    const SoundSourceRef loop = MakeWeighted(fixture.allocator, silent, true, LoopPriority);
    const SoundSourceRef shot = MakeWeighted(fixture.allocator, silent, false, 1.0f);
    EventLog log(fixture.allocator);
    Array<PlaybackHandle> alwaysHandles(fixture.allocator);
    Array<PlaybackHandle> loopHandles(fixture.allocator);
    Array<PlaybackHandle> shotHandles(fixture.allocator);
    const auto play = [&](const SoundSourceRef& sound, bool alwaysPlay,
                          Array<PlaybackHandle>& out) noexcept {
        PlayOptions options;
        options.alwaysPlay = alwaysPlay;
        options.onEvent = log.Callback(fixture.allocator);
        auto played = fixture.audio->Play2D(sound, Move(options));
        REQUIRE(played);
        REQUIRE(out.TryPushBack(played.Value()));
    };

    for (uint32 index = 0; index < AlwaysPlayShots; ++index) {
        play(always, true, alwaysHandles);
    }

    for (uint32 index = 0; index < QualityLoops; ++index) {
        play(loop, false, loopHandles);
    }

    for (uint32 index = 0; index < QualityShots; ++index) {
        play(shot, false, shotHandles);
    }

    REQUIRE(fixture.Frames(SettleFrames));
    REQUIRE(fixture.audio->ControlStats().activeVoices == DefaultVoiceLimit);

    for (uint32 cycle = 0; cycle < ToggleCycles; ++cycle) {
        Console(fixture, context, "audio.voices.scale 0.5");
        AudioControlStats stats = fixture.audio->ControlStats();
        CHECK(stats.effectiveVoiceLimit == HalfVoiceLimit);
        CHECK(stats.activeVoices == HalfVoiceLimit);
        CHECK(stats.voicelessPlaybacks == VoicelessLoopsAtHalf);
        // 매번 같은 loop(가장 늦게 수락한 것)가 voice를 잃는다: 상태는 그대로 Playing이다.
        for (const PlaybackHandle handle : loopHandles) {
            CHECK(fixture.audio->Status(handle) == PlaybackStatus::Playing);
        }

        for (const PlaybackHandle handle : alwaysHandles) {
            CHECK(fixture.audio->Status(handle) == PlaybackStatus::Playing);
        }

        if (cycle == 0) {
            for (const PlaybackHandle handle : shotHandles) {
                CHECK(EndOf(log, handle) == PlaybackEndReason::VoiceLimit);
            }
        }

        Console(fixture, context, "audio.voices.scale 1");
        stats = fixture.audio->ControlStats();
        CHECK(stats.effectiveVoiceLimit == DefaultVoiceLimit);
        // 끝난 one-shot은 돌아오지 않는다: always-play + loop 전부다.
        CHECK(stats.activeVoices == AlwaysPlayShots + QualityLoops);
        CHECK(stats.voicelessPlaybacks == 0);
        // 빠졌다 돌아온 voice와 fade 중 voice가 믹서 voice 풀(상한 × 여유 배수)을 넘지 않았다.
        CHECK(stats.activeVoices + stats.stoppingVoices <=
              DefaultVoiceLimit * MixerVoiceHeadroomFactor);
    }

    // count는 max를 대신하고 scale과 곱한다.
    Console(fixture, context, "audio.voices.count 10");
    CHECK(fixture.audio->ControlStats().effectiveVoiceLimit == 10);
    CHECK(fixture.audio->ControlStats().activeVoices == 10);
    Console(fixture, context, "audio.voices.scale 0.5");
    CHECK(fixture.audio->ControlStats().effectiveVoiceLimit == 5);
}

// 상한을 fade 창 안에서 빠르게 내리고 올려도(32 ↔ 1, 한 프레임 간격) 실현 voice와 fade 중 voice의
// 합이 믹서 voice 풀(audio.voices.max × MixerVoiceHeadroomFactor)을 넘지 않는다. 풀 경계에서는 fade
// 중 voice를 끊어 자리를 낸다(3.50.7절 CutStoppingVoice). 끝에 상한을 되돌리면 loop가 모두
// 돌아온다.
TEST(EngineAudio_VoiceScaleRapidToggle) {
    constexpr uint32 RapidCycles = 6;
    // 한 프레임에 소비하는 출력 frame 수다(stop fade DefaultStopFadeFrames보다 훨씬 짧다).
    constexpr uint32 FadeOverlapPumpFrames = 64;
    constexpr uint32 MixerPool = DefaultVoiceLimit * MixerVoiceHeadroomFactor;
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    StartSettings(context);
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.Frame());
    const SharedPtr<const SoundPcm> silent = MakeConstantPcm(fixture.allocator, 0.0f, SourceFrames);
    const SoundSourceRef loop = MakeWeighted(fixture.allocator, silent, true, LoopPriority);
    for (uint32 index = 0; index < DefaultVoiceLimit; ++index) {
        REQUIRE(fixture.audio->Play2D(loop));
    }

    REQUIRE(fixture.Frames(SettleFrames));
    REQUIRE(fixture.audio->ControlStats().activeVoices == DefaultVoiceLimit);
    uint32 peak = 0;
    for (uint32 cycle = 0; cycle < RapidCycles; ++cycle) {
        for (const StringView line :
             {StringView("audio.voices.scale 0"), StringView("audio.voices.scale 1")}) {
            // 짧게 펌프해(stop fade 512 frame보다 짧다) fade가 여러 프레임에 걸치게 한다.
            auto made = SharedPtr<Transcript>::TryMake(fixture.allocator, fixture.allocator);
            REQUIRE(made);
            REQUIRE(context.ExecuteConsoleLine(line, made.Value()));
            REQUIRE(fixture.Frame(FadeOverlapPumpFrames));
            const AudioControlStats stats = fixture.audio->ControlStats();
            const uint32 used = stats.activeVoices + stats.stoppingVoices;
            CHECK(used <= MixerPool);
            peak = used > peak ? used : peak;
        }
    }

    // fade 창 안에서 되풀이했으므로 fade 중 voice가 실제로 겹쳤다.
    CHECK(peak > DefaultVoiceLimit);
    REQUIRE(fixture.Frames(SettleFrames));
    const AudioControlStats settled = fixture.audio->ControlStats();
    CHECK(settled.effectiveVoiceLimit == DefaultVoiceLimit);
    CHECK(settled.activeVoices == DefaultVoiceLimit && settled.voicelessPlaybacks == 0);
}

// 배포 Engine/Config/DeviceProfiles.json5: 세 플랫폼 프로필의 메모리 등급 Small·Tiny는 넓은 스트림
// 풀 4·청크 캐시 32768 KB, Medium·Large는 기본(16·65536)이다.
TEST(EngineAudio_ShippedDeviceProfilesAudioValues) {
    struct Bucket {
        double memoryMiB;
        int32 wideStreams;
        int32 cacheKilobytes;
    };

    constexpr int32 LowWideStreams = 4;
    constexpr int32 LowCacheKilobytes = 32768;
    constexpr Bucket Buckets[] = {
        {16384.0, int32{audio::DefaultWideStreams}, DefaultStreamCacheKilobytes},
        {8192.0, int32{audio::DefaultWideStreams}, DefaultStreamCacheKilobytes},
        {4096.0, LowWideStreams, LowCacheKilobytes},
        {1024.0, LowWideStreams, LowCacheKilobytes}};
    constexpr StringView Platforms[] = {"Windows", "Mac", "Android"};
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    REQUIRE(ReadShippedProfiles(allocator, bytes));
    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    for (const StringView platform : Platforms) {
        for (const Bucket& bucket : Buckets) {
            config::ConfigContextOptions options;
            options.mode = config::ConfigMode::Standard;
            options.platform = platform;
            test::config::ConfigFixture settings(test::config::DevelopmentRules(options));
            config::ConfigContext& context = settings.Context();
            REQUIRE(config::RegisterDeviceProfileSettings(context));
            REQUIRE(RegisterEngineAudioSettings(context));
            REQUIRE(context.AddLayerText(config::ConfigLayer::Engine, "DeviceProfiles.json5",
                                         "DeviceProfiles", "Engine/Config/DeviceProfiles.json5",
                                         text));
            REQUIRE(context.Sync());
            config::DeviceTraits traits(allocator);
            REQUIRE(traits.SetText(config::DeviceTraitNames::Platform, platform));
            REQUIRE(traits.SetNumber(config::DeviceTraitNames::SystemMemoryMiB, bucket.memoryMiB));
            config::DeviceProfileSelection selected(allocator);
            REQUIRE(config::ApplyDeviceProfile(context, {}, traits, selected));
            REQUIRE(context.Sync());
            REQUIRE(context.CompleteStartup());
            CHECK(selected.profile.View() == platform);
            CHECK(engine_audio_detail::StreamWideStreamsVar.Get() == bucket.wideStreams);
            CHECK(engine_audio_detail::StreamCacheKilobytesVar.Get() == bucket.cacheKilobytes);
            CHECK(engine_audio_detail::MaxVoicesVar.Get() == int32{DefaultVoiceLimit});
        }
    }
}

// 품질 묶음: quality.audio 등급이 audio.voices.scale을 펼치고(0 → 0.5, 1 → 0.75), 콘솔에 직접 정한
// scale이 묶음보다 강하다.
TEST(EngineAudio_QualityGroupScalesVoices) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "quality.audio", "0"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    CHECK(engine_audio_detail::AudioQualityGroup.Get() == 0);
    CHECK(engine_audio_detail::VoicesScaleVar.Get() == 0.5f);
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(fixture.audio->ControlStats().effectiveVoiceLimit == DefaultVoiceLimit / 2);

    Console(fixture, context, "quality.audio 1");
    CHECK(fixture.audio->ControlStats().effectiveVoiceLimit == DefaultVoiceLimit * 3 / 4);

    // 직접 값이 묶음 펼침(Quality 층)보다 강하다: 등급을 바꿔도 그대로다.
    Console(fixture, context, "audio.voices.scale 0.25");
    CHECK(fixture.audio->ControlStats().effectiveVoiceLimit == DefaultVoiceLimit / 4);
    Console(fixture, context, "quality.audio 3");
    CHECK(fixture.audio->ControlStats().effectiveVoiceLimit == DefaultVoiceLimit / 4);
}

// 기기 프로필: 시작 전에 고른 플랫폼 프로필의 메모리 등급 값이 오디오 부팅 변수에 들어간다. 시작
// 뒤 GPU 특성으로 골라진 프로필의 오디오 부팅 값은 지금 값을 두고 BootValueIgnored만 남긴다.
TEST(EngineAudio_DeviceProfileAudioBootValues) {
    // 봉인 모드는 선택 규칙을 쓰지 않으므로 Standard다.
    config::ConfigContextOptions options;
    options.mode = config::ConfigMode::Standard;
    options.platform = "Windows";
    test::config::ConfigFixture settings(test::config::DevelopmentRules(options));
    config::ConfigContext& context = settings.Context();
    REQUIRE(config::RegisterDeviceProfileSettings(context));
    REQUIRE(RegisterEngineAudioSettings(context));
    // 엔진 기본 DeviceProfiles.json5의 Windows 프로필과 같은 메모리 등급 값 + GPU 특성 프로필이다.
    REQUIRE(context.AddLayerText(config::ConfigLayer::Engine, "DeviceProfiles.json5",
                                 "DeviceProfiles", "engine/DeviceProfiles.json5",
                                 R"({"DeviceProfiles": {
  "memoryBuckets": [{"name": "Large", "minimumMiB": 16384}, {"name": "Medium", "minimumMiB": 8192},
                    {"name": "Small", "minimumMiB": 4096}, {"name": "Tiny", "minimumMiB": 0}],
  "profiles": {
    "Windows": {"platforms": ["Windows"],
                "memoryValues": {"Small": {"values": {"audio.stream.widestreams": "4",
                                                     "audio.stream.cachekb": "32768"}}}},
    "Windows_BigGpu": {"parent": "Windows", "platforms": ["Windows"], "matchPriority": 5,
                       "match": [{"trait": "gpu.memory_mib", "atLeast": 4096}],
                       "values": {"audio.voices.max": "8"}}}}})"));
    REQUIRE(context.Sync());
    SystemAllocator allocator;
    config::DeviceTraits traits(allocator);
    REQUIRE(traits.SetText(config::DeviceTraitNames::Platform, "Windows"));
    REQUIRE(traits.SetNumber(config::DeviceTraitNames::SystemMemoryMiB, 4096));
    config::DeviceProfileSelection selected(allocator);
    REQUIRE(config::ApplyDeviceProfile(context, {}, traits, selected));
    REQUIRE(context.Sync());
    CHECK(selected.profile.View() == "Windows" && selected.memoryBucket.View() == "Small");
    REQUIRE(context.CompleteStartup());
    CHECK(engine_audio_detail::StreamWideStreamsVar.Get() == 4);
    CHECK(engine_audio_detail::StreamCacheKilobytesVar.Get() == 32768);
    CHECK(engine_audio_detail::MaxVoicesVar.Get() == int32{DefaultVoiceLimit});

    // 장치를 만든 뒤 GPU 특성이 더해져 다른 프로필이 골라진다.
    REQUIRE(traits.SetNumber(config::DeviceTraitNames::GpuMemoryMiB, 8192));
    config::DeviceProfileSelection later(allocator);
    REQUIRE(config::ApplyDeviceProfile(context, {}, traits, later));
    REQUIRE(context.Sync());
    CHECK(later.profile.View() == "Windows_BigGpu");
    CHECK(engine_audio_detail::MaxVoicesVar.Get() == int32{DefaultVoiceLimit});
    usize ignored = 0;
    for (usize index = 0; index < context.Diagnostics().Count(); ++index) {
        const config::ConfigDiagnostic item = context.Diagnostics().Get(index);
        ignored += item.code == config::ConfigDiagnosticCode::BootValueIgnored &&
                           item.path == "audio.voices.max"
                       ? 1
                       : 0;
    }

    CHECK(ignored == 1);
}

} // namespace audio_voice_quality_engine_tests_file
