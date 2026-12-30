#include "CuePlayTestSupport.h"

#include "../../EngineAudio/Tests/AudioEngineTestSupport.h"
#include "../../EngineAudio/Tests/CookedClipTestSupport.h"

#include <AbilityCues/SoundCueElement.generated.h>
#include <AbilityCues/SoundCueElement.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <Base/InitializerList.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioComponent.h>
#include <EngineAudio/AudioInspection.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <EngineAudio/EngineAudioTypes.h>
#include <Localization/CultureTag.h>

// 연출의 소리 항목 시험이다(Docs/Design/Abilities 8.4절). 소리는 오디오 엔진의 들여다보기로 본다.
namespace rocks::test {

namespace sound_cue_element_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::CuePlayScene;
using ability_test::EffectScene;
using engine_audio_test::AudioEngine;
using engine_audio_test::DeterministicOptions;
using List = AbilityCueList;

constexpr StringView Heavy = "Ability.Attack.Heavy";
constexpr float ClipLevel = 0.5f;
// 시험이 끝나기 전에 끝나지 않는 길이다.
constexpr uint32 LongClipFrames = engine_audio_test::TestRate * 2;
// 재생 요청이 오디오 쪽에 닿고 들여다본 값이 돌아오는 데 넉넉한 프레임 수다.
constexpr uint32 SettleFrames = 4;
constexpr double PlaceTolerance = 1e-6;
constexpr float ValueTolerance = 1e-5f;

void* FindAudio(const void* context, SubsystemKey key) noexcept {
    const AudioEngine& audio = *static_cast<const AudioEngine*>(context);
    return key == SubsystemKeyOf<AudioEngineSubsystem>()
               ? static_cast<EngineSubsystem*>(audio.audio)
               : nullptr;
}

// 소리 하나와 그것을 내는 연출이 있는 장면이다.
struct SoundCueScene {
    // hasDevice가 거짓이면 오디오 장치가 없는 실행이다.
    explicit SoundCueScene(List list, bool looping, bool hasDevice = true) noexcept
        : engine(DeterministicOptions(hasDevice)), audioType(AudioWorldSubsystem::Type()),
          scene(WorldKind::Game, Span<const WorldSubsystemType>(&audioType, 1),
                OuterSubsystemLookup{&FindAudio, &engine}),
          platform(
              engine_audio_test::ConstantPlatformData(scene.system, ClipLevel, LongClipFrames)) {
        if (!engine.initialized || platform.IsEmpty() ||
            !RegisterEngineAudioTypes(scene.world.modules) || !engine.audio->BeginInspection()) {
            platform::Fatal("Test audio could not be prepared");
        }

        sound = AddClip(looping, bulk);
        members[0] = scene.LastPackage();
        cueList = list;
    }

    // 연출을 만든다. 판으로 쓸 소리는 그 앞에 더한다.
    SoundCueElement& MakeCue() noexcept {
        cue = scene.Cue(Heavy, Span<const uint64>(members));
        SoundCueElement& element = scene.assets.AddElementOf<SoundCueElement>(cue, cueList);
        if (!element.sound.TryAssign(sound, StringView())) {
            platform::Fatal("Test cue could not refer to its sound");
        }

        return element;
    }

    // 오디오 엔진이 World보다 오래 살고, 켜진 재생이 에셋보다 먼저 끝난다.
    ~SoundCueScene() {
        scene.world.End();
        CHECK(engine.RunUntilIdle());
        engine.audio->EndInspection();
    }

    SoundCueScene(const SoundCueScene&) = delete;
    SoundCueScene& operator=(const SoundCueScene&) = delete;

    AssetId AddClip(bool looping, asset_test::TestBulkSource& source) noexcept {
        const ObjectHandle made = scene.assets.Representative(TypeIdOf<SoundClip>());
        SoundClip& clip = scene.assets.Get<SoundClip>(made);
        clip.platformData = source.Add(1, platform.View());
        clip.channelCount = 1;
        clip.sampleRate = engine_audio_test::TestRate;
        clip.frameCount = LongClipFrames;
        clip.looping = looping;
        scene.GiveBulk(source);
        return clip.Id();
    }

    void Open() noexcept {
        scene.Open();
        actor = scene.SpawnAt({});
        component = scene.world.Give(actor);
    }

    // 에셋까지 읽고 낸 다음, 들여다본 값이 돌아온 뒤다.
    bool Frame() noexcept {
        if (!scene.world.Frame()) {
            return false;
        }

        scene.Settle();
        return scene.world.Frame() && engine.Frames(SettleFrames);
    }

    Span<const AudioPlaybackSnapshot> Playing() const noexcept {
        return engine.audio->PlaybackSnapshots();
    }

    // actor에 붙은 소리다. 없으면 null이다.
    ObjectHandle Attached() noexcept {
        World& world = *scene.world.world;
        const ObjectHandle found = world.FindComponent<AudioComponent>(actor);
        return world.IsPendingDestroy(found) ? ObjectHandle() : found;
    }

    AudioEngine engine;
    WorldSubsystemType audioType;
    CuePlayScene scene;
    Array<uint8> platform;
    asset_test::TestBulkSource bulk;
    AssetId sound{};
    uint64 members[1] = {};
    List cueList = List::Executed;
    ObjectHandle cue;
    ObjectHandle actor;
    ObjectHandle component;
};

bool IsNear(float left, float right) noexcept {
    return platform::PlatformMath::Abs(left - right) < ValueTolerance;
}

} // namespace

// 크기에 따라 음량과 음높이가 정해지고, 놓아두는 소리에는 컴포넌트가 없다.
TEST(SoundCue_PlaysLouderWhenStronger) {
    struct Case {
        float magnitude;
        float volume;
        float pitch;
    };

    for (const Case& each :
         {Case{0.0f, 0.2f, 1.5f}, Case{0.5f, 0.6f, 1.0f}, Case{1.0f, 1.0f, 0.5f}}) {
        SoundCueScene test(List::Executed, false);
        SoundCueElement& element = test.MakeCue();
        element.volume.minimum = 0.2f;
        element.volume.maximum = 1.0f;
        element.pitch.minimum = 1.5f;
        element.pitch.maximum = 0.5f;
        test.Open();
        AbilityCueParameters parameters;
        parameters.normalizedMagnitude = each.magnitude;
        parameters.location = Vec3d(1.0, 2.0, 3.0);
        test.scene.Execute(test.component, Heavy, parameters);
        REQUIRE(test.Frame());
        REQUIRE(test.Playing().Size() == 1);
        const AudioPlaybackSnapshot& played = test.Playing()[0];
        CHECK(played.asset == test.sound && played.component.IsNull());
        CHECK(IsNear(played.volume, each.volume) && IsNear(played.pitch, each.pitch));
        CHECK(played.peak > 0.0f);
        CHECK(test.Attached().IsNull());
    }
}

// 붙은 소리는 낸 자리와의 간격으로 대상을 따라가고, 정한 회전을 지킨다.
TEST(SoundCue_FollowsTheTarget) {
    SoundCueScene test(List::Executed, false);
    SoundCueElement& element = test.MakeCue();
    element.volume.minimum = 0.0f;
    element.volume.maximum = 0.5f;
    CuePlacement& placement = test.scene.assets.EditCue(test.cue).placement;
    placement.attach = CueAttach::Target;
    placement.overrideRotation = true;
    placement.rotation = Rotator<double>{0.0, 90.0, 0.0};
    const Quatd kept = placement.rotation.ToQuaternion();
    test.Open();
    test.scene.MoveTo(test.actor, Vec3d(10.0, 0.0, 0.0));
    AbilityCueParameters parameters;
    parameters.location = Vec3d(10.0, 5.0, 0.0);
    test.scene.Execute(test.component, Heavy, parameters);
    REQUIRE(test.Frame());

    const ObjectHandle attached = test.Attached();
    REQUIRE(!attached.IsNull());
    const AudioComponent& sounding = test.scene.world.Get<AudioComponent>(attached);
    CHECK(sounding.autoDestroy && sounding.volumeMultiplier == 0.5f);
    CHECK(sounding.WorldLocation().Equals(Vec3d(10.0, 5.0, 0.0), PlaceTolerance));
    test.scene.MoveTo(test.actor, Vec3d(110.0, 0.0, 0.0));
    CHECK(sounding.WorldLocation().Equals(Vec3d(110.0, 5.0, 0.0), PlaceTolerance));
    CHECK(sounding.WorldQuaternion().Equals(kept, PlaceTolerance));
    REQUIRE(test.Playing().Size() == 1);
    CHECK(test.Playing()[0].component == attached && IsNear(test.Playing()[0].volume, 0.5f));
}

// 끄면 fadeOutMs에 걸쳐 줄어든 뒤 끝난다. 붙은 소리는 컴포넌트도 사라진다.
TEST(SoundCue_FadesOutWithTheCue) {
    constexpr float FadeMs = 200.0f;
    // 200 ms는 9600 frame이고, 프레임 하나가 512를 흘린다. 중간과 넉넉히 지난 때를 본다.
    constexpr uint32 MiddleFrames = 8;
    constexpr uint32 EndFrames = 16;
    for (const CueAttach attach : {CueAttach::None, CueAttach::Target}) {
        SoundCueScene test(List::Loop, true);
        test.MakeCue().fadeOutMs = FadeMs;
        test.scene.assets.EditCue(test.cue).placement.attach = attach;
        test.Open();
        const AbilityCueHandle cue = test.scene.Start(test.component, Heavy);
        REQUIRE(test.Frame());
        REQUIRE(test.engine.Frames(MiddleFrames + EndFrames));
        REQUIRE(test.Playing().Size() == 1);
        CHECK(test.Playing()[0].activity == PlaybackActivity::Playing);
        CHECK(test.Attached().IsNull() == (attach == CueAttach::None));

        test.scene.Remove(test.component, cue);
        REQUIRE(test.scene.world.Frame() && test.engine.Frames(MiddleFrames));
        REQUIRE(test.Playing().Size() == 1);
        CHECK(test.Playing()[0].activity == PlaybackActivity::Stopping);
        REQUIRE(test.engine.Frames(EndFrames));
        CHECK(test.Playing().IsEmpty());
        REQUIRE(test.scene.world.Frame() && test.scene.world.Frame());
        CHECK(test.Attached().IsNull());
    }
}

// 시간이 0이어도 갑자기 자르지 않는다.
TEST(SoundCue_NeverCutsTheSoundOff) {
    SoundCueScene test(List::Loop, true);
    test.MakeCue().fadeOutMs = 0.0f;
    test.Open();
    const AbilityCueHandle cue = test.scene.Start(test.component, Heavy);
    REQUIRE(test.Frame());
    test.scene.Remove(test.component, cue);
    // 첫 프레임에 멈추라고 전하고, 그때 들여다본 값은 다음 프레임에 온다. 줄어드는 중이다.
    REQUIRE(test.scene.world.Frame() && test.engine.Frames(2));
    REQUIRE(test.Playing().Size() == 1);
    CHECK(test.Playing()[0].activity == PlaybackActivity::Stopping);
    REQUIRE(test.engine.Frames(SettleFrames));
    CHECK(test.Playing().IsEmpty());
    CHECK(test.engine.audio->PlaybackEnds().Size() == 1);
}

// 켜 둔 소리는 대상이 사라지면 끝난다. World가 먼저 끝나는 것은 장면이 끝날 때 본다.
TEST(SoundCue_StopsWhenTheTargetGoes) {
    for (const CueAttach attach : {CueAttach::None, CueAttach::Target}) {
        SoundCueScene test(List::Loop, true);
        test.MakeCue().fadeOutMs = 0.0f;
        test.scene.assets.EditCue(test.cue).placement.attach = attach;
        test.Open();
        (void)test.scene.Start(test.component, Heavy);
        REQUIRE(test.Frame());
        REQUIRE(test.Playing().Size() == 1);
        REQUIRE(test.scene.world.world->DestroyActor(test.actor));
        REQUIRE(test.scene.world.Frame() && test.scene.world.Frame());
        REQUIRE(test.engine.Frames(SettleFrames));
        CHECK(test.Playing().IsEmpty());

        const ObjectHandle other = test.scene.world.Give(test.scene.SpawnAt({}));
        (void)test.scene.Start(other, Heavy);
        REQUIRE(test.Frame());
        CHECK(test.Playing().Size() == 1);
    }
}

// 동시에 낼 수 있는 수가 차면 조용히 넘어간다.
TEST(SoundCue_IsQuietWhenTooManySoundsPlay) {
    // 오디오 엔진이 소리를 놓을 때까지 산다.
    SystemAllocator fillerMemory;
    SoundCueScene test(List::Loop, true);
    (void)test.MakeCue();
    test.scene.assets.EditCue(test.cue).placement.attach = CueAttach::Target;
    test.Open();
    const SoundSourceRef filler = engine_audio_test::MakeSound(
        fillerMemory, engine_audio_test::MakeConstantPcm(fillerMemory, ClipLevel, LongClipFrames),
        true);
    auto& audio = *test.scene.world.world->GetSubsystem<AudioWorldSubsystem>();
    uint32 filled = 0;
    while (filled <= MaxPlaybacks && audio.Play2D(filler).IsOk()) {
        ++filled;
    }

    REQUIRE(filled == MaxPlaybacks);
    AbilityLogs logs;
    const AbilityCueHandle cue = test.scene.Start(test.component, Heavy);
    REQUIRE(test.scene.world.Frame());
    test.scene.Settle();
    REQUIRE(test.scene.world.Frame());
    CHECK(test.Attached().IsNull());
    test.scene.Remove(test.component, cue);
    REQUIRE(test.scene.world.Frame());
    CHECK(logs.Took(0));
}

TEST(SoundCue_RefusesALoopInAOneShotList) {
    SoundCueScene test(List::Executed, true);
    (void)test.MakeCue();
    test.Open();
    AbilityLogs logs;
    test.scene.Execute(test.component, Heavy);
    REQUIRE(test.Frame());
    CHECK(test.Playing().IsEmpty());
    CHECK(logs.Took(0, 1, "could not play executed 0: a looping sound must be in the loop list"));
    test.scene.Execute(test.component, Heavy);
    REQUIRE(test.Frame());
    CHECK(logs.Took(0));
}

// 한 번짜리 소리는 켜 두는 목록에 있어도 된다. 끌 때 이미 끝났으면 아무 일도 없다.
TEST(SoundCue_AllowsAOneShotInTheLoopList) {
    SoundCueScene test(List::Loop, false);
    (void)test.MakeCue();
    test.Open();
    const AbilityCueHandle cue = test.scene.Start(test.component, Heavy);
    REQUIRE(test.Frame());
    CHECK(test.Playing().Size() == 1);
    REQUIRE(test.engine.Frames(LongClipFrames / engine_audio_test::PumpFrames + SettleFrames));
    CHECK(test.Playing().IsEmpty());
    AbilityLogs logs;
    test.scene.Remove(test.component, cue);
    REQUIRE(test.scene.world.Frame());
    CHECK(logs.Took(0));
}

// 읽은 뒤 언어를 바꿔도 읽은 판을 낸다.
TEST(SoundCue_PlaysTheLoadedLanguage) {
    SoundCueScene test(List::Executed, false);
    asset_test::TestBulkSource koreanBulk;
    const AssetId korean = test.AddClip(false, koreanBulk);
    REQUIRE(test.scene.cooked.MakeVariant(test.members[0], "ko", test.scene.LastPackage()));
    (void)test.MakeCue();
    test.scene.Publish();
    auto ko = CultureTag::Parse("ko");
    auto en = CultureTag::Parse("en");
    REQUIRE(ko && en && test.scene.cooked.manager->SetAssetCulture(ko.Value()));
    test.scene.Settle();
    test.actor = test.scene.SpawnAt({});
    test.component = test.scene.world.Give(test.actor);

    test.scene.Execute(test.component, Heavy);
    REQUIRE(test.Frame());
    REQUIRE(test.Playing().Size() == 1);
    CHECK(test.Playing()[0].asset == korean);
    REQUIRE(test.scene.cooked.manager->SetAssetCulture(en.Value()));
    test.scene.Execute(test.component, Heavy);
    REQUIRE(test.Frame());
    REQUIRE(test.Playing().Size() == 2);
    CHECK(test.Playing()[0].asset == korean && test.Playing()[1].asset == korean);
}

// 장치가 없는 실행에서는 조용히 넘어가고 붙이려던 컴포넌트도 남지 않는다.
TEST(SoundCue_IsQuietWithoutADevice) {
    for (const CueAttach attach : {CueAttach::None, CueAttach::Target}) {
        SoundCueScene test(List::Loop, true, false);
        (void)test.MakeCue();
        test.scene.assets.EditCue(test.cue).placement.attach = attach;
        test.Open();
        AbilityLogs logs;
        const AbilityCueHandle cue = test.scene.Start(test.component, Heavy);
        REQUIRE(test.Frame());
        CHECK(test.Playing().IsEmpty() && test.Attached().IsNull());
        test.scene.Remove(test.component, cue);
        REQUIRE(test.scene.world.Frame());
        CHECK(logs.Took(0));
    }
}

} // namespace sound_cue_element_tests_file

} // namespace rocks::test
