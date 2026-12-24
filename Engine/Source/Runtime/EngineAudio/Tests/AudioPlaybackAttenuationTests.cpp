#include "AudioEngineTestSupport.h"

#include <Audio/Panner.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <EngineAudio/AudioOcclusionQuery.h>
#include <TestSupport/Test.h>

// AU11b 재생 단위 감쇠 시험이다(Docs/Design/AudioSystem 3.63.6절 1·2): PlayOptions::attenuation이
// 사운드의 감쇠를 이기는지, 감쇠 없는 사운드·2D 재생·범위 밖 값, 재생 중 바꾸기와 되돌리기, 차폐
// 풀기, 가상 재생의 복귀를 본다. Inline 제어 + Manual 렌더라 시간 대기가 없다.
using namespace rocks;
namespace audio_playback_attenuation_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr uint32 SettleFrames = 6;
constexpr float SourceLevel = 0.5f;
constexpr float DirectLevel = SourceLevel * audio::MonoUpmixLinearGain;
constexpr float LevelTolerance = 1.0e-3f;
constexpr float InnerRadius = 100.0f;
constexpr double SourceDistance = 300.0;
// InnerRadius 밖 200 cm에 있는 소리를 절반과 4분의 1로 줄이는 falloff 거리다(Linear).
constexpr float HalfFalloff = 400.0f;
constexpr float QuarterFalloff = 800.0f / 3.0f;

// 방향 없는(2D 출력) 선형 감쇠다.
SoundAttenuation Falloff(float distance) noexcept {
    SoundAttenuation attenuation;
    attenuation.spatialize = false;
    attenuation.shapeExtents.x = InnerRadius;
    attenuation.distance.falloffDistance = distance;
    return attenuation;
}

SoundAttenuationRef MakeAttenuation(Allocator& allocator, const SoundAttenuation& value) noexcept {
    auto made = SharedPtr<SoundAttenuation>::TryMake(allocator, value);
    return made ? SoundAttenuationRef(Move(made.Value())) : SoundAttenuationRef{};
}

struct AttenuationScene {
    AttenuationScene() noexcept : fixture(DeterministicOptions(true)), chunk(fixture.allocator) {
        ready = fixture.initialized && chunk.TryResize(static_cast<usize>(PumpFrames) * 2);
        if (ready) {
            scene = fixture.audio->RegisterScene();
            pcm = MakeConstantPcm(fixture.allocator, SourceLevel, TestRate);
        }
    }

    SoundSourceRef Sound(const Optional<SoundAttenuation>& attenuation = {}) noexcept {
        return MakeSound(fixture.allocator, pcm, true, 0, 0, attenuation);
    }

    PlaybackHandle PlayAway(const SoundSourceRef& sound, SoundAttenuationRef attenuation) noexcept {
        PlayOptions options;
        options.attenuation = Move(attenuation);
        auto played = fixture.audio->PlayAtInScene(scene, sound, Vec3d(SourceDistance, 0.0, 0.0),
                                                   Move(options));
        return played ? played.Value() : PlaybackHandle{};
    }

    // frame을 돌린 뒤의 출력이 level인가다.
    bool Hears(float level) noexcept {
        return fixture.Frames(SettleFrames) &&
               math::Abs(CapturePeak(fixture, chunk).left - level) < LevelTolerance;
    }

    bool Set(PlaybackHandle handle, SoundAttenuationRef attenuation) noexcept {
        return fixture.audio->SetPlaybackAttenuation(handle, Move(attenuation)).IsOk();
    }

    AudioEngine fixture;
    Array<float> chunk;
    AudioSceneId scene;
    SharedPtr<const SoundPcm> pcm;
    bool ready = false;
};

class BlockedQuery final : public AudioOcclusionQuery {
public:
    bool IsOccluded(const Vec3d&, const Vec3d&, uint64) noexcept override {
        return true;
    }
};

} // namespace

// 재생 단위 감쇠가 사운드의 감쇠를 이긴다. 감쇠 없는 사운드도 공간에 놓인다.
TEST(EngineAudio_PlaybackAttenuationReplacesSoundAttenuation) {
    AttenuationScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.fixture.allocator;
    const PlaybackHandle sound = scene.PlayAway(scene.Sound(Falloff(HalfFalloff)), {});
    REQUIRE(sound.IsValid());
    CHECK(scene.Hears(DirectLevel * 0.5f));
    REQUIRE(scene.fixture.audio->Stop(sound, 0));

    const SoundAttenuationRef quarter = MakeAttenuation(allocator, Falloff(QuarterFalloff));
    const PlaybackHandle own = scene.PlayAway(scene.Sound(Falloff(HalfFalloff)), quarter);
    REQUIRE(own.IsValid());
    CHECK(scene.Hears(DirectLevel * 0.25f));
    REQUIRE(scene.fixture.audio->Stop(own, 0));

    REQUIRE(scene.PlayAway(scene.Sound(), quarter).IsValid());
    CHECK(scene.Hears(DirectLevel * 0.25f));
    (void)scene.fixture.RunUntilIdle();
}

// 2D 재생은 재생 단위 감쇠를 쓰지 않고, 범위 밖 값은 거부한다.
TEST(EngineAudio_PlaybackAttenuationIgnoredIn2DAndValidated) {
    AttenuationScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.fixture.allocator;
    PlayOptions options;
    options.attenuation = MakeAttenuation(allocator, Falloff(QuarterFalloff));
    auto played = scene.fixture.audio->Play2DInScene(scene.scene, scene.Sound(), Move(options));
    REQUIRE(played);
    CHECK(scene.Hears(DirectLevel));
    CHECK(scene.Set(played.Value(), MakeAttenuation(allocator, Falloff(QuarterFalloff))));
    CHECK(scene.Hears(DirectLevel));

    const SoundAttenuationRef broken = MakeAttenuation(allocator, Falloff(-1.0f));
    PlayOptions wrong;
    wrong.attenuation = broken;
    CHECK(scene.fixture.audio
              ->PlayAtInScene(scene.scene, scene.Sound(), Vec3d(SourceDistance, 0.0, 0.0),
                              Move(wrong))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(scene.fixture.audio->SetPlaybackAttenuation(played.Value(), broken).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.fixture.audio->SetPlaybackAttenuation(PlaybackHandle{}, {}).Error() ==
          ErrorCode::InvalidArgument);
    (void)scene.fixture.RunUntilIdle();
}

// 재생 중 바꾼 감쇠는 바로 들리고, 빈 참조가 사운드의 감쇠로 되돌린다.
TEST(EngineAudio_PlaybackAttenuationChangesWhilePlaying) {
    AttenuationScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.fixture.allocator;
    const PlaybackHandle playback = scene.PlayAway(scene.Sound(Falloff(HalfFalloff)), {});
    REQUIRE(playback.IsValid());
    CHECK(scene.Hears(DirectLevel * 0.5f));
    CHECK(scene.Set(playback, MakeAttenuation(allocator, Falloff(QuarterFalloff))));
    CHECK(scene.Hears(DirectLevel * 0.25f));
    CHECK(scene.Set(playback, {}));
    CHECK(scene.Hears(DirectLevel * 0.5f));
    REQUIRE(scene.fixture.audio->Stop(playback, 0));

    // 돌아갈 감쇠가 사운드에 없으면 지금 값을 둔다.
    const PlaybackHandle own =
        scene.PlayAway(scene.Sound(), MakeAttenuation(allocator, Falloff(QuarterFalloff)));
    CHECK(scene.Hears(DirectLevel * 0.25f));
    CHECK(scene.Set(own, {}));
    CHECK(scene.Hears(DirectLevel * 0.25f));
    REQUIRE(scene.fixture.audio->Stop(own, 0));

    // 감쇠 없이 시작한 재생은 2D 그대로다. 끝난 재생은 할 일이 없다.
    const PlaybackHandle flat = scene.PlayAway(scene.Sound(), {});
    CHECK(scene.Set(flat, MakeAttenuation(allocator, Falloff(QuarterFalloff))));
    CHECK(scene.Hears(DirectLevel));
    CHECK(scene.Set(own, MakeAttenuation(allocator, Falloff(QuarterFalloff))));
    (void)scene.fixture.RunUntilIdle();
}

// 가청 거리 밖이라 가상인 loop는 더 멀리 들리는 감쇠를 받으면 돌아온다.
TEST(EngineAudio_PlaybackAttenuationRealizesVirtualPlayback) {
    AttenuationScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.fixture.allocator;
    const PlaybackHandle playback = scene.PlayAway(scene.Sound(Falloff(InnerRadius)), {});
    REQUIRE(playback.IsValid());
    CHECK(scene.Hears(0.0f));
    CHECK(scene.fixture.audio->ControlStats().virtualizations == 1);
    CHECK(scene.Set(playback, MakeAttenuation(allocator, Falloff(HalfFalloff))));
    CHECK(scene.Hears(DirectLevel * 0.5f));
    (void)scene.fixture.RunUntilIdle();
}

// 차폐된 소리에 차폐 없는 감쇠를 주면 바로 풀린다.
TEST(EngineAudio_PlaybackAttenuationWithoutOcclusionClearsOcclusion) {
    AttenuationScene scene;
    REQUIRE(scene.ready);
    BlockedQuery query;
    scene.fixture.audio->SetSceneOcclusionQuery(scene.scene, &query);
    SoundAttenuation occluded = Falloff(HalfFalloff);
    occluded.enableOcclusion = true;
    occluded.occlusionVolumeAttenuation = 0.5f;
    const PlaybackHandle playback =
        scene.PlayAway(scene.Sound(), MakeAttenuation(scene.fixture.allocator, occluded));
    REQUIRE(playback.IsValid());
    CHECK(scene.Hears(DirectLevel * 0.25f));
    CHECK(scene.Set(playback, MakeAttenuation(scene.fixture.allocator, Falloff(HalfFalloff))));
    CHECK(scene.Hears(DirectLevel * 0.5f));
    (void)scene.fixture.RunUntilIdle();
}

} // namespace audio_playback_attenuation_tests_file
