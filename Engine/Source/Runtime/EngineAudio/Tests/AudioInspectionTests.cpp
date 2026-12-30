#include "AudioEngineTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Config/ConsoleSettings.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <EngineAudio/AudioInspection.h>
#include <TestSupport/Test.h>

// 재생 들여다보기와 소리 끄기·solo 시험이다(Docs/Design/AudioSystem 3.61.3절 AU8b1). Inline 제어 +
// Manual 렌더라 프레임으로만 순서를 만든다(시간 대기 없음).
using namespace rocks;
namespace audio_inspection_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr uint32 OneSecond = TestRate;
// 시작한 voice의 ramp가 끝나고 그 값이 게임에 돌아오기까지의 프레임 수다.
constexpr uint32 SettleFrames = 8;
constexpr uint32 VoiceLimit = 32;
constexpr float SourceValue = 0.2f;
// 2D mono 소리의 한쪽 출력이다.
constexpr float DirectLevel = 0.1f;
constexpr float LevelTolerance = 1.0e-4f;
// pitch를 바꾼 재생은 리샘플러의 잔물결만큼 크기가 다르다.
constexpr float ResampledTolerance = 1.0e-3f;
// 감쇠(내부 400 + falloff 3600)의 최대 가청 거리다(cm).
constexpr float InnerRadius = 400.0f;
constexpr double AudibleEdge = 4000.0;
constexpr uint64 CategoryKey = 0xD001;
constexpr uint64 BusKey = 0xD002;

#if ROCKS_BUILD_RELEASE && !ROCKS_WITH_EDITOR
constexpr bool AuditionAvailable = false;
#else
constexpr bool AuditionAvailable = true;
#endif

bool Near(float actual, float expected, float tolerance = LevelTolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

AssetId FixedAsset(uint64 number) noexcept {
    AssetId id;
    id.value.high = 0x41553842494e5350ull;
    id.value.low = number;
    return id;
}

SoundAttenuation WideAttenuation() noexcept {
    SoundAttenuation attenuation;
    attenuation.spatialize = false;
    attenuation.shapeExtents.x = InnerRadius;
    return attenuation;
}

struct SoundSpec {
    AssetId asset;
    bool looping = true;
    float value = SourceValue;
    float priority = DefaultSoundPriority;
    Optional<SoundAttenuation> attenuation;
};

SoundSourceRef Sound(Allocator& allocator, const SoundSpec& spec) noexcept {
    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(allocator, spec.value, OneSecond);
    playable.asset = spec.asset;
    playable.looping = spec.looping;
    playable.priority = spec.priority;
    playable.attenuation = spec.attenuation;
    auto made = SoundSourceRef::TryCreate(allocator, playable);
    return made ? made.Value() : SoundSourceRef{};
}

SoundSpec Looping(uint64 asset) noexcept {
    SoundSpec spec;
    spec.asset = FixedAsset(asset);
    return spec;
}

const AudioPlaybackSnapshot* Find(const AudioEngine& fixture, PlaybackHandle handle) noexcept {
    for (const AudioPlaybackSnapshot& playback : fixture.audio->PlaybackSnapshots()) {
        if (playback.handle == handle) {
            return &playback;
        }
    }

    return nullptr;
}

// 없으면 기본값이다(handle이 무효라 아래 확인이 실패로 남고 죽지 않는다).
AudioPlaybackSnapshot SnapshotOf(const AudioEngine& fixture, PlaybackHandle handle) noexcept {
    const AudioPlaybackSnapshot* playback = Find(fixture, handle);
    return playback != nullptr ? *playback : AudioPlaybackSnapshot{};
}

bool Is(const AudioEngine& fixture, PlaybackHandle handle, PlaybackActivity activity) noexcept {
    const AudioPlaybackSnapshot* playback = Find(fixture, handle);
    return playback != nullptr && playback->activity == activity;
}

const AudioPlaybackEnd* FindEnd(const AudioEngine& fixture, PlaybackHandle handle) noexcept {
    for (const AudioPlaybackEnd& end : fixture.audio->PlaybackEnds()) {
        if (end.handle == handle) {
            return &end;
        }
    }

    return nullptr;
}

float OutputPeak(AudioEngine& fixture) noexcept {
    Array<float> chunk(fixture.allocator);
    if (!chunk.TryResize(static_cast<usize>(PumpFrames) * 2)) {
        return -1.0f;
    }

    return CapturePeak(fixture, chunk).left;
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

// 켠 수를 센다. 켜지 않았으면 비어 있고, 여럿이 켰으면 마지막이 끌 때 비운다. 다시 켜도 새 값이
// 온다.
TEST(EngineAudio_InspectionCountsUsers) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto played = fixture.audio->Play2D(Sound(fixture.allocator, Looping(1)));
    REQUIRE(played);
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(!fixture.audio->IsInspecting());
    CHECK(fixture.audio->PlaybackSnapshots().Size() == 0);

    REQUIRE(fixture.audio->BeginInspection());
    REQUIRE(fixture.audio->BeginInspection());
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->PlaybackSnapshots().Size() == 1);
    fixture.audio->EndInspection();
    CHECK(fixture.audio->IsInspecting());
    REQUIRE(fixture.Frame());
    CHECK(fixture.audio->PlaybackSnapshots().Size() == 1);

    REQUIRE(fixture.audio->Stop(played.Value(), 0));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(fixture.audio->PlaybackSnapshots().Size() == 0);
    CHECK(fixture.audio->PlaybackEnds().Size() == 1);
    fixture.audio->EndInspection();
    CHECK(!fixture.audio->IsInspecting());
    CHECK(fixture.audio->PlaybackEnds().Size() == 0);
    // 앞서 켠 때 떠난 묶음이 늦게 돌아와도 담지 않는다.
    REQUIRE(fixture.audio->Play2D(Sound(fixture.allocator, Looping(1))));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(fixture.audio->PlaybackSnapshots().Size() == 0);
    CHECK(fixture.audio->ListenerSnapshots().Size() == 0);

    REQUIRE(fixture.audio->BeginInspection());
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->PlaybackSnapshots().Size() == 1);
    fixture.audio->EndInspection();
}

// 다시 켰을 때 지난번에 읽지 않고 남은 크기를 보이지 않는다.
TEST(EngineAudio_InspectionForgetsOldPeaks) {
    if (!AuditionAvailable) {
        return;
    }

    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto played = fixture.audio->Play2D(Sound(fixture.allocator, Looping(1)));
    REQUIRE(played && fixture.audio->BeginInspection());
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Near(SnapshotOf(fixture, played.Value()).peak, SourceValue));
    fixture.audio->EndInspection();
    // 끄면 voice는 그대로라 남은 값이 있다면 보인다.
    REQUIRE(fixture.audio->SetSoundMuted(FixedAsset(1), true));
    REQUIRE(fixture.Frames(SettleFrames));

    REQUIRE(fixture.audio->BeginInspection());
    for (uint32 frame = 0; frame < SettleFrames; ++frame) {
        REQUIRE(fixture.Frame());
        CHECK(SnapshotOf(fixture, played.Value()).peak == 0.0f);
    }

    fixture.audio->EndInspection();
}

// 일시정지한 동안에는 가상인 시간이 흐르지 않고, 다시 시작해도 멈춘 길이가 들어가지 않는다.
TEST(EngineAudio_InspectionVirtualTimePauses) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->BeginInspection());
    const AudioSceneId scene = fixture.audio->RegisterScene();
    fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());
    SoundSpec attenuated = Looping(1);
    attenuated.attenuation = WideAttenuation();
    auto outside = fixture.audio->PlayAtInScene(scene, Sound(fixture.allocator, attenuated),
                                                Vec3d(AudibleEdge + 50000.0, 0.0, 0.0));
    REQUIRE(outside);
    REQUIRE(fixture.Frames(SettleFrames));
    REQUIRE(Is(fixture, outside.Value(), PlaybackActivity::Virtual));

    REQUIRE(fixture.audio->SetPlaybackPaused(outside.Value(), true));
    REQUIRE(fixture.Frames(SettleFrames));
    const double paused = SnapshotOf(fixture, outside.Value()).virtualSeconds;
    CHECK(paused > 0.0);
    constexpr uint32 LongPause = SettleFrames * 16;
    REQUIRE(fixture.Frames(LongPause));
    CHECK(SnapshotOf(fixture, outside.Value()).virtualSeconds == paused);

    REQUIRE(fixture.audio->SetPlaybackPaused(outside.Value(), false));
    REQUIRE(fixture.Frames(SettleFrames));
    const double resumed = SnapshotOf(fixture, outside.Value()).virtualSeconds;
    constexpr double PauseSeconds =
        static_cast<double>(LongPause) * static_cast<double>(PumpFrames) / TestRate;
    CHECK(resumed > paused && resumed < paused + PauseSeconds);
    fixture.audio->EndInspection();
}

// 켜고 끄기까지 건 채로 엔진을 닫는다. 닫는 동안 끝난 재생도 안전하게 담긴다.
TEST(EngineAudio_InspectionSurvivesShutdown) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->BeginInspection());
    if (AuditionAvailable) {
        REQUIRE(fixture.audio->SetSoundMuted(FixedAsset(1), true));
    }

    REQUIRE(fixture.audio->Play2D(Sound(fixture.allocator, Looping(1))));
    REQUIRE(fixture.audio->Play2D(Sound(fixture.allocator, Looping(2))));
    REQUIRE(fixture.Frames(SettleFrames));
    REQUIRE(fixture.audio->PlaybackSnapshots().Size() == 2);
    REQUIRE(fixture.engine.Shutdown());
}

// 상태: 박자를 기다림, 재생, 가상, 멈추는 중과 따로인 일시정지다. 순번은 재생한 차례다.
TEST(EngineAudio_InspectionActivities) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->BeginInspection());
    const AudioSceneId scene = fixture.audio->RegisterScene();
    fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());

    auto clock = fixture.audio->CreateBeatClock(AudioSceneId{}, BeatClockSettings{});
    REQUIRE(clock);
    PlayOptions onBeat;
    BeatPlay beat;
    beat.clock = clock.Value();
    beat.boundary.quantization = audio::BeatQuantization::Bar;
    onBeat.beat = Move(beat);
    auto waiting = fixture.audio->Play2D(Sound(fixture.allocator, Looping(1)), Move(onBeat));
    auto playing = fixture.audio->Play2D(Sound(fixture.allocator, Looping(2)));
    SoundSpec attenuated = Looping(3);
    attenuated.attenuation = WideAttenuation();
    auto outside = fixture.audio->PlayAtInScene(scene, Sound(fixture.allocator, attenuated),
                                                Vec3d(AudibleEdge + 50000.0, 0.0, 0.0));
    auto stopping = fixture.audio->Play2D(Sound(fixture.allocator, Looping(4)));
    auto paused = fixture.audio->Play2D(Sound(fixture.allocator, Looping(5)));
    REQUIRE(waiting && playing && outside && stopping && paused);
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Is(fixture, waiting.Value(), PlaybackActivity::Waiting));
    CHECK(Is(fixture, playing.Value(), PlaybackActivity::Playing));
    CHECK(Is(fixture, outside.Value(), PlaybackActivity::Virtual));
    CHECK(Is(fixture, stopping.Value(), PlaybackActivity::Playing));
    CHECK(!SnapshotOf(fixture, paused.Value()).paused);

    REQUIRE(fixture.audio->Stop(stopping.Value(), OneSecond));
    REQUIRE(fixture.audio->SetPlaybackPaused(paused.Value(), true));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Is(fixture, stopping.Value(), PlaybackActivity::Stopping));
    CHECK(Is(fixture, paused.Value(), PlaybackActivity::Playing));
    CHECK(SnapshotOf(fixture, paused.Value()).paused);
    CHECK(!SnapshotOf(fixture, playing.Value()).paused);

    // 순번은 1씩 커지고, 가상인 시간은 가상 재생에서만 흐른다.
    CHECK(SnapshotOf(fixture, waiting.Value()).order == 1);
    CHECK(SnapshotOf(fixture, playing.Value()).order == 2);
    CHECK(SnapshotOf(fixture, paused.Value()).order == 5);
    CHECK(SnapshotOf(fixture, outside.Value()).virtualSeconds > 0.0);
    CHECK(SnapshotOf(fixture, playing.Value()).virtualSeconds == 0.0);
    CHECK(SnapshotOf(fixture, playing.Value()).playedSeconds > 0.0);
    CHECK(SnapshotOf(fixture, waiting.Value()).playedSeconds == 0.0);
    fixture.audio->EndInspection();
}

// voice를 얻지 못한 loop는 Voiceless이고 크기를 재지 않는다.
TEST(EngineAudio_InspectionVoiceless) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->BeginInspection());
    SoundSpec filler = Looping(1);
    filler.value = 0.0f;
    filler.priority = 10.0f;
    const SoundSourceRef filling = Sound(fixture.allocator, filler);
    for (uint32 index = 0; index < VoiceLimit; ++index) {
        REQUIRE(fixture.audio->Play2D(filling));
    }

    auto low = fixture.audio->Play2D(Sound(fixture.allocator, Looping(2)));
    REQUIRE(low);
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(fixture.audio->PlaybackSnapshots().Size() == VoiceLimit + 1);
    CHECK(Is(fixture, low.Value(), PlaybackActivity::Voiceless));
    CHECK(SnapshotOf(fixture, low.Value()).peak == 0.0f);
    CHECK(fixture.audio->ControlStats().voicelessPlaybacks == 1);
    fixture.audio->EndInspection();
}

// 값: 자리와 거리, 감쇠와 최대 거리, 요청한 volume·pitch·필터, 분류와 버스의 에셋, 잰 크기다.
// 크기는 감쇠 뒤 패닝 앞이라 원본 × volume이다.
TEST(EngineAudio_InspectionValues) {
    constexpr float Volume = 0.5f;
    constexpr float Pitch = 1.5f;
    constexpr float LowPass = 8000.0f;
    constexpr double Distance = 100.0;
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->BeginInspection());
    const AudioSceneId scene = fixture.audio->RegisterScene();
    const Vec3d listenerPosition(1000.0, 0.0, 0.0);
    fixture.audio->SetSceneListener(scene, listenerPosition, Quatd::Identity());

    auto category = SharedPtr<SoundCategoryChain>::TryMake(fixture.allocator);
    auto bus = SharedPtr<MixBusChain>::TryMake(fixture.allocator);
    REQUIRE(category && bus);
    category.Value()->links[0].key = CategoryKey;
    category.Value()->links[0].asset = FixedAsset(CategoryKey);
    category.Value()->depth = 1;
    bus.Value()->links[0].key = BusKey;
    bus.Value()->links[0].asset = FixedAsset(BusKey);
    bus.Value()->depth = 1;
    bus.Value()->serial = NextMixBusSerial();

    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(fixture.allocator, SourceValue, OneSecond);
    playable.asset = FixedAsset(1);
    playable.looping = true;
    playable.attenuation = WideAttenuation();
    playable.bus = bus.Value();
    playable.category = category.Value();
    auto sound = SoundSourceRef::TryCreate(fixture.allocator, playable);
    REQUIRE(sound);
    PlayOptions options;
    options.volume = Volume;
    options.pitch = Pitch;
    options.lowPassFrequency = LowPass;
    const Vec3d position = listenerPosition + Vec3d(0.0, Distance, 0.0);
    auto played = fixture.audio->PlayAtInScene(scene, sound.Value(), position, Move(options));
    auto flat = fixture.audio->Play2D(Sound(fixture.allocator, Looping(2)));
    REQUIRE(played && flat);
    REQUIRE(fixture.Frames(SettleFrames));

    const AudioPlaybackSnapshot* placed = Find(fixture, played.Value());
    REQUIRE(placed != nullptr);
    CHECK(placed->asset == FixedAsset(1));
    CHECK(placed->scene.index == scene.index && placed->scene.epoch == scene.epoch);
    CHECK(placed->positioned && placed->position == position);
    CHECK(Near(placed->distance, static_cast<float>(Distance)));
    CHECK(Near(placed->maxDistance, static_cast<float>(AudibleEdge)));
    CHECK(Near(placed->volume, Volume));
    CHECK(Near(placed->attenuation, 1.0f));
    CHECK(Near(placed->occlusionVolume, 1.0f) && Near(placed->focusVolume, 1.0f));
    CHECK(Near(placed->concurrencyScale, 1.0f));
    CHECK(Near(placed->pitch, Pitch));
    CHECK(Near(placed->lowPassHz, LowPass));
    CHECK(Near(placed->peak, SourceValue * Volume, ResampledTolerance));
    CHECK(placed->category == FixedAsset(CategoryKey));
    CHECK(placed->bus == FixedAsset(BusKey));

    const AudioPlaybackSnapshot* direct = Find(fixture, flat.Value());
    REQUIRE(direct != nullptr);
    CHECK(!direct->positioned && direct->maxDistance == 0.0f);
    CHECK(direct->category.IsNull() && direct->bus.IsNull());
    CHECK(Near(direct->peak, SourceValue));

    // 가청 거리의 가운데(falloff 절반)에서는 감쇠가 크기에 들어 있다.
    fixture.audio->SetSceneListener(
        scene, position + Vec3d((InnerRadius + AudibleEdge) * 0.5, 0.0, 0.0), Quatd::Identity());
    REQUIRE(fixture.Frames(SettleFrames));
    placed = Find(fixture, played.Value());
    REQUIRE(placed != nullptr);
    CHECK(placed->attenuation > 0.0f && placed->attenuation < 1.0f);
    CHECK(Near(placed->volume, Volume * placed->attenuation));
    CHECK(Near(placed->peak, SourceValue * Volume * placed->attenuation, ResampledTolerance));
    fixture.audio->EndInspection();
}

// emitter 재생은 emitter의 지금 자리이고, 듣는 자리는 리스너를 준 scene만 담는다.
TEST(EngineAudio_InspectionEmitterAndListener) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->BeginInspection());
    const AudioSceneId heard = fixture.audio->RegisterScene();
    const AudioSceneId silent = fixture.audio->RegisterScene();
    const Vec3d listenerPosition(0.0, 50.0, 0.0);
    fixture.audio->SetSceneListener(heard, listenerPosition, Quatd::Identity());
    auto emitter = fixture.audio->RegisterEmitter(heard, Vec3d());
    REQUIRE(emitter);
    SoundSpec spec = Looping(1);
    spec.attenuation = WideAttenuation();
    auto played =
        fixture.audio->PlayAttachedInScene(heard, emitter.Value(), Sound(fixture.allocator, spec));
    REQUIRE(played);
    const Vec3d moved(0.0, 150.0, 0.0);
    fixture.audio->UpdateEmitter(emitter.Value(), moved);
    REQUIRE(fixture.Frames(2));
    const AudioPlaybackSnapshot* playback = Find(fixture, played.Value());
    REQUIRE(playback != nullptr);
    CHECK(playback->positioned && playback->position == moved);
    CHECK(playback->emitter.slot == emitter.Value().slot &&
          playback->emitter.generation == emitter.Value().generation);
    CHECK(Near(playback->distance, 100.0f));

    const Span<const AudioListenerSnapshot> listeners = fixture.audio->ListenerSnapshots();
    REQUIRE(listeners.Size() == 1);
    CHECK(listeners[0].scene.index == heard.index && listeners[0].scene.epoch == heard.epoch);
    CHECK(listeners[0].place.position == listenerPosition);
    CHECK(listeners[0].reverbZone == 0);
    fixture.audio->UnregisterScene(silent);
    fixture.audio->EndInspection();
}

// 끝난 재생: 한 묶음 안에서 시작하고 끝난 재생(가청 거리 밖 one-shot)은 스냅숏에 없지만 끝은
// 남는다. serial은 이어지고 까닭과 에셋이 맞는다.
TEST(EngineAudio_InspectionPlaybackEnds) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->BeginInspection());
    const AudioSceneId scene = fixture.audio->RegisterScene();
    SoundSpec shot = Looping(1);
    shot.looping = false;
    shot.attenuation = WideAttenuation();
    auto unheard = fixture.audio->PlayAtInScene(scene, Sound(fixture.allocator, shot),
                                                Vec3d(AudibleEdge + 100.0, 0.0, 0.0));
    auto stopped = fixture.audio->Play2D(Sound(fixture.allocator, Looping(2)));
    REQUIRE(unheard && stopped);
    for (uint32 frame = 0; frame < SettleFrames; ++frame) {
        REQUIRE(fixture.Frame());
        CHECK(Find(fixture, unheard.Value()) == nullptr);
    }

    const AudioPlaybackEnd* first = FindEnd(fixture, unheard.Value());
    REQUIRE(first != nullptr);
    CHECK(first->reason == PlaybackEndReason::Inaudible);
    CHECK(first->asset == FixedAsset(1) && first->order == 1);
    CHECK(FindEnd(fixture, stopped.Value()) == nullptr);
    const uint64 seen = first->serial;

    REQUIRE(fixture.audio->Stop(stopped.Value(), 0));
    REQUIRE(fixture.Frames(SettleFrames));
    const AudioPlaybackEnd* second = FindEnd(fixture, stopped.Value());
    REQUIRE(second != nullptr);
    CHECK(second->reason == PlaybackEndReason::Stopped);
    CHECK(second->asset == FixedAsset(2) && second->serial == seen + 1);
    fixture.audio->EndInspection();
}

// 끝난 재생은 MaxPlaybackEnds까지 간직하고, 차면 오래된 절반을 버린다(serial은 이어진다).
TEST(EngineAudio_InspectionEndsAreBounded) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->BeginInspection());
    const AudioSceneId scene = fixture.audio->RegisterScene();
    SoundSpec shot = Looping(1);
    shot.looping = false;
    shot.attenuation = WideAttenuation();
    const SoundSourceRef sound = Sound(fixture.allocator, shot);
    constexpr uint32 PerFrame = 64;
    uint32 played = 0;
    while (played < MaxPlaybackEnds + PerFrame) {
        for (uint32 index = 0; index < PerFrame; ++index) {
            REQUIRE(
                fixture.audio->PlayAtInScene(scene, sound, Vec3d(AudibleEdge + 100.0, 0.0, 0.0)));
            ++played;
        }

        REQUIRE(fixture.Frame());
    }

    REQUIRE(fixture.Frames(SettleFrames));
    const Span<const AudioPlaybackEnd> ends = fixture.audio->PlaybackEnds();
    REQUIRE(ends.Size() != 0);
    CHECK(ends.Size() <= MaxPlaybackEnds);
    CHECK(ends[ends.Size() - 1].serial == played);
    for (usize index = 1; index < ends.Size(); ++index) {
        CHECK(ends[index].serial == ends[index - 1].serial + 1);
    }

    fixture.audio->EndInspection();
}

// 끄기: 나가는 소리와 잰 크기만 0이고 상태와 값은 그대로다. 같은 에셋을 다시 재생해도 꺼져 있고,
// 풀면 다시 들린다.
TEST(EngineAudio_InspectionMute) {
    if (!AuditionAvailable) {
        return;
    }

    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->BeginInspection());
    const SoundSourceRef sound = Sound(fixture.allocator, Looping(1));
    auto first = fixture.audio->Play2D(sound);
    REQUIRE(first);
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Near(OutputPeak(fixture), DirectLevel));

    REQUIRE(fixture.audio->SetSoundMuted(FixedAsset(1), true));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(OutputPeak(fixture) == 0.0f);
    const AudioPlaybackSnapshot* playback = Find(fixture, first.Value());
    REQUIRE(playback != nullptr);
    CHECK(playback->silenced && playback->activity == PlaybackActivity::Playing);
    CHECK(Near(playback->volume, 1.0f) && playback->peak == 0.0f);

    REQUIRE(fixture.audio->Stop(first.Value(), 0));
    auto again = fixture.audio->Play2D(sound);
    REQUIRE(again);
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(OutputPeak(fixture) == 0.0f);
    CHECK(SnapshotOf(fixture, again.Value()).silenced);

    REQUIRE(fixture.audio->SetSoundMuted(FixedAsset(1), false));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Near(OutputPeak(fixture), DirectLevel));
    CHECK(!SnapshotOf(fixture, again.Value()).silenced);
    fixture.audio->EndInspection();
}

// solo: 고른 에셋만 들린다. 끄기는 solo보다 앞선다. 모두 풀면 다 들린다. 들여다보기를 켜지 않아도
// 듣는다.
TEST(EngineAudio_InspectionSolo) {
    if (!AuditionAvailable) {
        return;
    }

    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SoundSpec quiet = Looping(2);
    quiet.value = SourceValue * 0.5f;
    REQUIRE(fixture.audio->Play2D(Sound(fixture.allocator, Looping(1))));
    REQUIRE(fixture.audio->Play2D(Sound(fixture.allocator, quiet)));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Near(OutputPeak(fixture), DirectLevel * 1.5f));

    REQUIRE(fixture.audio->SetSoundSolo(FixedAsset(2), true));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Near(OutputPeak(fixture), DirectLevel * 0.5f));
    REQUIRE(fixture.audio->SetSoundMuted(FixedAsset(2), true));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(OutputPeak(fixture) == 0.0f);

    fixture.audio->ClearMutesAndSolos();
    CHECK(fixture.audio->Audition().IsEmpty());
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Near(OutputPeak(fixture), DirectLevel * 1.5f));
}

// 끄기 목록의 오류와 상한이다.
TEST(EngineAudio_InspectionAuditionLimits) {
    SoundAudition audition;
    CHECK(audition.SetMuted(AssetId{}, true).Error() == ErrorCode::InvalidArgument);
    CHECK(audition.SetSolo(AssetId{}, true).Error() == ErrorCode::InvalidArgument);
    CHECK(!audition.Silences(FixedAsset(1)));
    for (uint32 index = 0; index < MaxAuditionSounds; ++index) {
        auto added = audition.SetMuted(FixedAsset(index + 1), true);
        REQUIRE(added);
        CHECK(added.Value());
    }

    // 있는 것을 다시 끄는 것은 바뀜이 아니고 상한에도 걸리지 않는다.
    auto repeated = audition.SetMuted(FixedAsset(1), true);
    REQUIRE(repeated);
    CHECK(!repeated.Value());
    CHECK(audition.SetMuted(FixedAsset(MaxAuditionSounds + 1), true).Error() ==
          ErrorCode::CapacityExceeded);
    auto removed = audition.SetMuted(FixedAsset(1), false);
    REQUIRE(removed);
    CHECK(removed.Value() && !audition.IsMuted(FixedAsset(1)));
    CHECK(audition.IsMuted(FixedAsset(MaxAuditionSounds)));

    audition.Clear();
    CHECK(audition.IsEmpty());
    REQUIRE(audition.SetSolo(FixedAsset(3), true));
    CHECK(!audition.Silences(FixedAsset(3)) && audition.Silences(FixedAsset(4)));
    // 에셋이 없는 소리도 solo가 있으면 끈다.
    CHECK(audition.Silences(AssetId{}));
}

// 콘솔: audio.mute·solo는 부를 때마다 뒤집고 audio.clearmutes가 모두 푼다. 에셋을 읽지 않는
// 실행에서 경로는 실패한다.
TEST(EngineAudio_InspectionConsoleCommands) {
    if (!AuditionAvailable) {
        return;
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    auto made = SharedPtr<Transcript>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(made);
    const SharedPtr<Transcript> transcript = Move(made.Value());
    const auto run = [&](StringView command, AssetId asset) noexcept {
        StringBuilder<> line(fixture.allocator);
        return line.TryAppendFormat("{} {}", command, asset) &&
               context.ExecuteConsoleLine(line.View(), transcript) && fixture.Frame();
    };
    const auto contains = [&](StringView text) noexcept {
        return transcript->text.View().Find(text, StringComparison::CaseSensitive) != IndexNone;
    };

    REQUIRE(run("audio.mute", FixedAsset(1)));
    CHECK(fixture.audio->Audition().IsMuted(FixedAsset(1)));
    CHECK(contains("Mute on for sound "));
    REQUIRE(run("audio.mute", FixedAsset(1)));
    CHECK(!fixture.audio->Audition().IsMuted(FixedAsset(1)));
    CHECK(contains("Mute off for sound "));
    REQUIRE(run("audio.solo", FixedAsset(2)));
    CHECK(fixture.audio->Audition().IsSolo(FixedAsset(2)));
    REQUIRE(context.ExecuteConsoleLine("audio.clearmutes", transcript));
    REQUIRE(fixture.Frame());
    CHECK(fixture.audio->Audition().IsEmpty());
    CHECK(contains("Cleared sound mutes and solos"));
    REQUIRE(context.ExecuteConsoleLine("audio.mute /Game/Missing", transcript));
    REQUIRE(fixture.Frame());
    CHECK(contains("audio.mute: command failed (NotReady)"));

    // 경로를 찾는 길을 주면 그것으로 찾는다.
    fixture.audio->SetSoundPathResolver(
        AudioEngineSubsystem::SoundPathResolver::CreateLambda([](StringView path) noexcept {
            return path == "/Game/Known" ? Result<AssetId>::Success(FixedAsset(3))
                                         : Result<AssetId>::Failure(ErrorCode::NotFound);
        }));
    REQUIRE(context.ExecuteConsoleLine("audio.mute /Game/Known", transcript));
    REQUIRE(context.ExecuteConsoleLine("audio.mute /Game/Missing", transcript));
    REQUIRE(fixture.Frame());
    CHECK(fixture.audio->Audition().IsMuted(FixedAsset(3)));
    CHECK(contains("audio.mute: command failed (NotFound)"));
}

// 설정 문맥을 나눠 쓰는 두 엔진: 나중 엔진이 명령을 받고, 그 엔진이 끝나면 남은 엔진이 다시 묶어
// 받는다.
TEST(EngineAudio_InspectionConsoleCommandsReturn) {
    if (!AuditionAvailable) {
        return;
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine first(DeterministicOptions(true), &context);
    REQUIRE(first.initialized);
    auto made = SharedPtr<Transcript>::TryMake(first.allocator, first.allocator);
    REQUIRE(made);
    const SharedPtr<Transcript> transcript = Move(made.Value());
    const auto mute = [&](uint64 asset) noexcept {
        StringBuilder<> line(first.allocator);
        return line.TryAppendFormat("audio.mute {}", FixedAsset(asset)) &&
               context.ExecuteConsoleLine(line.View(), transcript) && context.Sync();
    };

    // 호스트 옵션은 한 번만 등록할 수 있어 두 번째 엔진은 첫 엔진의 것을 쓴다.
    {
        Engine engine(first.allocator);
        EngineSubsystemType subsystems[1] = {AudioEngineSubsystemType()};
        EngineConfig config;
        config.modules = &test::ProcessModules();
        config.subsystems = Span<const EngineSubsystemType>(subsystems, 1);
        config.settings = &context;
        REQUIRE(engine.Initialize(config));
        AudioEngineSubsystem* second = engine.GetSubsystem<AudioEngineSubsystem>();
        REQUIRE(second != nullptr);
        REQUIRE(mute(1));
        CHECK(second->Audition().IsMuted(FixedAsset(1)));
        CHECK(!first.audio->Audition().IsMuted(FixedAsset(1)));
        REQUIRE(engine.Shutdown());
    }

    REQUIRE(mute(2));
    CHECK(!first.audio->Audition().IsMuted(FixedAsset(2)));
    first.audio->BindConsoleCommands();
    REQUIRE(mute(3));
    CHECK(first.audio->Audition().IsMuted(FixedAsset(3)));
}

} // namespace audio_inspection_tests_file
