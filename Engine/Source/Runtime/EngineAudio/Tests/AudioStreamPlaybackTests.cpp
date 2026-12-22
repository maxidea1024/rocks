#include "AudioEngineTestSupport.h"
#include "SoundPayloadTestSupport.h"

#include <Audio/AudioDecoder.h>
#include <Audio/AudioPlatformData.h>
#include <Audio/AudioStreamService.h>
#include <AudioAssets/SoundStreamData.h>
#include <AudioAssets/SoundSubtitles.h>
#include <AudioTools/AudioEncoder.h>
#include <AudioTools/AudioPlatformDataWriter.h>
#include <AudioTools/OpusAudioEncoder.h>
#include <EngineAudio/AudioBeatClock.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Atomics.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// AU6a3 엔진 스트리밍 재생 시험이다(Docs/Design/AudioSystem 3.40.3·3.40.4절): 스트림 재생이 같은
// 데이터를 통째로 푼 PCM 재생과 같은 출력을 낸다(2D·공간, 시작 시각·끝 사유·굶음 없음), Thread
// 디코드 서비스(두 단계 회수)도 Inline과 같다, 재생을 100번 다시 열어도 할당이 늘지 않는다(슬롯·링
// 재사용), 슬롯이 다 차면 VoiceLimit·streamSlotRejects, 재생 중 엔진 종료가 막히지 않는다. 렌더는
// Manual, Null은 Manual이다. Thread 방식은 FlushControl·서비스 Flush gate로만 순서를 만든다(시간
// 대기 없음).
using namespace rocks;
namespace audio_stream_playback_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr double TwoPi = 6.283185307179586;
constexpr double ToneAmplitude = 0.3;
// 청크를 여러 개로 나누는 목표 byte다.
constexpr uint32 SmallChunkBytes = 4096;
// 시험 프레임 상한(1–2초 clip을 끝까지 낸다).
constexpr uint32 MaxStreamFrames = 400;
// 공간 재생 위치(cm)다: 기본 감쇠 inner 반경 400 cm 안, 오른쪽.
constexpr double SpatialOffset = 300.0;

// 살아 있는 할당 수·그 최대값·가장 큰 요청 byte를 세는 래퍼다(엔진 쪽 스레드가 쓸 수 있어 원자
// 연산이다).
class CountingAllocator final : public Allocator {
public:
    explicit CountingAllocator(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        auto made = allocator_.Allocate(bytes, alignment, tag);
        if (made) {
            const int64 live =
                platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&live_, int64{1}) + 1;
            RaiseTo(&peak_, live);
            RaiseTo(&largest_, static_cast<int64>(bytes));
        }

        return made;
    }

    Result<void> Deallocate(void* address) noexcept override {
        if (address != nullptr) {
            (void)platform::AtomicFetchSub<platform::MemoryOrder::Relaxed>(&live_, int64{1});
        }

        return allocator_.Deallocate(address);
    }

    void TrimMemory() noexcept override {
        allocator_.TrimMemory();
    }

    void MarkThreadIdle() noexcept override {
        allocator_.MarkThreadIdle();
    }

    void MarkThreadActive() noexcept override {
        allocator_.MarkThreadActive();
    }

    int64 Live() const noexcept {
        return platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&live_);
    }

    int64 Peak() const noexcept {
        return platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&peak_);
    }

    int64 Largest() const noexcept {
        return platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&largest_);
    }

    // 가장 큰 요청 기록을 지운다(준비 할당 뒤 재생 구간만 본다).
    void ResetLargest() noexcept {
        platform::AtomicStore<platform::MemoryOrder::Relaxed>(&largest_, int64{0});
    }

private:
    static void RaiseTo(int64* target, int64 value) noexcept {
        int64 seen = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(target);
        while (seen < value &&
               !platform::AtomicCompareExchangeStrong<platform::MemoryOrder::Relaxed,
                                                      platform::MemoryOrder::Relaxed>(target, seen,
                                                                                      value)) {
        }
    }

    Allocator& allocator_;
    int64 live_ = 0;
    int64 peak_ = 0;
    int64 largest_ = 0;
};

// 엔진 묶음 시작 때 Opus 디코더가 표에 들어오게 디코더 등록부를 올린다(엔진보다 먼저 만들고 뒤에
// 지운다 — 3.37.1절).
class OpusRegistryScope {
public:
    OpusRegistryScope() noexcept {
        if (!test::ProcessModules().Services().Register(registry_).IsOk()) {
            platform::Fatal("Audio stream playback test registry was not registered");
        }
    }

    ~OpusRegistryScope() noexcept {
        (void)test::ProcessModules().Services().Unregister(registry_);
    }

    OpusRegistryScope(const OpusRegistryScope&) = delete;
    OpusRegistryScope& operator=(const OpusRegistryScope&) = delete;

private:
    audio::AudioDecoderRegistry registry_;
};

// mono Opus 플랫폼 데이터(순음) byte다.
Array<uint8> MakeStreamBytes(Allocator& allocator, uint32 frames) noexcept {
    Array<float> samples(allocator);
    if (!samples.TryResize(frames)) {
        platform::Fatal("Audio stream playback test signal allocation failed");
    }

    for (uint32 frame = 0; frame < frames; ++frame) {
        samples[frame] = static_cast<float>(
            ToneAmplitude * math::Sin(TwoPi * 440.0 * frame / audio::OpusPlatformSampleRate));
    }

    audio::PlanarConstView view;
    view.channelCount = 1;
    view.frameCount = frames;
    view.channels[0] = samples.Data();
    audio::OpusAudioEncoder encoder(allocator);
    audio::EncodedAudio encoded(allocator);
    Array<uint8> bytes(allocator);
    audio::AudioPlatformDataOptions options;
    options.targetChunkBytes = SmallChunkBytes;
    if (!encoder.Encode(view, audio::OpusPlatformSampleRate, audio::DefaultAudioChannelMask(1), {},
                        encoded) ||
        !audio::WriteAudioPlatformData(encoded, options, bytes)) {
        platform::Fatal("Audio stream playback test encode failed");
    }

    return bytes;
}

// 그 스트림 데이터다(상주 — 플랫폼 데이터 전체).
SharedPtr<const SoundStreamData> MakeStreamData(Allocator& allocator, uint32 frames) noexcept {
    const Array<uint8> bytes = MakeStreamBytes(allocator, frames);
    auto made = SoundStreamData::TryCreate(allocator, bytes.View());
    if (!made) {
        platform::Fatal("Audio stream playback test stream data was rejected");
    }

    return SharedPtr<const SoundStreamData>(Move(made.Value()));
}

// 같은 데이터를 통째로 푼 PCM이다.
SharedPtr<const SoundPcm> DecodePcm(Allocator& allocator, const SoundStreamData& data,
                                    const audio::AudioDecoderTable& decoders) noexcept {
    audio::DecodedAudioPcm decoded(allocator);
    if (!audio::DecodeAudioPlatformData(data.View(), decoders, allocator, decoded)) {
        platform::Fatal("Audio stream playback test decode failed");
    }

    auto pcm = SoundPcm::TryAllocate(allocator, 1, static_cast<uint32>(decoded.FrameCount()),
                                     decoded.SampleRate());
    if (!pcm) {
        platform::Fatal("Audio stream playback test PCM allocation failed");
    }

    Span<float> target = pcm.Value()->MutableChannel(0);
    for (uint32 frame = 0; frame < target.Size(); ++frame) {
        target[frame] = decoded.Channel(0)[frame];
    }

    return SharedPtr<const SoundPcm>(Move(pcm.Value()));
}

SoundSourceRef StreamSound(Allocator& allocator, const SharedPtr<const SoundStreamData>& data,
                           bool looping = false,
                           const Optional<SoundAttenuation>& attenuation = {}) noexcept {
    SoundPlayable playable;
    playable.stream = data;
    playable.looping = looping;
    playable.attenuation = attenuation;
    auto made = SoundSourceRef::TryCreate(allocator, playable);
    return made ? made.Value() : SoundSourceRef{};
}

// 프레임 하나다. Thread 제어 방식이면 제어 묶음 처리와 디코드 서비스 채우기를 gate로 기다린 뒤
// 렌더한다(채운 링은 한 프레임 소비량보다 커서 렌더 중 굶지 않는다).
bool StepFrame(AudioEngine& fixture, AudioControlMode mode) noexcept {
    if (mode == AudioControlMode::Inline) {
        return fixture.Frame();
    }

    if (!fixture.engine.RunFrame()) {
        return false;
    }

    fixture.audio->FlushControl();
    if (!fixture.audio->StreamService()->Flush()) {
        return false;
    }

    PumpDevice(fixture.audio, PumpFrames);
    return true;
}

// 끝날 때까지(또는 상한까지) 프레임을 돈다.
bool RunUntilEnded(AudioEngine& fixture, AudioControlMode mode, const EventLog& log,
                   uint32 ended = 1) noexcept {
    for (uint32 frame = 0; frame < MaxStreamFrames; ++frame) {
        if (log.Count(PlaybackEventKind::Ended) >= ended) {
            return true;
        }

        if (!StepFrame(fixture, mode)) {
            return false;
        }
    }

    return log.Count(PlaybackEventKind::Ended) >= ended;
}

// voice·clip·스트림 슬롯이 모두 풀릴 때까지 돈다(Thread 서비스면 Cancel 뒤 반납을 Flush로 본다).
bool RunUntilStreamsIdle(AudioEngine& fixture,
                         AudioControlMode mode = AudioControlMode::Inline) noexcept {
    for (uint32 frame = 0; frame < MaxTestFrames; ++frame) {
        const AudioControlStats stats = fixture.audio->ControlStats();
        if (stats.activeVoices == 0 && stats.stoppingVoices == 0 && stats.voicelessPlaybacks == 0 &&
            stats.virtualPlaybacks == 0 && stats.releasingVoices == 0 &&
            stats.registeredClips == 0 && stats.activeStreams == 0) {
            return true;
        }

        if (!StepFrame(fixture, mode)) {
            return false;
        }
    }

    return false;
}

// 살아 있는 voice가 expectedVoices이고 분리·놓기·스트림 회수가 끝날 때까지 돈다(voice 없는 재생은
// 남는다).
bool RunUntilStreamsIdleExcept(AudioEngine& fixture, uint32 expectedVoices) noexcept {
    for (uint32 frame = 0; frame < MaxTestFrames; ++frame) {
        const AudioControlStats stats = fixture.audio->ControlStats();
        if (stats.activeVoices == expectedVoices && stats.stoppingVoices == 0 &&
            stats.releasingVoices == 0 && stats.activeStreams == 0) {
            return true;
        }

        if (!fixture.Frame()) {
            return false;
        }
    }

    return false;
}

// 한 번의 재생 결과다.
struct PlaybackRun {
    explicit PlaybackRun(Allocator& allocator) noexcept : capture(allocator), events(allocator) {
    }

    Array<float> capture;
    Array<PlaybackEvent> events;
};

// 1 s mono 순음을 스트림(stream=true) 또는 통째 PCM으로 끝까지 재생하고 출력·이벤트를 모은다.
// spatial이면 scene의 오른쪽 위치에서 감쇠 재생(UpdateSpatial 경로)이다.
void RunPlayback(AudioControlMode mode, bool stream, bool spatial, PlaybackRun& out) noexcept {
    constexpr uint32 Frames = audio::OpusPlatformSampleRate;
    OpusRegistryScope opus;
    AudioEngineHostOptions options = DeterministicOptions(true);
    options.controlMode = mode;
    AudioEngine fixture(options);
    REQUIRE(fixture.initialized && fixture.audio->Device() != nullptr);
    REQUIRE(fixture.audio->StreamService() != nullptr);
    CHECK((fixture.audio->StreamService()->Mode() == audio::AudioStreamServiceMode::Inline) ==
          (mode == AudioControlMode::Inline));
    REQUIRE(out.capture.TryResize(static_cast<usize>(MaxStreamFrames) * PumpFrames * 2));
    fixture.audio->Device()->NullOutput()->CaptureTo(
        Span<float>(out.capture.Data(), out.capture.Size()));
    const SharedPtr<const SoundStreamData> data = MakeStreamData(fixture.allocator, Frames);
    Optional<SoundAttenuation> attenuation;
    if (spatial) {
        attenuation = SoundAttenuation{};
    }

    SoundSourceRef sound;
    if (stream) {
        sound = StreamSound(fixture.allocator, data, false, attenuation);
        CHECK(!sound.Get()->pcm && sound.Get()->FrameCount() == Frames);
    } else {
        sound = MakeSound(fixture.allocator,
                          DecodePcm(fixture.allocator, *data, fixture.audio->DecoderTable()), false,
                          0, 0, attenuation);
    }

    REQUIRE(sound.IsValid());
    EventLog log(fixture.allocator);
    PlayOptions play;
    play.onEvent = log.Callback(fixture.allocator);
    if (spatial) {
        const AudioSceneId scene = fixture.audio->RegisterScene();
        REQUIRE(
            fixture.audio->PlayAtInScene(scene, sound, Vec3d(0.0, SpatialOffset, 0.0), Move(play)));
    } else {
        REQUIRE(fixture.audio->Play2D(sound, Move(play)));
    }

    REQUIRE(RunUntilEnded(fixture, mode, log));
    for (const PlaybackEvent& event : log.events) {
        CHECK(out.events.TryPushBack(event));
    }

    CHECK(fixture.audio->Device()->Mixer().CountersSnapshot().streamStarvedFrames == 0);
    REQUIRE(RunUntilStreamsIdle(fixture, mode));
    CHECK(fixture.audio->ControlStats().activeStreams == 0);
    CHECK(fixture.audio->StreamService()->AcquiredSlots() == 0);
}

// 두 실행의 이벤트(시작·끝 시각·사유)와 출력이 bit까지 같다. 출력에 소리가 있다.
void CheckSamePlayback(const PlaybackRun& left, const PlaybackRun& right) noexcept {
    REQUIRE(left.events.Size() == 2 && right.events.Size() == 2);
    CHECK(left.events[0].kind == PlaybackEventKind::Started &&
          left.events[1].reason == PlaybackEndReason::NaturalEnd);
    CHECK(left.events[0].mixFrame == right.events[0].mixFrame &&
          left.events[1].mixFrame == right.events[1].mixFrame);
    CHECK(left.events[1].reason == right.events[1].reason);
    bool same = left.capture.Size() == right.capture.Size();
    uint32 loud = 0;
    for (usize index = 0; same && index < left.capture.Size(); ++index) {
        same = left.capture[index] == right.capture[index];
        loud += math::Abs(left.capture[index]) > 0.01f ? 1u : 0u;
    }

    CHECK(same);
    // 1 s 순음이 한 채널 이상에서 대부분 들린다(공간 재생은 오른쪽만).
    CHECK(loud > audio::OpusPlatformSampleRate / 2);
}

} // namespace

// 스트림 재생은 같은 데이터를 통째로 푼 PCM 재생과 같은 출력·시작·끝이다(제어 묶음이 펌프해 굶지
// 않는다). 재생 PCM은 만들지 않고(스냅숏에 pcm 없음), 끝나면 슬롯·clip이 모두 풀린다.
TEST(EngineAudio_StreamPlaybackMatchesDecodedPcm) {
    SystemAllocator allocator;
    PlaybackRun stream(allocator);
    PlaybackRun pcm(allocator);
    RunPlayback(AudioControlMode::Inline, true, false, stream);
    RunPlayback(AudioControlMode::Inline, false, false, pcm);
    CheckSamePlayback(stream, pcm);
}

// 공간 재생(감쇠·패닝 — UpdateSpatial이 스트림 원본의 채널 수를 쓴다)도 통째 PCM 재생과 같다.
TEST(EngineAudio_StreamSpatialPlaybackMatchesDecodedPcm) {
    SystemAllocator allocator;
    PlaybackRun stream(allocator);
    PlaybackRun pcm(allocator);
    RunPlayback(AudioControlMode::Inline, true, true, stream);
    RunPlayback(AudioControlMode::Inline, false, true, pcm);
    CheckSamePlayback(stream, pcm);
}

// Thread 제어 방식은 Thread 디코드 서비스를 쓴다: 디코드 스레드가 채운 출력이 Inline과 같고,
// voice가 끝나면 Cancel → 디코드 스레드 반납 → 슬롯 회수의 두 단계 회수가 끝난다(Flush gate).
TEST(EngineAudio_StreamThreadServiceMatchesInline) {
    SystemAllocator allocator;
    PlaybackRun threaded(allocator);
    PlaybackRun inlined(allocator);
    RunPlayback(AudioControlMode::Thread, true, false, threaded);
    RunPlayback(AudioControlMode::Inline, true, false, inlined);
    CheckSamePlayback(threaded, inlined);
}

// 재생을 100번(시작 frame을 바꿔 가며) 다시 열고 멈춰도 할당이 늘지 않는다 — 슬롯 링·서비스는
// 처음에 잡고, 재생마다 잡는 디코더·공급자는 회수 때 모두 놓는다(3.40.4절 "100회 seek 메모리
// 상한"). 살아 있는 할당 수와 그 최대값이 처음 두 재생 뒤와 같고, 재생 구간의 가장 큰 요청도 clip
// PCM 크기보다 작다(재생 PCM을 만들지 않는다).
TEST(EngineAudio_StreamReplayHasNoGrowth) {
    SystemAllocator system;
    CountingAllocator counting(system);
    OpusRegistryScope opus;
    AudioEngine fixture(DeterministicOptions(true), nullptr, &counting);
    REQUIRE(fixture.initialized);
    const SharedPtr<const SoundStreamData> data =
        MakeStreamData(fixture.allocator, audio::OpusPlatformSampleRate * 2);
    const SoundSourceRef sound = StreamSound(fixture.allocator, data);
    REQUIRE(sound.IsValid());
    const auto replay = [&](uint32 index) noexcept {
        PlayOptions options;
        options.startFrame = (index * 7919u) % (audio::OpusPlatformSampleRate * 2 - 1);
        auto played = fixture.audio->Play2D(sound, Move(options));
        REQUIRE(played);
        REQUIRE(fixture.Frames(2));
        REQUIRE(fixture.audio->Stop(played.Value(), 0));
        REQUIRE(RunUntilStreamsIdle(fixture));
    };

    replay(0);
    replay(1);
    const int64 live = counting.Live();
    const int64 peak = counting.Peak();
    counting.ResetLargest();
    for (uint32 index = 2; index < 102; ++index) {
        replay(index);
    }

    CHECK(counting.Live() == live);
    CHECK(counting.Peak() == peak);
    const int64 pcmBytes = int64{audio::OpusPlatformSampleRate} * 2 * int64{sizeof(float)};
    CHECK(counting.Largest() > 0 && counting.Largest() < pcmBytes);
    CHECK(fixture.audio->ControlStats().activeStreams == 0);
}

// 슬롯이 다 찼을 때 자막이 있는 스트림 one-shot은 끝내지 않고 소리 없이 진행한다: 자막 시작을 한 번
// 알리고 제때 NaturalEnd로 끝난다(3.59.3절).
TEST(EngineAudio_StreamSlotsExhaustedKeepsSubtitles) {
    AudioEngineHostOptions options = DeterministicOptions(true);
    options.streamSlots = 1;
    OpusRegistryScope opus;
    AudioEngine fixture(options);
    REQUIRE(fixture.initialized);
    CountingSubtitleObserver observer;
    const AudioSceneId scene = fixture.audio->RegisterScene();
    fixture.audio->SetSubtitleObserver(scene, &observer);
    auto music = fixture.audio->Play2DInScene(
        scene, StreamSound(fixture.allocator,
                           MakeStreamData(fixture.allocator, audio::OpusPlatformSampleRate), true));
    REQUIRE(music);
    REQUIRE(fixture.Frames(3));

    SubtitleValue value;
    value.text = Text::FromValue("Streamed");
    auto subtitles = MakeSoundSubtitle(Move(value), fixture.allocator);
    REQUIRE(subtitles);
    SoundPlayable playable;
    playable.stream = MakeStreamData(fixture.allocator, audio::OpusPlatformSampleRate / 4);
    playable.subtitles = Move(subtitles.Value());
    auto spoken = SoundSourceRef::TryCreate(fixture.allocator, playable);
    REQUIRE(spoken);
    EventLog log(fixture.allocator);
    PlayOptions play;
    play.onEvent = log.Callback(fixture.allocator);
    REQUIRE(fixture.audio->Play2DInScene(scene, spoken.Value(), Move(play)));
    REQUIRE(fixture.Frames(3));
    CHECK(observer.started == 1 && observer.ended == 0);
    CHECK(log.Count(PlaybackEventKind::Ended) == 0);
    CHECK(fixture.audio->ControlStats().streamSlotRejects == 0);
    CHECK(fixture.audio->ControlStats().resumeFailures >= 1);
    for (uint32 frame = 0; frame < MaxTestFrames && log.Count(PlaybackEventKind::Ended) == 0;
         ++frame) {
        REQUIRE(fixture.Frame());
    }

    REQUIRE(log.Count(PlaybackEventKind::Ended) == 1);
    CHECK(log.Count(PlaybackEventKind::Started) == 0);
    CHECK(log.events[0].reason == PlaybackEndReason::NaturalEnd);
    CHECK(observer.started == 1 && observer.ended == 1);
    REQUIRE(fixture.audio->Stop(music.Value(), 0));
    REQUIRE(RunUntilStreamsIdle(fixture));
    fixture.audio->UnregisterScene(scene);
}

// 슬롯이 다 차면 새 스트림 one-shot은 VoiceLimit로 끝나고 streamSlotRejects가 오른다(Ignored는 장치
// 없음이라 따로 둔다). 새 스트림 loop는 끝나지 않고 voice 없이 남아 묶음마다 다시 시도하고
// (resumeFailures), 슬롯이 풀리면 시작한다(3.41.1절). voice를 먼저 잡았다가 놓으므로 voice 계수는
// 그대로다.
TEST(EngineAudio_StreamSlotsExhausted) {
    AudioEngineHostOptions options = DeterministicOptions(true);
    options.streamSlots = 1;
    OpusRegistryScope opus;
    AudioEngine fixture(options);
    REQUIRE(fixture.initialized);
    const SharedPtr<const SoundStreamData> data =
        MakeStreamData(fixture.allocator, audio::OpusPlatformSampleRate);
    const SoundSourceRef loop = StreamSound(fixture.allocator, data, true);
    const SoundSourceRef shot = StreamSound(fixture.allocator, data, false);
    EventLog log(fixture.allocator);
    // 긴 정지 fade 중인 PCM voice: 스트림 슬롯이 모자라도 이것을 끊지 않는다(끊어도 슬롯이 생기지
    // 않는다 — 3.41.1절 여유 부족).
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(fixture.allocator, 0.01f, TestRate);
    auto fading = fixture.audio->Play2D(MakeSound(fixture.allocator, pcm, true));
    REQUIRE(fading);
    REQUIRE(fixture.Frames(2));
    REQUIRE(fixture.audio->Stop(fading.Value(), TestRate * 10));
    PlayOptions first;
    first.onEvent = log.Callback(fixture.allocator);
    auto playing = fixture.audio->Play2D(loop, Move(first));
    REQUIRE(playing);
    PlayOptions second;
    second.onEvent = log.Callback(fixture.allocator);
    REQUIRE(fixture.audio->Play2D(shot, Move(second)));
    PlayOptions third;
    third.onEvent = log.Callback(fixture.allocator);
    auto waiting = fixture.audio->Play2D(loop, Move(third));
    REQUIRE(waiting);
    REQUIRE(fixture.Frames(3));
    REQUIRE(log.Count(PlaybackEventKind::Ended) == 1);
    bool limited = false;
    for (const PlaybackEvent& event : log.events) {
        limited = limited || (event.kind == PlaybackEventKind::Ended &&
                              event.reason == PlaybackEndReason::VoiceLimit);
    }

    CHECK(limited);
    const AudioControlStats rejected = fixture.audio->ControlStats();
    CHECK(rejected.streamSlotRejects == 1);
    CHECK(rejected.voiceLimitRejects == 0 && rejected.activeVoices == 1);
    CHECK(rejected.voicelessPlaybacks == 1 && rejected.resumeFailures >= 1);
    CHECK(rejected.headroomCuts == 0 && rejected.stoppingVoices == 1);
    CHECK(fixture.audio->Status(waiting.Value()) == PlaybackStatus::Pending);
    REQUIRE(fixture.audio->Stop(playing.Value(), 0));
    for (uint32 frame = 0; frame < MaxTestFrames && log.Count(PlaybackEventKind::Started) < 2;
         ++frame) {
        REQUIRE(fixture.Frame());
    }

    CHECK(log.Count(PlaybackEventKind::Started) == 2);
    CHECK(fixture.audio->Status(waiting.Value()) == PlaybackStatus::Playing);
    CHECK(fixture.audio->ControlStats().voicelessPlaybacks == 0);
    CHECK(fixture.audio->ControlStats().streamSlotRejects == 1);
    REQUIRE(fixture.audio->Stop(waiting.Value(), 0));
    REQUIRE(fixture.audio->Stop(fading.Value(), 0));
    REQUIRE(RunUntilStreamsIdle(fixture));
}

// 상한에서 빼앗긴 스트림 loop는 스트림 슬롯을 돌려주고(activeStreams 0) voice 없이 남았다가, 자리가
// 나면 새 디코더로 다시 시작한다(Started는 한 번 — 3.41.1절).
TEST(EngineAudio_StreamLoopStolenReturnsSlot) {
    constexpr uint32 Fillers = 32;
    OpusRegistryScope opus;
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SharedPtr<const SoundStreamData> data =
        MakeStreamData(fixture.allocator, audio::OpusPlatformSampleRate);
    EventLog log(fixture.allocator);
    PlayOptions streamOptions;
    streamOptions.onEvent = log.Callback(fixture.allocator);
    auto stream =
        fixture.audio->Play2D(StreamSound(fixture.allocator, data, true), Move(streamOptions));
    REQUIRE(stream);
    REQUIRE(fixture.Frames(3));
    REQUIRE(fixture.audio->ControlStats().activeStreams == 1);
    const SharedPtr<const SoundPcm> silent = MakeConstantPcm(fixture.allocator, 0.0f, TestRate);
    SoundPlayable fillerPlayable;
    fillerPlayable.pcm = silent;
    fillerPlayable.looping = true;
    fillerPlayable.priority = 10.0f;
    auto filler = SoundSourceRef::TryCreate(fixture.allocator, fillerPlayable);
    REQUIRE(filler);
    Array<PlaybackHandle> fillers(fixture.allocator);
    for (uint32 index = 0; index < Fillers; ++index) {
        auto played = fixture.audio->Play2D(filler.Value());
        REQUIRE(played);
        REQUIRE(fillers.TryPushBack(played.Value()));
    }

    REQUIRE(RunUntilStreamsIdleExcept(fixture, Fillers));
    CHECK(fixture.audio->ControlStats().voicelessPlaybacks == 1);
    CHECK(fixture.audio->ControlStats().activeStreams == 0);
    for (const PlaybackHandle handle : fillers) {
        REQUIRE(fixture.audio->Stop(handle, 0));
    }

    for (uint32 frame = 0;
         frame < MaxStreamFrames && fixture.audio->ControlStats().activeStreams == 0; ++frame) {
        REQUIRE(fixture.Frame());
    }

    REQUIRE(fixture.Frames(3));
    CHECK(fixture.audio->ControlStats().activeStreams == 1);
    CHECK(fixture.audio->ControlStats().voicelessPlaybacks == 0);
    CHECK(log.Count(PlaybackEventKind::Started) == 1);
    CHECK(log.Count(PlaybackEventKind::Ended) == 0);
    REQUIRE(fixture.audio->Stop(stream.Value(), 0));
    REQUIRE(RunUntilStreamsIdle(fixture));
}

// 재생 중(loop) 엔진을 내려도 종료 drain이 끝난다(서비스는 장치 Close 뒤 멈추고 활성 작업을
// 반납한다). Inline과 Thread 서비스 모두 스트림 데이터 참조를 모두 놓는다.
TEST(EngineAudio_StreamShutdownWhilePlaying) {
    SystemAllocator allocator;
    const SharedPtr<const SoundStreamData> data =
        MakeStreamData(allocator, audio::OpusPlatformSampleRate);
    for (AudioControlMode mode : {AudioControlMode::Inline, AudioControlMode::Thread}) {
        {
            OpusRegistryScope opus;
            AudioEngineHostOptions options = DeterministicOptions(true);
            options.controlMode = mode;
            AudioEngine fixture(options);
            REQUIRE(fixture.initialized);
            const SoundSourceRef sound = StreamSound(fixture.allocator, data, true);
            REQUIRE(fixture.audio->Play2D(sound));
            for (uint32 frame = 0; frame < 4; ++frame) {
                REQUIRE(StepFrame(fixture, mode));
            }

            CHECK(fixture.audio->ControlStats().activeStreams == 1);
        }

        // 엔진이 내려간 뒤 스트림 데이터 참조는 시험 것만 남는다.
        CHECK(data.UseCount() == 1);
    }
}

namespace {

// sidecar 재생 하나의 준비다: 1 s mono Opus를 청크 여럿으로 나눠 앞부분 + gate payload로 만든다.
// dataAllocator는 데이터·payload의 allocator다(엔진보다 오래 쥘 시험은 바깥 allocator를 준다).
struct SidecarPlay {
    explicit SidecarPlay(AudioEngine& engine) noexcept : SidecarPlay(engine, engine.allocator) {
    }

    SidecarPlay(AudioEngine& engine, Allocator& dataAllocator) noexcept
        : fixture(engine), bytes(MakeStreamBytes(engine.allocator, audio::OpusPlatformSampleRate)),
          log(engine.allocator) {
        data = MakeSidecarData(dataAllocator, bytes.View(), payload);
    }

    bool Play() noexcept {
        if (!data) {
            return false;
        }

        sound = StreamSound(fixture.allocator, data);
        PlayOptions play;
        play.onEvent = log.Callback(fixture.allocator);
        return sound.IsValid() && fixture.audio->Play2D(sound, Move(play)).IsOk();
    }

    AudioEngine& fixture;
    Array<uint8> bytes;
    SharedPtr<GatePayload> payload;
    SharedPtr<const SoundStreamData> data;
    SoundSourceRef sound;
    EventLog log;
};

} // namespace

// sidecar 재생(3.46.4절 — 청크 0 상주, 나머지는 캐시): 완료가 Read 안에서 바로 오면 출력·시작·끝이
// 상주 스트림 재생과 bit까지 같다. 청크마다 읽기는 한 번이고(미리 읽기 → 얻기 바꾸기), 끝나면 pin이
// 모두 풀려 손잡이가 남지 않는다.
TEST(EngineAudio_StreamSidecarPlaybackMatchesResident) {
    SystemAllocator allocator;
    PlaybackRun resident(allocator);
    RunPlayback(AudioControlMode::Inline, true, false, resident);

    OpusRegistryScope opus;
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized && fixture.audio->ChunkCacheStats().limitBytes > 0);
    PlaybackRun sidecar(allocator);
    REQUIRE(sidecar.capture.TryResize(static_cast<usize>(MaxStreamFrames) * PumpFrames * 2));
    fixture.audio->Device()->NullOutput()->CaptureTo(
        Span<float>(sidecar.capture.Data(), sidecar.capture.Size()));
    SidecarPlay play(fixture);
    REQUIRE(play.data && !play.data->HasAllPayload());
    play.payload->completeInline = true;
    REQUIRE(play.Play());
    REQUIRE(RunUntilEnded(fixture, AudioControlMode::Inline, play.log));
    for (const PlaybackEvent& event : play.log.events) {
        CHECK(sidecar.events.TryPushBack(event));
    }

    REQUIRE(RunUntilStreamsIdle(fixture));
    CheckSamePlayback(sidecar, resident);
    const uint32 chunks = play.data->View().Header().chunkCount;
    CHECK(play.payload->reads == chunks - 1);
    const AudioChunkCacheStats stats = fixture.audio->ChunkCacheStats();
    CHECK(stats.reads == chunks - 1 && stats.readFailures == 0 && stats.entries == chunks - 1);
    CHECK(play.payload->liveRequests == 0 && play.payload->pendingDestroyed == 0);
}

// 굶음(3.46.4절): 다음 청크의 완료를 늦추면 청크 0만 내고 굶는다(streamStarvedFrames). 시작 뒤 굶는
// 얻기는 Critical로 올라간다. 완료를 내보내면 이어 내고 끝까지 간다(NaturalEnd).
TEST(EngineAudio_StreamSidecarStarvesThenResumes) {
    OpusRegistryScope opus;
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SidecarPlay play(fixture);
    REQUIRE(play.Play());
    // 청크 0을 다 내고 굶을 때까지 프레임을 돈다(완료는 내보내지 않는다).
    uint32 frame = 0;
    while (frame < MaxStreamFrames &&
           fixture.audio->Device()->Mixer().CountersSnapshot().streamStarvedFrames == 0) {
        REQUIRE(fixture.Frame());
        ++frame;
    }

    CHECK(fixture.audio->Device()->Mixer().CountersSnapshot().streamStarvedFrames > 0);
    CHECK(play.log.Count(PlaybackEventKind::Started) == 1);
    CHECK(play.log.Count(PlaybackEventKind::Ended) == 0);
    REQUIRE(!play.payload->pending.IsEmpty());
    // 미리 읽기(Normal)로 낸 청크 1을 시작 뒤 굶으며 얻었다 — Critical로 올렸다.
    CHECK(play.payload->priorities[0] == SoundReadPriority::Critical);
    // 이제 완료를 바로 낸다.
    play.payload->completeInline = true;
    play.payload->CompleteAll();
    REQUIRE(RunUntilEnded(fixture, AudioControlMode::Inline, play.log));
    REQUIRE(play.log.events.Size() == 2);
    CHECK(play.log.events[1].reason == PlaybackEndReason::NaturalEnd);
    REQUIRE(RunUntilStreamsIdle(fixture));
    CHECK(play.payload->pendingDestroyed == 0 && play.payload->liveRequests == 0);
}

// 읽기 실패(3.46.4절): 청크 읽기가 CorruptData면 재생이 Failed로 끝나고 readFailures가 오른다. 실패
// 항목은 pin이 풀리면 지워져 다음 재생은 다시 읽는다.
TEST(EngineAudio_StreamSidecarReadFailureFails) {
    OpusRegistryScope opus;
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SidecarPlay play(fixture);
    REQUIRE(play.Play());
    for (uint32 frame = 0; frame < MaxStreamFrames && play.log.Count(PlaybackEventKind::Ended) == 0;
         ++frame) {
        play.payload->CompleteAll(ErrorCode::CorruptData);
        REQUIRE(fixture.Frame());
    }

    REQUIRE(play.log.Count(PlaybackEventKind::Ended) == 1);
    CHECK(play.log.events[play.log.events.Size() - 1].reason == PlaybackEndReason::Failed);
    CHECK(fixture.audio->ChunkCacheStats().readFailures >= 1);
    REQUIRE(RunUntilStreamsIdle(fixture));
    CHECK(fixture.audio->ChunkCacheStats().entries == 0);
    const uint32 readsBefore = play.payload->reads;
    EventLog again(fixture.allocator);
    PlayOptions options;
    options.onEvent = again.Callback(fixture.allocator);
    REQUIRE(fixture.audio->Play2D(play.sound, Move(options)));
    REQUIRE(fixture.Frames(4));
    CHECK(play.payload->reads > readsBefore);
    play.payload->completeInline = true;
    play.payload->CompleteAll();
    REQUIRE(RunUntilEnded(fixture, AudioControlMode::Inline, again));
    CHECK(again.events[again.events.Size() - 1].reason == PlaybackEndReason::NaturalEnd);
}

// 종료(3.46.6절): 읽기가 진행 중인 채 엔진을 내리면 캐시 Shutdown이 Cancel(그 자리 callback)로
// 회수한다. 끝나면 오디오가 쥔 payload 참조·손잡이가 없다(남은 참조는 시험 것뿐).
TEST(EngineAudio_StreamSidecarShutdownWhileLoading) {
    SystemAllocator allocator;
    SharedPtr<GatePayload> payload;
    SharedPtr<const SoundStreamData> data;
    {
        OpusRegistryScope opus;
        AudioEngine fixture(DeterministicOptions(true));
        REQUIRE(fixture.initialized);
        SidecarPlay play(fixture, allocator);
        REQUIRE(play.Play());
        REQUIRE(fixture.Frames(2));
        REQUIRE(!play.payload->pending.IsEmpty());
        payload = play.payload;
        data = play.data;
    }

    CHECK(payload->liveRequests == 0 && payload->pendingDestroyed == 0);
    CHECK(payload->cancels >= 1);
    // 시험이 쥔 payload와 데이터 안의 참조뿐이다.
    CHECK(payload.UseCount() == 2);
    CHECK(data.UseCount() == 1);
}

namespace {

// 청크 index의 첫 유효 frame이다(준비 시작 위치).
uint32 ChunkStartFrame(const SoundStreamData& data, uint32 index) noexcept {
    const audio::AudioPlatformDataView& view = data.View();
    return static_cast<uint32>(view.Chunk(index).firstFrame - view.Header().encoderDelay);
}

// 굶음 정책을 준 sidecar 스냅숏이다.
SoundSourceRef PolicySound(Allocator& allocator, const SharedPtr<const SoundStreamData>& data,
                           SoundStarvationPolicy policy) noexcept {
    SoundPlayable playable;
    playable.stream = data;
    playable.starvationPolicy = policy;
    auto made = SoundSourceRef::TryCreate(allocator, playable);
    return made ? made.Value() : SoundSourceRef{};
}

} // namespace

// 준비 티켓 즉시 결과(3.46.11절): 상주 재생은 바로 Ready(읽기 없음), 장치가 없으면 Unavailable,
// 해제한 티켓은 Cancelled다. 표가 차면 CapacityExceeded, 시작 위치가 범위 밖이면 InvalidArgument다.
TEST(EngineAudio_ReadyTicketImmediateStates) {
    {
        AudioEngine fixture(DeterministicOptions(true));
        REQUIRE(fixture.initialized);
        const SharedPtr<const SoundStreamData> data =
            MakeStreamData(fixture.allocator, audio::OpusPlatformSampleRate);
        const SoundSourceRef sound = StreamSound(fixture.allocator, data);
        auto ticket = fixture.audio->PreparePlayback(sound, 0, 0);
        REQUIRE(ticket);
        CHECK(fixture.audio->Query(ticket.Value()) == AudioReadyState::Ready);
        fixture.audio->ReleaseReadyTicket(ticket.Value());
        CHECK(fixture.audio->Query(ticket.Value()) == AudioReadyState::Cancelled);
        fixture.audio->ReleaseReadyTicket(ticket.Value());
        CHECK(fixture.audio->PreparePlayback(sound, audio::OpusPlatformSampleRate, 0).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(fixture.audio->PreparePlayback(SoundSourceRef{}, 0, 0).Error() ==
              ErrorCode::InvalidArgument);
        Array<AudioReadyTicket> tickets(fixture.allocator);
        for (uint32 index = 0; index < MaxReadyTickets; ++index) {
            auto made = fixture.audio->PreparePlayback(sound, 0, 0);
            REQUIRE(made);
            REQUIRE(tickets.TryPushBack(made.Value()));
        }

        CHECK(fixture.audio->PreparePlayback(sound, 0, 0).Error() == ErrorCode::CapacityExceeded);
        for (const AudioReadyTicket& held : tickets) {
            fixture.audio->ReleaseReadyTicket(held);
        }

        CHECK(fixture.audio->PreparePlayback(sound, 0, 0));
        CHECK(fixture.audio->CompletedMixFrame() != audio::UnsetMixFrame);
    }

    AudioEngine silent(DeterministicOptions(false));
    REQUIRE(silent.initialized);
    const SharedPtr<const SoundStreamData> data =
        MakeStreamData(silent.allocator, audio::OpusPlatformSampleRate);
    auto ticket = silent.audio->PreparePlayback(StreamSound(silent.allocator, data), 0, 0);
    REQUIRE(ticket);
    CHECK(silent.audio->Query(ticket.Value()) == AudioReadyState::Unavailable);
    CHECK(silent.audio->CompletedMixFrame() == audio::UnsetMixFrame);
}

// sidecar 티켓(3.46.11절): 시작 수위·pre-roll을 덮는 청크와 다음 청크를 얻어 쥔다(청크 0은 상주라
// 읽지 않는다). 완료 전 Pending, 완료 뒤 Ready다. 겹치는 티켓은 캐시 적중이라 다시 읽지 않는다.
// 해제하면 손잡이가 남지 않는다.
TEST(EngineAudio_ReadyTicketPinsSidecarChunks) {
    OpusRegistryScope opus;
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SidecarPlay play(fixture);
    REQUIRE(play.data && play.data->View().Header().chunkCount >= 3);
    const SoundSourceRef sound = StreamSound(fixture.allocator, play.data);
    // 처음: 범위가 청크 0 안이라 다음 청크(1)만 읽는다.
    auto first = fixture.audio->PreparePlayback(sound, 0, 0);
    REQUIRE(first);
    CHECK(play.payload->reads == 1);
    CHECK(fixture.audio->Query(first.Value()) == AudioReadyState::Pending);
    play.payload->CompleteAll();
    CHECK(fixture.audio->Query(first.Value()) == AudioReadyState::Ready);
    // 청크 1 시작에서 청크 2까지 걸친 pre-roll: 청크 1은 적중, 청크 2만 읽는다.
    const uint32 start = ChunkStartFrame(*play.data, 1);
    const uint32 preRoll = ChunkStartFrame(*play.data, 2) - start + 1;
    auto second = fixture.audio->PreparePlayback(sound, start, preRoll);
    REQUIRE(second);
    const uint32 readsAfterSecond = play.payload->reads;
    CHECK(readsAfterSecond >= 2);
    CHECK(fixture.audio->Query(second.Value()) == AudioReadyState::Pending);
    play.payload->CompleteAll();
    CHECK(fixture.audio->Query(second.Value()) == AudioReadyState::Ready);
    CHECK(fixture.audio->ChunkCacheStats().entries == readsAfterSecond);
    fixture.audio->ReleaseReadyTicket(first.Value());
    fixture.audio->ReleaseReadyTicket(second.Value());
    CHECK(play.payload->liveRequests == 0 && play.payload->pendingDestroyed == 0);
}

// 실패·기한·scene 해제(3.46.11절): 읽기 실패는 Failed(바로 실패와 완료 실패 둘 다), 기한 mix
// frame을 넘기면 MissedDeadline이고 그 뒤 완료돼도 그대로다. scene 소유 티켓은 scene 해제로
// Cancelled다.
TEST(EngineAudio_ReadyTicketFailureDeadlineAndScene) {
    OpusRegistryScope opus;
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SidecarPlay play(fixture);
    REQUIRE(play.data);
    const SoundSourceRef sound = StreamSound(fixture.allocator, play.data);
    // 바로 실패: Read가 오류를 돌려준다.
    play.payload->failRead = ErrorCode::IoError;
    auto immediate = fixture.audio->PreparePlayback(sound, 0, 0);
    REQUIRE(immediate);
    CHECK(fixture.audio->Query(immediate.Value()) == AudioReadyState::Failed);
    fixture.audio->ReleaseReadyTicket(immediate.Value());
    play.payload->failRead = ErrorCode::None;
    // 완료 실패.
    auto later = fixture.audio->PreparePlayback(sound, 0, 0);
    REQUIRE(later);
    CHECK(fixture.audio->Query(later.Value()) == AudioReadyState::Pending);
    play.payload->CompleteAll(ErrorCode::CorruptData);
    CHECK(fixture.audio->Query(later.Value()) == AudioReadyState::Failed);
    fixture.audio->ReleaseReadyTicket(later.Value());
    // 기한: 렌더로 mix frame을 넘긴다.
    AudioReadyOptions options;
    options.deadlineMixFrame = fixture.audio->CompletedMixFrame() + PumpFrames;
    auto timed = fixture.audio->PreparePlayback(sound, 0, 0, options);
    REQUIRE(timed);
    CHECK(fixture.audio->Query(timed.Value()) == AudioReadyState::Pending);
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->Query(timed.Value()) == AudioReadyState::MissedDeadline);
    play.payload->CompleteAll();
    CHECK(fixture.audio->Query(timed.Value()) == AudioReadyState::MissedDeadline);
    fixture.audio->ReleaseReadyTicket(timed.Value());
    // scene 소유: 해제가 티켓을 해제한다.
    const AudioSceneId scene = fixture.audio->RegisterScene();
    REQUIRE(scene.IsValid());
    AudioReadyOptions owned;
    owned.scene = scene;
    auto sceneTicket = fixture.audio->PreparePlayback(sound, 0, 0, owned);
    REQUIRE(sceneTicket);
    CHECK(fixture.audio->Query(sceneTicket.Value()) == AudioReadyState::Ready);
    fixture.audio->UnregisterScene(scene);
    CHECK(fixture.audio->Query(sceneTicket.Value()) == AudioReadyState::Cancelled);
    // 죽은 scene은 Unavailable이다.
    auto dead = fixture.audio->PreparePlayback(sound, 0, 0, owned);
    REQUIRE(dead);
    CHECK(fixture.audio->Query(dead.Value()) == AudioReadyState::Unavailable);
    CHECK(play.payload->liveRequests == 0 && play.payload->pendingDestroyed == 0);
}

// FailIfNotReady(3.46.11절): 시작 청크가 캐시에 없으면 Play가 NotReady이고, 티켓이 Ready면 성공해
// 시작 대기 없이 끝까지 간다. startFrame 0은 청크 0이 시작 수위를 덮어 늘 성공한다.
TEST(EngineAudio_FailIfNotReadyUsesTicket) {
    OpusRegistryScope opus;
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SidecarPlay play(fixture);
    REQUIRE(play.data);
    const SoundSourceRef sound = StreamSound(fixture.allocator, play.data);
    const uint32 start = ChunkStartFrame(*play.data, 1);
    PlayOptions early;
    early.startFrame = start;
    early.notReady = PlayNotReadyPolicy::FailIfNotReady;
    CHECK(fixture.audio->Play2D(sound, Move(early)).Error() == ErrorCode::NotReady);
    auto ticket = fixture.audio->PreparePlayback(sound, start, 0);
    REQUIRE(ticket);
    play.payload->completeInline = true;
    play.payload->CompleteAll();
    REQUIRE(fixture.audio->Query(ticket.Value()) == AudioReadyState::Ready);
    EventLog log(fixture.allocator);
    PlayOptions ready;
    ready.startFrame = start;
    ready.notReady = PlayNotReadyPolicy::FailIfNotReady;
    ready.onEvent = log.Callback(fixture.allocator);
    REQUIRE(fixture.audio->Play2D(sound, Move(ready)));
    REQUIRE(fixture.Frame());
    fixture.audio->ReleaseReadyTicket(ticket.Value());
    REQUIRE(RunUntilEnded(fixture, AudioControlMode::Inline, log));
    CHECK(log.events[log.events.Size() - 1].reason == PlaybackEndReason::NaturalEnd);
    const audio::AudioMixerCounters counters = fixture.audio->Device()->Mixer().CountersSnapshot();
    CHECK(counters.streamStartDelayFrames == 0 && counters.streamStarvedFrames == 0);
    PlayOptions head;
    head.notReady = PlayNotReadyPolicy::FailIfNotReady;
    CHECK(fixture.audio->Play2D(sound, Move(head)));
}

// SkipToNow·Skip clip의 엔진 경로(3.46.11절): 시작 청크가 없어도 바로 시작하고(Started가 완료 전에
// 온다) 굶은 만큼 건너뛴다. 정책이 스냅숏에서 스트림 clip 설명까지 간다.
TEST(EngineAudio_SkipToNowAndSkipPolicy) {
    OpusRegistryScope opus;
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SidecarPlay play(fixture);
    REQUIRE(play.data);
    const SoundSourceRef sound =
        PolicySound(fixture.allocator, play.data, SoundStarvationPolicy::Skip);
    REQUIRE(sound.IsValid() && sound.Get()->starvationPolicy == SoundStarvationPolicy::Skip);
    EventLog log(fixture.allocator);
    PlayOptions options;
    options.startFrame = ChunkStartFrame(*play.data, 1);
    options.notReady = PlayNotReadyPolicy::SkipToNow;
    options.onEvent = log.Callback(fixture.allocator);
    REQUIRE(fixture.audio->Play2D(sound, Move(options)));
    for (uint32 frame = 0; frame < MaxStreamFrames && log.Count(PlaybackEventKind::Started) == 0;
         ++frame) {
        REQUIRE(fixture.Frame());
    }

    CHECK(log.Count(PlaybackEventKind::Started) == 1);
    REQUIRE(!play.payload->pending.IsEmpty());
    REQUIRE(fixture.Frames(2));
    play.payload->completeInline = true;
    play.payload->CompleteAll();
    REQUIRE(RunUntilEnded(fixture, AudioControlMode::Inline, log));
    CHECK(log.events[log.events.Size() - 1].reason == PlaybackEndReason::NaturalEnd);
    const audio::AudioMixerCounters counters = fixture.audio->Device()->Mixer().CountersSnapshot();
    CHECK(counters.streamStartDelayFrames == 0);
    CHECK(counters.streamSkippedFrames > 0);
}

// 리뷰 반영(3.46.11절): 준비 읽기는 Normal 우선순위다. 프레임 끝 갱신이 Query 없이 기한을 판정한다
// (완료 뒤 처음 Query해도 MissedDeadline). MissedDeadline 뒤 읽기가 실패하면 갱신이 pin을 놓아 같은
// 청크의 새 재생이 다시 읽고 끝까지 간다. 상주 loop의 loop 끝 이상 시작은 InvalidArgument다.
TEST(EngineAudio_ReadyTicketRefreshEachFrame) {
    OpusRegistryScope opus;
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SidecarPlay play(fixture);
    REQUIRE(play.data);
    const SoundSourceRef sound = StreamSound(fixture.allocator, play.data);
    AudioReadyOptions options;
    options.deadlineMixFrame = fixture.audio->CompletedMixFrame() + PumpFrames;
    auto ticket = fixture.audio->PreparePlayback(sound, 0, 0, options);
    REQUIRE(ticket);
    REQUIRE(play.payload->priorities.Size() == 1);
    CHECK(play.payload->priorities[0] == SoundReadPriority::Normal);
    // Query 없이 기한을 넘긴 뒤 완료한다 — 프레임 끝 갱신이 이미 MissedDeadline으로 정했다.
    REQUIRE(fixture.Frames(2));
    play.payload->CompleteAll(ErrorCode::CorruptData);
    // 실패는 다음 프레임 끝 갱신이 보고 pin을 놓는다(Query 없이).
    REQUIRE(fixture.Frame());
    CHECK(fixture.audio->Query(ticket.Value()) == AudioReadyState::Failed);
    REQUIRE(RunUntilStreamsIdle(fixture));
    CHECK(fixture.audio->ChunkCacheStats().entries == 0);
    // 같은 청크를 쓰는 새 재생은 다시 읽어 끝까지 간다(티켓은 아직 해제 전이다).
    const uint32 readsBefore = play.payload->reads;
    play.payload->completeInline = true;
    EventLog log(fixture.allocator);
    PlayOptions replay;
    replay.onEvent = log.Callback(fixture.allocator);
    REQUIRE(fixture.audio->Play2D(sound, Move(replay)));
    REQUIRE(RunUntilEnded(fixture, AudioControlMode::Inline, log));
    CHECK(log.events[log.events.Size() - 1].reason == PlaybackEndReason::NaturalEnd);
    CHECK(play.payload->reads > readsBefore);
    fixture.audio->ReleaseReadyTicket(ticket.Value());

    // 기한 판정은 완료 뒤 처음 Query해도 남는다.
    play.payload->completeInline = false;
    REQUIRE(RunUntilStreamsIdle(fixture));
    const SharedPtr<const SoundStreamData> fresh =
        MakeSidecarData(fixture.allocator, play.bytes.View(), play.payload);
    REQUIRE(fresh);
    const SoundSourceRef freshSound = StreamSound(fixture.allocator, fresh);
    options.deadlineMixFrame = fixture.audio->CompletedMixFrame() + PumpFrames;
    auto late = fixture.audio->PreparePlayback(freshSound, 0, 0, options);
    REQUIRE(late);
    REQUIRE(fixture.Frames(2));
    play.payload->CompleteAll();
    CHECK(fixture.audio->Query(late.Value()) == AudioReadyState::MissedDeadline);
    fixture.audio->ReleaseReadyTicket(late.Value());

    // 상주 loop: loop 끝 이상 시작은 거부한다.
    SoundPlayable looped;
    looped.stream = MakeStreamData(fixture.allocator, audio::OpusPlatformSampleRate);
    looped.looping = true;
    looped.loopBegin = 100;
    looped.loopEnd = 1000;
    auto loopSound = SoundSourceRef::TryCreate(fixture.allocator, looped);
    REQUIRE(loopSound);
    CHECK(fixture.audio->PreparePlayback(loopSound.Value(), 1000, 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(fixture.audio->PreparePlayback(loopSound.Value(), 999, 0));
    // 범위 밖 굶음 정책은 스냅숏이 거부한다.
    looped.starvationPolicy = static_cast<SoundStarvationPolicy>(2);
    CHECK(SoundSourceRef::TryCreate(fixture.allocator, looped).Error() ==
          ErrorCode::InvalidArgument);
}

namespace {

// 박자 sidecar 재생 시험의 tempo(tick당 frame — bar 3200 frame)다.
constexpr double BeatTickFrames = 100.0;

// 박자 명령 이벤트 기록이다.
struct BeatEvents {
    explicit BeatEvents(Allocator& allocator) noexcept : events(allocator) {
    }

    BeatCommandCallback Callback(Allocator& allocator) noexcept {
        auto made = BeatCommandCallback::TryCreate(
            allocator,
            [this](const BeatCommandEvent& event) noexcept { (void)events.TryPushBack(event); });
        return made ? Move(made.Value()) : BeatCommandCallback{};
    }

    const BeatCommandEvent* Find(BeatCommandEventKind kind) const noexcept {
        for (const BeatCommandEvent& event : events) {
            if (event.kind == kind) {
                return &event;
            }
        }

        return nullptr;
    }

    Array<BeatCommandEvent> events;
};

// 시계를 만들어 시작하고 청크 1 시작 위치의 sidecar 재생을 다음 bar에 맞춰 청한다(청크 1은 아직
// 읽지 않았다 — 확정 때 준비 상태가 정책을 가른다).
bool PlaySidecarOnBar(SidecarPlay& play, BeatEvents& beat, PlayNotReadyPolicy policy) noexcept {
    AudioEngine& fixture = play.fixture;
    if (!play.data) {
        return false;
    }

    BeatClockSettings settings;
    settings.tempo = audio::BeatTempo::Frames(BeatTickFrames);
    auto clock = fixture.audio->CreateBeatClock(AudioSceneId{}, settings);
    if (!clock || !fixture.audio->StartBeatClock(clock.Value())) {
        return false;
    }

    play.sound = StreamSound(fixture.allocator, play.data);
    PlayOptions options;
    options.startFrame = ChunkStartFrame(*play.data, 1);
    options.notReady = policy;
    options.onEvent = play.log.Callback(fixture.allocator);
    BeatPlay request;
    request.clock = clock.Value();
    request.boundary.quantization = audio::BeatQuantization::Bar;
    request.boundary.fireOnClockStart = false;
    request.onBeat = beat.Callback(fixture.allocator);
    options.beat = Move(request);
    return play.sound.IsValid() && fixture.audio->Play2D(play.sound, Move(options)).IsOk();
}

const PlaybackEvent* FindPlayback(const EventLog& log, PlaybackEventKind kind) noexcept {
    for (const PlaybackEvent& event : log.events) {
        if (event.kind == kind) {
            return &event;
        }
    }

    return nullptr;
}

} // namespace

// 박자 sidecar 재생 StartWhenReady(3.52.4절): 확정 때 시작 청크가 없으면 다음 경계로 미룬다
// (Rescheduled NotReady — 새 기한). 청크가 오면 그 새 경계 frame에 시작한다.
TEST(EngineAudio_BeatSidecarStartWhenReadyReschedules) {
    OpusRegistryScope opus;
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SidecarPlay play(fixture);
    BeatEvents beat(fixture.allocator);
    REQUIRE(PlaySidecarOnBar(play, beat, PlayNotReadyPolicy::StartWhenReady));
    for (uint32 frame = 0;
         frame < MaxStreamFrames && beat.Find(BeatCommandEventKind::Rescheduled) == nullptr;
         ++frame) {
        REQUIRE(fixture.Frame());
    }

    const BeatCommandEvent* queued = beat.Find(BeatCommandEventKind::Queued);
    const BeatCommandEvent* rescheduled = beat.Find(BeatCommandEventKind::Rescheduled);
    REQUIRE(queued != nullptr && rescheduled != nullptr);
    CHECK(rescheduled->reason == BeatRescheduleReason::NotReady);
    const uint64 bar = static_cast<uint64>(32.0 * BeatTickFrames);
    CHECK(rescheduled->mixFrame == queued->mixFrame + 2 * bar);
    CHECK(play.log.Count(PlaybackEventKind::Started) == 0);
    play.payload->completeInline = true;
    play.payload->CompleteAll();
    for (uint32 frame = 0;
         frame < MaxStreamFrames && play.log.Count(PlaybackEventKind::Started) == 0; ++frame) {
        REQUIRE(fixture.Frame());
    }

    const PlaybackEvent* started = FindPlayback(play.log, PlaybackEventKind::Started);
    REQUIRE(started != nullptr);
    CHECK(started->mixFrame == rescheduled->mixFrame);
    CHECK(beat.Find(BeatCommandEventKind::Started) != nullptr);
    REQUIRE(RunUntilEnded(fixture, AudioControlMode::Inline, play.log));
    CHECK(FindPlayback(play.log, PlaybackEventKind::Ended)->reason ==
          PlaybackEndReason::NaturalEnd);
}

// FailIfNotReady 박자 재생은 수락 때 거절하지 않고(경계까지 읽을 시간이 있다) 확정 때 시작 청크가
// 없으면 Ended(NotReady)로 끝내며 박자 명령은 Canceled다.
TEST(EngineAudio_BeatSidecarFailIfNotReadyEnds) {
    OpusRegistryScope opus;
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SidecarPlay play(fixture);
    BeatEvents beat(fixture.allocator);
    REQUIRE(PlaySidecarOnBar(play, beat, PlayNotReadyPolicy::FailIfNotReady));
    for (uint32 frame = 0; frame < MaxStreamFrames && play.log.Count(PlaybackEventKind::Ended) == 0;
         ++frame) {
        REQUIRE(fixture.Frame());
    }

    const PlaybackEvent* ended = FindPlayback(play.log, PlaybackEventKind::Ended);
    REQUIRE(ended != nullptr);
    CHECK(ended->reason == PlaybackEndReason::NotReady);
    CHECK(play.log.Count(PlaybackEventKind::Started) == 0);
    CHECK(beat.Find(BeatCommandEventKind::Canceled) != nullptr);
    CHECK(beat.Find(BeatCommandEventKind::Started) == nullptr);
    play.payload->CompleteAll();
    REQUIRE(RunUntilStreamsIdle(fixture));
}

// SkipToNow 박자 재생은 시작 청크가 없어도 경계 frame에 시작한다(굶은 만큼은 스트림이 건너뛴다).
TEST(EngineAudio_BeatSidecarSkipToNowStartsOnBoundary) {
    OpusRegistryScope opus;
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SidecarPlay play(fixture);
    BeatEvents beat(fixture.allocator);
    REQUIRE(PlaySidecarOnBar(play, beat, PlayNotReadyPolicy::SkipToNow));
    for (uint32 frame = 0;
         frame < MaxStreamFrames && play.log.Count(PlaybackEventKind::Started) == 0; ++frame) {
        REQUIRE(fixture.Frame());
    }

    const BeatCommandEvent* queued = beat.Find(BeatCommandEventKind::Queued);
    const PlaybackEvent* started = FindPlayback(play.log, PlaybackEventKind::Started);
    REQUIRE(queued != nullptr && started != nullptr);
    CHECK(started->mixFrame == queued->mixFrame + static_cast<uint64>(32.0 * BeatTickFrames));
    CHECK(beat.Find(BeatCommandEventKind::Rescheduled) == nullptr);
    play.payload->completeInline = true;
    play.payload->CompleteAll();
    REQUIRE(RunUntilEnded(fixture, AudioControlMode::Inline, play.log));
    CHECK(fixture.audio->Device()->Mixer().CountersSnapshot().streamSkippedFrames > 0);
}

// 확정 전 청크 읽기가 실패하면 끝없이 미루지 않고 Ended(Failed)로 끝내며 박자 명령은 Canceled다.
TEST(EngineAudio_BeatSidecarReadFailureEnds) {
    OpusRegistryScope opus;
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SidecarPlay play(fixture);
    BeatEvents beat(fixture.allocator);
    REQUIRE(PlaySidecarOnBar(play, beat, PlayNotReadyPolicy::StartWhenReady));
    REQUIRE(fixture.Frame());
    play.payload->CompleteAll(ErrorCode::CorruptData);
    for (uint32 frame = 0; frame < MaxStreamFrames && play.log.Count(PlaybackEventKind::Ended) == 0;
         ++frame) {
        REQUIRE(fixture.Frame());
    }

    const PlaybackEvent* ended = FindPlayback(play.log, PlaybackEventKind::Ended);
    REQUIRE(ended != nullptr);
    CHECK(ended->reason == PlaybackEndReason::Failed);
    CHECK(play.log.Count(PlaybackEventKind::Started) == 0);
    CHECK(beat.Find(BeatCommandEventKind::Canceled) != nullptr);
    CHECK(fixture.audio->ControlStats().beatCommandsPending == 0);
    REQUIRE(RunUntilStreamsIdle(fixture));
    CHECK(fixture.audio->ChunkCacheStats().entries == 0);
}

} // namespace audio_stream_playback_tests_file
