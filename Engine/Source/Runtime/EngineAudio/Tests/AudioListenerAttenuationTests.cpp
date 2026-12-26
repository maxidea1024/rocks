#include "AudioEngineTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <EngineAudio/AudioListenerPlace.h>
#include <EngineAudio/AudioOcclusionQuery.h>
#include <EngineAudio/AudioSpatialization.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 거리를 잴 자리를 리스너와 따로 정하는 시험이다(Docs/Design/AudioSystem 3.64.5절 AU12b). 거리로
// 정하는 값만 바뀌고 방향으로 정하는 값은 바뀌지 않는다.
using namespace rocks;
namespace audio_listener_attenuation_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr uint32 SettleFrames = 6;
// 기본 감쇠(구, 안쪽 400 + falloff 3600)의 최대 가청 거리다(cm).
constexpr double AudibleEdge = 4000.0;
constexpr Vec3d Far(AudibleEdge * 4.0, 0.0, 0.0);

class RecordingQuery final : public AudioOcclusionQuery {
public:
    bool IsOccluded(const Vec3d&, const Vec3d& listener, uint64) noexcept override {
        heardFrom = listener;
        ++calls;
        return false;
    }

    Vec3d heardFrom;
    uint32 calls = 0;
};

SoundSourceRef Loop(Allocator& allocator, const SoundAttenuation& attenuation,
                    const SoundConcurrencyEntry* limit = nullptr) noexcept {
    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(allocator, 0.2f, TestRate);
    playable.looping = true;
    playable.virtualizationMode = SoundVirtualizationMode::Restart;
    playable.attenuation = attenuation;
    if (limit != nullptr) {
        playable.concurrency[playable.concurrencyCount++] = *limit;
    }

    auto made = SoundSourceRef::TryCreate(allocator, playable);
    return made ? made.Value() : SoundSourceRef{};
}

const AudioPlaybackSnapshot* Find(AudioEngine& fixture, PlaybackHandle handle) noexcept {
    for (const AudioPlaybackSnapshot& playback : fixture.audio->PlaybackSnapshots()) {
        if (playback.handle == handle) {
            return &playback;
        }
    }

    return nullptr;
}

} // namespace

// 거리 감쇠와 공기 흡수는 따로 준 자리에서, 방위각과 앙각과 비공간화 비율은 리스너에서 구한다.
TEST(EngineAudio_ListenerAttenuationSpatialParams) {
    SoundAttenuation attenuation;
    attenuation.attenuateWithLowPass = true;
    attenuation.nonSpatializedRadiusStart = 5000.0f;
    const Vec3d source(0.0, 2000.0, 500.0);
    const Vec3d body(0.0, 1000.0, 500.0);
    for (const uint32 channels : {1u, 2u}) {
        const auto at = [&](const Vec3d& listener, const Optional<Vec3d>& measured) noexcept {
            return ComputeSpatialParams(attenuation, channels, listener, Quatd::Identity(), source,
                                        Quatd::Identity(), 1.0f, measured);
        };
        const SpatialParams camera = at(Vec3d(), {});
        const SpatialParams same = at(Vec3d(), Vec3d());
        const SpatialParams near = at(body, {});
        const SpatialParams split = at(Vec3d(), body);
        CHECK(same.attenuationGain == camera.attenuationGain);
        CHECK(same.lowPassHz == camera.lowPassHz && same.highPassHz == camera.highPassHz);
        CHECK(split.attenuationGain == near.attenuationGain);
        CHECK(split.attenuationGain > camera.attenuationGain);
        CHECK(split.lowPassHz == near.lowPassHz && split.highPassHz == near.highPassHz);
        CHECK(split.azimuthDegrees == camera.azimuthDegrees);
        CHECK(split.rightAzimuthDegrees == camera.rightAzimuthDegrees);
        CHECK(split.elevationDegrees == camera.elevationDegrees);
        CHECK(split.nonSpatializedAmount == camera.nonSpatializedAmount);
    }
}

// 리스너가 가청 거리 밖이어도 거리를 재는 자리가 가까우면 들리고, 멀어지면 바로 가상이 된다.
TEST(EngineAudio_ListenerAttenuationDecidesAudibility) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->BeginInspection());
    const AudioSceneId scene = fixture.audio->RegisterScene();
    fixture.audio->SetSceneListener(scene, Far, Quatd::Identity());
    const Vec3d body(100.0, 0.0, 0.0);
    fixture.audio->SetSceneListenerAttenuation(scene, body);
    auto played =
        fixture.audio->PlayAtInScene(scene, Loop(fixture.allocator, SoundAttenuation()), Vec3d());
    REQUIRE(played);
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(fixture.audio->ControlStats().virtualPlaybacks == 0);
    CHECK(fixture.audio->ControlStats().activeVoices == 1);
    const AudioPlaybackSnapshot* playback = Find(fixture, played.Value());
    REQUIRE(playback != nullptr);
    CHECK(math::Abs(playback->distance - 100.0f) < 1.0e-3f && playback->attenuation == 1.0f);
    REQUIRE(fixture.audio->ListenerSnapshots().Size() == 1);
    const AudioListenerPlace& place = fixture.audio->ListenerSnapshots()[0].place;
    CHECK(place.position == Far && place.attenuationPosition.HasValue());
    CHECK(place.DistancePosition() == body);

    // 비우면 리스너에서 잰다.
    fixture.audio->SetSceneListenerAttenuation(scene, {});
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(fixture.audio->ControlStats().virtualPlaybacks == 1);
    // 거리를 재는 자리만 크게 움직여도 그 묶음에 검사해 다시 들린다.
    fixture.audio->SetSceneListenerAttenuation(scene, body);
    REQUIRE(fixture.Frames(3));
    CHECK(fixture.audio->ControlStats().virtualPlaybacks == 0);
    fixture.audio->EndInspection();
}

// 가장 먼 것을 멈추는 동시 발음 제한도 그 자리에서 잰다.
TEST(EngineAudio_ListenerAttenuationRanksConcurrency) {
    SoundConcurrencyEntry limit;
    limit.key = 1;
    limit.settings.resolutionRule = SoundConcurrencyRule::StopFarthestThenPreventNew;
    limit.settings.maxCount = 1;
    const Vec3d left(-1000.0, 0.0, 0.0);
    const Vec3d right(1000.0, 0.0, 0.0);
    for (const bool split : {false, true}) {
        AudioEngine fixture(DeterministicOptions(true));
        REQUIRE(fixture.initialized);
        const AudioSceneId scene = fixture.audio->RegisterScene();
        // 리스너는 left 옆이고, 거리를 재는 자리는 right 옆이다.
        fixture.audio->SetSceneListener(scene, left, Quatd::Identity());
        if (split) {
            fixture.audio->SetSceneListenerAttenuation(scene, right);
        }

        const SoundSourceRef sound = Loop(fixture.allocator, SoundAttenuation(), &limit);
        auto first = fixture.audio->PlayAtInScene(scene, sound, left);
        REQUIRE(first);
        REQUIRE(fixture.Frames(SettleFrames));
        REQUIRE(fixture.audio->BeginInspection());
        auto second = fixture.audio->PlayAtInScene(scene, sound, right);
        REQUIRE(second);
        REQUIRE(fixture.Frames(SettleFrames * 2));
        // 가까운 쪽 하나만 voice를 가진다.
        CHECK(fixture.audio->ControlStats().activeVoices == 1);
        const AudioPlaybackSnapshot* kept = Find(fixture, split ? second.Value() : first.Value());
        REQUIRE(kept != nullptr);
        CHECK(kept->peak > 0.0f);
        fixture.audio->EndInspection();
    }
}

// 우선순위의 거리는 따로 정한 자리에서 재고, focus는 듣는 자리에서 본다.
TEST(EngineAudio_ListenerAttenuationPriorityAndFocus) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->BeginInspection());
    const AudioSceneId scene = fixture.audio->RegisterScene();
    fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());
    SoundAttenuation attenuation;
    attenuation.enablePriorityAttenuation = true;
    attenuation.priorityAttenuationMin = 1.0f;
    attenuation.priorityAttenuationMax = 0.0f;
    attenuation.priorityAttenuationDistanceMin = 0.0f;
    attenuation.priorityAttenuationDistanceMax = 2000.0f;
    attenuation.enableListenerFocus = true;
    attenuation.nonFocusVolumeAttenuation = 0.25f;
    const Vec3d source(1000.0, 0.0, 0.0);
    auto played = fixture.audio->PlayAtInScene(scene, Loop(fixture.allocator, attenuation), source);
    REQUIRE(played);
    const auto shows = [&](float priority, float focusVolume) noexcept {
        if (!fixture.Frames(SettleFrames)) {
            return false;
        }

        const AudioPlaybackSnapshot* playback = Find(fixture, played.Value());
        return playback != nullptr && math::Abs(playback->priority - priority) < 1.0e-4f &&
               math::Abs(playback->focusVolume - focusVolume) < 1.0e-4f;
    };
    CHECK(shows(0.5f, 1.0f));
    // 소리의 뒤편 500 cm다. 그 자리에서 보면 소리가 등 뒤지만 focus는 듣는 자리의 것이다.
    fixture.audio->SetSceneListenerAttenuation(scene, source + Vec3d(500.0, 0.0, 0.0));
    CHECK(shows(0.75f, 1.0f));
    fixture.audio->SetSceneListener(scene, Vec3d(),
                                    Rotator<double>(0.0, 180.0, 0.0).ToQuaternion());
    CHECK(shows(0.75f, 0.25f));
    fixture.audio->SetSceneListenerAttenuation(scene, {});
    CHECK(shows(0.5f, 0.25f));
    fixture.audio->EndInspection();
}

// 차폐는 듣는 자리에서 본다.
TEST(EngineAudio_ListenerAttenuationKeepsOcclusion) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const AudioSceneId scene = fixture.audio->RegisterScene();
    RecordingQuery query;
    fixture.audio->SetSceneOcclusionQuery(scene, &query);
    const Vec3d camera(0.0, 300.0, 0.0);
    fixture.audio->SetSceneListener(scene, camera, Quatd::Identity());
    fixture.audio->SetSceneListenerAttenuation(scene, Vec3d(100.0, 0.0, 0.0));
    SoundAttenuation attenuation;
    attenuation.enableOcclusion = true;
    REQUIRE(fixture.audio->PlayAtInScene(scene, Loop(fixture.allocator, attenuation), Vec3d()));
    CHECK(query.calls == 1 && query.heardFrom == camera);
    query.heardFrom = Vec3d();
    // 검사 간격을 넘긴 요청도 그렇다.
    for (uint32 frame = 0; frame < MaxTestFrames && query.calls < 2; ++frame) {
        REQUIRE(fixture.Frame());
    }

    CHECK(query.calls == 2 && query.heardFrom == camera);
}

// 낡은 scene과 비유한 값은 무시하고, 새로 잡은 scene은 앞 scene의 자리를 물려받지 않는다.
TEST(EngineAudio_ListenerAttenuationIgnoresBadValues) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const AudioSceneId scene = fixture.audio->RegisterScene();
    const Vec3d body(1.0, 2.0, 3.0);
    fixture.audio->SetSceneListenerAttenuation(scene, body);
    fixture.audio->SetSceneListenerAttenuation(
        scene, Vec3d(platform::PlatformMath::Infinity<double>(), 0.0, 0.0));
    CHECK(fixture.audio->SceneListener(scene).DistancePosition() == body);
    fixture.audio->UnregisterScene(scene);
    fixture.audio->SetSceneListenerAttenuation(scene, body);
    CHECK(!fixture.audio->SceneListener(scene).attenuationPosition);
    const AudioSceneId next = fixture.audio->RegisterScene();
    CHECK(next.index == scene.index && !fixture.audio->SceneListener(next).attenuationPosition);
}

} // namespace audio_listener_attenuation_tests_file
