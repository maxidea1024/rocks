#include "AudioEngineTestSupport.h"

#include <Audio/AudioGenerator.h>
#include <AudioAssets/SoundSubtitles.h>
#include <Base/InitializerList.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioComponent.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <EngineAudio/SubtitleWorldSubsystem.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// AU10g2 재생과 자막 시험이다(Docs/Design/AudioSystem 3.59.3·3.59.6절): 뜨고 지는 때, 재생마다
// 따로, 길이·지연·시작 위치, 일시정지, 우선순위·종류·Revision, 억제·덮어쓰기·CVar, 코드 자막,
// 들리지 않는 대사 유지. Inline 제어 + Manual 렌더로 프레임·Pump만으로 순서를 만든다. World 시간은
// 프레임마다 1/60초(고정)다.
namespace rocks::engine_audio_test::audio_subtitle_tests_file {

namespace {

constexpr uint32 OneSecond = TestRate;
// 재생 요청 뒤 Started가 전달되기에 넉넉한 프레임 수다.
constexpr uint32 StartFrames = 4;
// 짧은 자막 길이(초)와 그보다 긴 프레임 수(60 fps)다.
constexpr float ShortSeconds = 0.25f;
constexpr uint32 PastShortFrames = 20;
// 가청 거리(기본 감쇠 4000 cm) 밖이다.
constexpr double FarAway = 100000.0;

struct EntrySpec {
    const char* text = "";
    float priority = DefaultSubtitlePriority;
    SubtitleType type = SubtitleType::Subtitle;
    // 0이면 SoundDuration이다.
    float duration = 0.0f;
    float offset = 0.0f;
};

SoundSubtitlesRef Subtitles(Allocator& allocator, std::initializer_list<EntrySpec> specs) noexcept {
    auto made = SharedPtr<SoundSubtitles>::TryMake(allocator, allocator);
    if (!made) {
        return {};
    }

    for (const EntrySpec& spec : specs) {
        SubtitleValue value;
        value.text = Text::FromValue(spec.text);
        value.priority = spec.priority;
        value.type = spec.type;
        value.startOffset = spec.offset;
        if (spec.duration > 0.0f) {
            value.durationMode = SubtitleDurationMode::FixedDuration;
            value.duration = spec.duration;
        }

        if (!made.Value()->entries.TryPushBack(Move(value))) {
            return {};
        }
    }

    return SharedPtr<const SoundSubtitles>(Move(made.Value()));
}

SoundSourceRef Line(Allocator& allocator, std::initializer_list<EntrySpec> specs,
                    uint32 frames = OneSecond, bool looping = false, float level = 0.2f,
                    bool attenuated = false) noexcept {
    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(allocator, level, frames);
    playable.looping = looping;
    playable.subtitles = Subtitles(allocator, specs);
    if (attenuated) {
        playable.attenuation = SoundAttenuation{};
    }

    auto made = SoundSourceRef::TryCreate(allocator, playable);
    return made ? made.Value() : SoundSourceRef{};
}

// 끝을 스스로 정하지 않는 mono 생성기와 그 팩토리다(SoundGraph처럼 길이를 모르는 원본).
class EndlessGenerator final : public audio::AudioGenerator {
public:
    uint32 Channels() const noexcept override {
        return 1;
    }

    uint32 SampleRate() const noexcept override {
        return TestRate;
    }

    void Generate(const audio::PlanarView& out) noexcept override {
        for (uint32 frame = 0; frame < out.frameCount; ++frame) {
            out.channels[0][frame] = 0.1f;
        }
    }

    uint64 EndFrame() const noexcept override {
        return audio::NoGeneratorEndFrame;
    }

    void Reset() noexcept override {
    }
};

class EndlessFactory final : public SoundGeneratorFactory {
public:
    uint32 Channels() const noexcept override {
        return 1;
    }

    uint32 SampleRate() const noexcept override {
        return TestRate;
    }

    Result<UniquePtr<audio::AudioGenerator>> Create(Allocator& allocator) noexcept override {
        auto made = UniquePtr<EndlessGenerator>::TryMake(allocator);
        if (!made) {
            return Result<UniquePtr<audio::AudioGenerator>>::Failure(made.Error());
        }

        return Result<UniquePtr<audio::AudioGenerator>>::Success(
            UniquePtr<audio::AudioGenerator>(Move(made.Value())));
    }
};

SoundSourceRef GeneratorLine(Allocator& allocator, const char* text) noexcept {
    auto factory = SharedPtr<EndlessFactory>::TryMake(allocator);
    if (!factory) {
        return {};
    }

    SoundPlayable playable;
    playable.generator = SharedPtr<SoundGeneratorFactory>(Move(factory.Value()));
    playable.subtitles = Subtitles(allocator, {{text}});
    auto made = SoundSourceRef::TryCreate(allocator, playable);
    return made ? made.Value() : SoundSourceRef{};
}

// voice 하나짜리 설정으로 문맥을 준비한다.
bool PrepareOneVoice(config::ConfigContext& context) noexcept {
    return RegisterEngineAudioSettings(context).IsOk() &&
           context.AddAssignment(config::ConfigLayer::Session, "test", "audio.voices.count", "1")
               .IsOk() &&
           static_cast<bool>(context.Sync()) && static_cast<bool>(context.CompleteStartup());
}

struct SubtitleWorld {
    explicit SubtitleWorld(AudioEngine& fixture, WorldKind kind = WorldKind::Game) noexcept
        : engine(fixture) {
        // 순서는 선택 의존이 정한다(목록 순서와 무관).
        subsystems[0] = SubtitleWorldSubsystem::Type();
        subsystems[1] = AudioWorldSubsystem::Type();
        WorldCreateDesc desc;
        desc.name = "AudioSubtitleTest";
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 2);
        desc.kind = kind;
        desc.beginPlay = true;
        auto created = fixture.engine.CreateWorld(desc);
        world = created ? created.Value() : nullptr;
        audio = world != nullptr ? world->GetSubsystem<AudioWorldSubsystem>() : nullptr;
        subtitles = world != nullptr ? world->GetSubsystem<SubtitleWorldSubsystem>() : nullptr;
    }

    bool Ready() const noexcept {
        return audio != nullptr && subtitles != nullptr;
    }

    PlaybackHandle Play(const SoundSourceRef& sound, PlayOptions options = {}) noexcept {
        auto played = audio->Play2D(sound, Move(options));
        return played ? played.Value() : PlaybackHandle{};
    }

    // 그 종류에 지금 보이는 글자가 expected인지다(nullptr이면 보이는 것이 없어야 한다).
    bool Shows(const char* expected, SubtitleType type = SubtitleType::Subtitle) const noexcept {
        const ActiveSubtitle* visible = subtitles->Visible(type);
        if (expected == nullptr || visible == nullptr) {
            return expected == nullptr && visible == nullptr;
        }

        return visible->text.IsIdentical(Text::FromValue(expected));
    }

    AudioEngine& engine;
    WorldSubsystemType subsystems[2];
    World* world = nullptr;
    AudioWorldSubsystem* audio = nullptr;
    SubtitleWorldSubsystem* subtitles = nullptr;
};

} // namespace

// 자막은 Started에 뜨고 자연 끝·Stop에 진다. 요청만 한 프레임에는 없다.
TEST(EngineAudio_SubtitleFollowsPlayback) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SubtitleWorld scope(fixture);
    REQUIRE(scope.Ready());
    const uint64 before = scope.subtitles->Revision();
    REQUIRE(scope.Play(Line(fixture.allocator, {{"Halt!"}}, PumpFrames * 4)).IsValid());
    CHECK(scope.Shows(nullptr));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.Shows("Halt!"));
    CHECK(scope.subtitles->Revision() == before + 1);
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(2));
    CHECK(scope.Shows(nullptr));
    CHECK(scope.subtitles->Revision() == before + 2);

    const PlaybackHandle loop = scope.Play(Line(fixture.allocator, {{"Ambient"}}, OneSecond, true));
    REQUIRE(loop.IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.Shows("Ambient"));
    REQUIRE(scope.audio->Stop(loop, 0));
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(2));
    CHECK(scope.Shows(nullptr));
}

// 같은 사운드 두 재생은 자막도 따로다: 하나가 끝나도 다른 하나의 자막은 남는다(UE 결함 수정).
TEST(EngineAudio_SubtitlePerPlayback) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SubtitleWorld scope(fixture);
    REQUIRE(scope.Ready());
    const SoundSourceRef line = Line(fixture.allocator, {{"Again"}}, OneSecond, true);
    const PlaybackHandle first = scope.Play(line);
    const PlaybackHandle second = scope.Play(line);
    REQUIRE(fixture.Frames(StartFrames));
    REQUIRE(scope.subtitles->ActiveCount(SubtitleType::Subtitle) == 2);
    CHECK(scope.subtitles->ActiveAt(SubtitleType::Subtitle, 0)->playback == first);
    CHECK(scope.subtitles->ActiveAt(SubtitleType::Subtitle, 2) == nullptr);
    REQUIRE(scope.audio->Stop(first, 0));
    REQUIRE(fixture.Frames(StartFrames));
    REQUIRE(scope.subtitles->ActiveCount(SubtitleType::Subtitle) == 1);
    CHECK(scope.subtitles->Visible(SubtitleType::Subtitle)->playback == second);
    REQUIRE(scope.audio->Stop(second, 0));
    REQUIRE(fixture.RunUntilIdle());
}

// FixedDuration은 소리보다 짧으면 먼저 지고, 길면 소리가 끝난 뒤에도 남는다.
TEST(EngineAudio_SubtitleFixedDuration) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SubtitleWorld scope(fixture);
    REQUIRE(scope.Ready());
    const PlaybackHandle loop =
        scope.Play(Line(fixture.allocator, {{"Short", 1.0f, SubtitleType::Subtitle, ShortSeconds}},
                        OneSecond, true));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.Shows("Short"));
    REQUIRE(fixture.Frames(PastShortFrames));
    CHECK(scope.Shows(nullptr));
    CHECK(scope.audio->Status(loop) == PlaybackStatus::Playing);
    REQUIRE(scope.audio->Stop(loop, 0));
    REQUIRE(fixture.RunUntilIdle());

    const PlaybackHandle brief = scope.Play(
        Line(fixture.allocator, {{"Long", 1.0f, SubtitleType::Subtitle, 1.0f}}, PumpFrames * 2));
    REQUIRE(fixture.Frames(StartFrames));
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(2));
    CHECK(scope.audio->Status(brief) == PlaybackStatus::Finished);
    CHECK(scope.Shows("Long"));
    REQUIRE(fixture.Frames(60));
    CHECK(scope.Shows(nullptr));
}

// 지연 항목: 때가 되면 뜬다. 뜨기 전에 소리가 끝나면 SoundDuration은 버리고 FixedDuration은 남긴다.
TEST(EngineAudio_SubtitleStartOffset) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SubtitleWorld scope(fixture);
    REQUIRE(scope.Ready());
    const PlaybackHandle loop =
        scope.Play(Line(fixture.allocator,
                        {{"First"}, {"Second", 1.0f, SubtitleType::Subtitle, 0.0f, ShortSeconds}},
                        OneSecond, true));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.Shows("First"));
    REQUIRE(fixture.Frames(PastShortFrames));
    // 같은 우선순위면 늦게 뜬 지연 항목이 앞이다(UE 정렬).
    CHECK(scope.Shows("Second"));
    CHECK(scope.subtitles->ActiveCount(SubtitleType::Subtitle) == 2);
    REQUIRE(scope.audio->Stop(loop, 0));
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(2));
    CHECK(scope.Shows(nullptr));

    const PlaybackHandle brief =
        scope.Play(Line(fixture.allocator,
                        {{"Dropped", 1.0f, SubtitleType::Subtitle, 0.0f, 0.5f},
                         {"[Kept]", 1.0f, SubtitleType::ClosedCaption, ShortSeconds, 0.5f}},
                        PumpFrames * 2));
    REQUIRE(brief.IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    REQUIRE(fixture.RunUntilIdle());
    CHECK(scope.Shows(nullptr, SubtitleType::ClosedCaption));
    REQUIRE(fixture.Frames(30));
    CHECK(scope.Shows(nullptr));
    CHECK(scope.Shows("[Kept]", SubtitleType::ClosedCaption));
    REQUIRE(fixture.Frames(PastShortFrames));
    CHECK(scope.Shows(nullptr, SubtitleType::ClosedCaption));
}

// 시작 위치만큼 이미 흐른 것으로 본다: 지난 FixedDuration은 뜨지 않고, 지연은 그만큼 줄어든다.
TEST(EngineAudio_SubtitleStartFrame) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SubtitleWorld scope(fixture);
    REQUIRE(scope.Ready());
    PlayOptions options;
    options.startFrame = OneSecond;
    const PlaybackHandle handle = scope.Play(
        Line(fixture.allocator,
             {{"Past", 1.0f, SubtitleType::Subtitle, 0.5f},
              {"[Now]", 1.0f, SubtitleType::ClosedCaption, 0.0f, 1.0f},
              {"Later", 1.0f, SubtitleType::AudioDescription, 0.0f, 1.0f + ShortSeconds}},
             OneSecond * 3),
        Move(options));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.Shows(nullptr));
    CHECK(scope.Shows("[Now]", SubtitleType::ClosedCaption));
    CHECK(scope.Shows(nullptr, SubtitleType::AudioDescription));
    REQUIRE(fixture.Frames(PastShortFrames));
    CHECK(scope.Shows("Later", SubtitleType::AudioDescription));
    REQUIRE(scope.audio->Stop(handle, 0));
    REQUIRE(fixture.RunUntilIdle());
}

// 일시정지: startPaused는 풀 때까지 자막이 없다. 재생별·코드 scene·World 일시정지 동안 묶인 항목의
// 시간이 멈춘다.
TEST(EngineAudio_SubtitlePause) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SubtitleWorld scope(fixture);
    REQUIRE(scope.Ready());
    PlayOptions options;
    options.startPaused = true;
    const PlaybackHandle handle =
        scope.Play(Line(fixture.allocator, {{"Held", 1.0f, SubtitleType::Subtitle, ShortSeconds}},
                        OneSecond, true),
                   Move(options));
    REQUIRE(fixture.Frames(PastShortFrames));
    CHECK(scope.Shows(nullptr));
    REQUIRE(scope.audio->SetPlaybackPaused(handle, false));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.Shows("Held"));

    REQUIRE(scope.audio->SetPlaybackPaused(handle, true));
    REQUIRE(fixture.Frames(PastShortFrames));
    CHECK(scope.Shows("Held"));
    REQUIRE(scope.audio->SetPlaybackPaused(handle, false));

    REQUIRE(scope.audio->SetPaused(true));
    REQUIRE(fixture.Frames(PastShortFrames));
    CHECK(scope.Shows("Held"));
    REQUIRE(scope.audio->SetPaused(false));

    scope.world->SetPaused(true);
    REQUIRE(fixture.Frames(PastShortFrames));
    CHECK(scope.Shows("Held"));
    scope.world->SetPaused(false);

    REQUIRE(fixture.Frames(PastShortFrames));
    CHECK(scope.Shows(nullptr));
    REQUIRE(scope.audio->Stop(handle, 0));
    REQUIRE(fixture.RunUntilIdle());
}

// 우선순위: 높은 것이 낮은 것을 지우고, 낮은 새 항목은 버리고, 같으면 먼저 온 것이 앞이다. 종류
// 셋은 서로 겨루지 않는다. Revision은 보이는 것이 바뀔 때만 는다.
TEST(EngineAudio_SubtitlePriorityAndTypes) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SubtitleWorld scope(fixture);
    REQUIRE(scope.Ready());
    SubtitleWorldSubsystem& subtitles = *scope.subtitles;
    const auto show = [&](const char* text, float priority,
                          SubtitleType type = SubtitleType::Subtitle) noexcept {
        SubtitleValue value;
        value.text = Text::FromValue(text);
        value.priority = priority;
        value.type = type;
        auto shown = subtitles.Show(Move(value));
        return shown ? shown.Value() : SubtitleHandle{};
    };
    const uint64 base = subtitles.Revision();
    const SubtitleHandle normal = show("Normal", 1.0f);
    REQUIRE(normal.IsValid());
    CHECK(subtitles.Revision() == base + 1);
    const SubtitleHandle same = show("Same", 1.0f);
    REQUIRE(same.IsValid());
    CHECK(scope.Shows("Normal"));
    CHECK(subtitles.Revision() == base + 1);
    CHECK(!show("Low", 0.5f).IsValid());
    CHECK(subtitles.ActiveCount(SubtitleType::Subtitle) == 2);

    CHECK(show("[Caption]", 0.1f, SubtitleType::ClosedCaption).IsValid());
    CHECK(show("Description", 0.2f, SubtitleType::AudioDescription).IsValid());
    CHECK(scope.Shows("Normal"));
    CHECK(scope.Shows("[Caption]", SubtitleType::ClosedCaption));
    CHECK(scope.Shows("Description", SubtitleType::AudioDescription));

    const SubtitleHandle high = show("High", 2.0f);
    REQUIRE(high.IsValid());
    CHECK(scope.Shows("High"));
    CHECK(subtitles.ActiveCount(SubtitleType::Subtitle) == 1);
    // 지워진 자막의 handle은 낡았다.
    const uint64 settled = subtitles.Revision();
    subtitles.Hide(normal);
    subtitles.Hide(SubtitleHandle{});
    CHECK(subtitles.Revision() == settled);
    subtitles.Hide(high);
    CHECK(scope.Shows(nullptr));
    CHECK(subtitles.Revision() == settled + 1);
    subtitles.HideAll();
    CHECK(scope.Shows(nullptr, SubtitleType::ClosedCaption));
    CHECK(scope.Shows(nullptr, SubtitleType::AudioDescription));
}

// 코드 자막: 길이가 있으면 그 뒤에 지고 없으면 Hide까지 남는다. 지연 중에도 지울 수 있다. 잘못된
// 값은 InvalidArgument다.
TEST(EngineAudio_SubtitleShowFromCode) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SubtitleWorld scope(fixture);
    REQUIRE(scope.Ready());
    SubtitleWorldSubsystem& subtitles = *scope.subtitles;
    const auto make = [](const char* text, float offset = 0.0f) noexcept {
        SubtitleValue value;
        value.text = Text::FromValue(text);
        value.startOffset = offset;
        return value;
    };
    REQUIRE(subtitles.Show(make("Timed"), ShortSeconds));
    CHECK(scope.Shows("Timed"));
    REQUIRE(fixture.Frames(PastShortFrames));
    CHECK(scope.Shows(nullptr));

    auto kept = subtitles.Show(make("Kept"));
    REQUIRE(kept && kept.Value().IsValid());
    auto delayed = subtitles.Show(make("Never", ShortSeconds));
    REQUIRE(delayed && delayed.Value().IsValid());
    subtitles.Hide(delayed.Value());
    REQUIRE(fixture.Frames(PastShortFrames * 2));
    CHECK(scope.Shows("Kept"));
    CHECK(subtitles.ActiveCount(SubtitleType::Subtitle) == 1);
    subtitles.Hide(kept.Value());
    CHECK(scope.Shows(nullptr));

    CHECK(subtitles.Show(SubtitleValue{}).Error() == ErrorCode::InvalidArgument);
    CHECK(subtitles.Show(make("Negative", -1.0f)).Error() == ErrorCode::InvalidArgument);
    CHECK(subtitles.Show(make("Brief"), MinSubtitleDuration * 0.5f).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scope.Shows(nullptr));
}

// 재생 옵션: 억제하면 뜨지 않고, 우선순위 덮어쓰기는 모든 항목에 든다. 비유한 우선순위는 오류다.
TEST(EngineAudio_SubtitlePlayOptions) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SubtitleWorld scope(fixture);
    REQUIRE(scope.Ready());
    PlayOptions suppressed;
    suppressed.suppressSubtitles = true;
    const PlaybackHandle quiet =
        scope.Play(Line(fixture.allocator, {{"Suppressed"}}, OneSecond, true), Move(suppressed));
    PlayOptions raised;
    raised.subtitlePriority = 5.0f;
    const PlaybackHandle loud = scope.Play(
        Line(fixture.allocator, {{"Raised"}, {"[Caption]", 1.0f, SubtitleType::ClosedCaption}},
             OneSecond, true),
        Move(raised));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.Shows("Raised"));
    CHECK(scope.subtitles->ActiveCount(SubtitleType::Subtitle) == 1);
    CHECK(scope.subtitles->Visible(SubtitleType::Subtitle)->priority == 5.0f);
    REQUIRE(scope.subtitles->Visible(SubtitleType::ClosedCaption) != nullptr);
    CHECK(scope.subtitles->Visible(SubtitleType::ClosedCaption)->priority == 5.0f);

    PlayOptions broken;
    broken.subtitlePriority = platform::BitCast<float>(uint32{0x7f800000u});
    CHECK(scope.audio->Play2D(Line(fixture.allocator, {{"Broken"}}), Move(broken)).Error() ==
          ErrorCode::InvalidArgument);
    for (const PlaybackHandle handle : {quiet, loud}) {
        REQUIRE(scope.audio->Stop(handle, 0));
    }

    REQUIRE(fixture.RunUntilIdle());
}

// 컴포넌트 값이 재생 옵션으로 간다.
TEST(EngineAudio_SubtitleComponentFields) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SubtitleWorld scope(fixture);
    REQUIRE(scope.Ready());
    auto actor = scope.world->SpawnActor<Actor>();
    REQUIRE(actor);
    auto component = scope.world->AddComponent<AudioComponent>(actor.Value());
    REQUIRE(component);
    const SoundSourceRef line = Line(fixture.allocator, {{"Component"}}, OneSecond, true);
    const auto play = [&](bool suppress, bool replace) noexcept {
        return static_cast<bool>(scope.world->With<AudioComponent>(
            component.Value(), [&](AudioComponent& audio) noexcept {
                (void)audio.SetSound(line);
                audio.suppressSubtitles = suppress;
                audio.overrideSubtitlePriority = replace;
                audio.subtitlePriority = 7.0f;
                return audio.Play();
            }));
    };
    REQUIRE(play(true, false));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.Shows(nullptr));
    REQUIRE(play(false, true));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.Shows("Component"));
    REQUIRE(scope.subtitles->Visible(SubtitleType::Subtitle) != nullptr);
    CHECK(scope.subtitles->Visible(SubtitleType::Subtitle)->priority == 7.0f);
}

// audio.subtitles.enabled = 0이면 떠 있는 것을 지우고 새로 받지 않는다. 다시 켜면 새 재생부터 뜬다.
TEST(EngineAudio_SubtitleEnabledCVar) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    SubtitleWorld scope(fixture);
    REQUIRE(scope.Ready());
    const SoundSourceRef line = Line(fixture.allocator, {{"Visible"}}, OneSecond, true);
    const PlaybackHandle first = scope.Play(line);
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.Shows("Visible"));

    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "audio.subtitles.enabled",
                                  "0"));
    REQUIRE(fixture.Frames(2));
    CHECK(scope.Shows(nullptr));
    const PlaybackHandle second = scope.Play(line);
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.Shows(nullptr));
    SubtitleValue value;
    value.text = Text::FromValue("Code");
    auto shown = scope.subtitles->Show(Move(value));
    REQUIRE(shown);
    CHECK(!shown.Value().IsValid());

    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "audio.subtitles.enabled",
                                  "1"));
    REQUIRE(fixture.Frames(2));
    CHECK(scope.Shows(nullptr));
    const PlaybackHandle third = scope.Play(line);
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.Shows("Visible"));
    CHECK(scope.subtitles->ActiveCount(SubtitleType::Subtitle) == 1);
    for (const PlaybackHandle handle : {first, second, third}) {
        REQUIRE(scope.audio->Stop(handle, 0));
    }

    REQUIRE(fixture.RunUntilIdle());
}

// 들리지 않는 대사: 가청 거리 밖 짧은 소리와 무음 소리도 자막이 있으면 시작하고 끝까지 간다. 자막이
// 없거나 억제했으면 전처럼 바로 끝난다.
TEST(EngineAudio_SubtitleKeepsSilentPlayback) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SubtitleWorld scope(fixture);
    REQUIRE(scope.Ready());
    EventLog log(fixture.allocator);
    const auto playFar = [&](const SoundSourceRef& sound, bool suppress) noexcept {
        PlayOptions options;
        options.suppressSubtitles = suppress;
        options.onEvent = log.Callback(fixture.allocator);
        auto played = scope.audio->PlayAt(sound, Vec3d(FarAway, 0.0, 0.0), Move(options));
        return played ? played.Value() : PlaybackHandle{};
    };
    const auto endOf = [&](PlaybackHandle handle) noexcept {
        for (const PlaybackEvent& event : log.events) {
            if (event.handle == handle && event.kind == PlaybackEventKind::Ended) {
                return event.reason;
            }
        }

        return PlaybackEndReason::None;
    };
    const uint32 frames = OneSecond / 4;
    const PlaybackHandle spoken =
        playFar(Line(fixture.allocator, {{"Far away"}}, frames, false, 0.2f, true), false);
    const PlaybackHandle hidden =
        playFar(Line(fixture.allocator, {{"Hidden"}}, frames, false, 0.2f, true), true);
    const PlaybackHandle plain =
        playFar(Line(fixture.allocator, {}, frames, false, 0.2f, true), false);
    PlayOptions muted;
    muted.volume = 0.0f;
    muted.onEvent = log.Callback(fixture.allocator);
    const PlaybackHandle silent = scope.Play(
        Line(fixture.allocator, {{"[Silence]", 1.0f, SubtitleType::ClosedCaption}}, frames),
        Move(muted));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.Shows("Far away"));
    CHECK(scope.Shows("[Silence]", SubtitleType::ClosedCaption));
    CHECK(endOf(hidden) == PlaybackEndReason::Inaudible);
    CHECK(endOf(plain) == PlaybackEndReason::Inaudible);
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(2));
    CHECK(endOf(spoken) == PlaybackEndReason::NaturalEnd);
    CHECK(endOf(silent) == PlaybackEndReason::NaturalEnd);
    CHECK(scope.Shows(nullptr));

    // 거리 밖 loop도 가상화하지 않는다.
    const PlaybackHandle loop =
        playFar(Line(fixture.allocator, {{"Loop"}}, OneSecond, true, 0.2f, true), false);
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->ControlStats().virtualPlaybacks == 0);
    CHECK(scope.Shows("Loop"));
    REQUIRE(scope.audio->Stop(loop, 0));
    REQUIRE(fixture.RunUntilIdle());
}

// 임시 마스터 볼륨이 0이라 아무 소리도 나지 않아도 자막은 제때 뜨고 진다(실제 Tryout 세션은
// EditorAudio_TryoutSessionShowsSubtitles가 본다). 볼륨을 돌리면 같은 대사가 들린다.
TEST(EngineAudio_SubtitleWhileMuted) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->SetTransientMasterVolume(0.0f));
    SubtitleWorld scope(fixture, WorldKind::Tryout);
    REQUIRE(scope.Ready());
    Array<float> chunk(fixture.allocator);
    REQUIRE(chunk.TryResize(PumpFrames * 2 * StartFrames));
    const auto peak = [&]() noexcept {
        fixture.audio->Device()->NullOutput()->CaptureTo(Span<float>(chunk.Data(), chunk.Size()));
        CHECK(fixture.Frames(StartFrames));
        return MaxAbs(Span<const float>(chunk.Data(), chunk.Size()));
    };
    EventLog log(fixture.allocator);
    PlayOptions options;
    options.onEvent = log.Callback(fixture.allocator);
    REQUIRE(scope.Play(Line(fixture.allocator, {{"Who goes there?"}}, OneSecond / 4), Move(options))
                .IsValid());
    CHECK(peak() == 0.0f);
    CHECK(scope.Shows("Who goes there?"));
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(2));
    CHECK(scope.Shows(nullptr));
    REQUIRE(!log.events.IsEmpty());
    CHECK(log.events[log.events.Size() - 1].reason == PlaybackEndReason::NaturalEnd);

    const PlaybackHandle line =
        scope.Play(Line(fixture.allocator, {{"Still here"}}, OneSecond, true));
    REQUIRE(line.IsValid());
    CHECK(peak() == 0.0f);
    CHECK(scope.Shows("Still here"));
    REQUIRE(fixture.audio->SetTransientMasterVolume(1.0f));
    CHECK(peak() > 0.0f);
    CHECK(scope.Shows("Still here"));
    REQUIRE(scope.audio->Stop(line, 0));
    REQUIRE(fixture.RunUntilIdle());
}

// voice 상한에 진 대사: 소리는 없어도 자막이 뜨고 제때 끝난다(Started 없이 NaturalEnd). 자막이
// 없으면 전처럼 VoiceLimit로 끝난다. 뒤늦게 voice를 받아도 자막은 하나다.
TEST(EngineAudio_SubtitleWithoutVoice) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "audio.voices.count", "1"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    SubtitleWorld scope(fixture);
    REQUIRE(scope.Ready());
    EventLog log(fixture.allocator);
    const auto countOf = [&](PlaybackHandle handle, PlaybackEventKind kind) noexcept {
        uint32 count = 0;
        for (const PlaybackEvent& event : log.events) {
            count += event.handle == handle && event.kind == kind ? 1u : 0u;
        }

        return count;
    };
    const auto endOf = [&](PlaybackHandle handle) noexcept {
        for (const PlaybackEvent& event : log.events) {
            if (event.handle == handle && event.kind == PlaybackEventKind::Ended) {
                return event.reason;
            }
        }

        return PlaybackEndReason::None;
    };
    const auto play = [&](const SoundSourceRef& sound, float priority) noexcept {
        PlayOptions options;
        options.priority = priority;
        options.onEvent = log.Callback(fixture.allocator);
        return scope.Play(sound, Move(options));
    };
    const PlaybackHandle music = play(Line(fixture.allocator, {}, OneSecond, true), 50.0f);
    REQUIRE(fixture.Frames(StartFrames));
    REQUIRE(countOf(music, PlaybackEventKind::Started) == 1);

    const uint32 frames = PumpFrames * 12;
    const PlaybackHandle spoken = play(Line(fixture.allocator, {{"Unheard"}}, frames), 1.0f);
    const PlaybackHandle plain = play(Line(fixture.allocator, {}, frames), 1.0f);
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.Shows("Unheard"));
    CHECK(countOf(spoken, PlaybackEventKind::Started) == 0);
    CHECK(endOf(spoken) == PlaybackEndReason::None);
    CHECK(endOf(plain) == PlaybackEndReason::VoiceLimit);
    REQUIRE(fixture.Frames(16));
    CHECK(endOf(spoken) == PlaybackEndReason::NaturalEnd);
    CHECK(countOf(spoken, PlaybackEventKind::Started) == 0);
    CHECK(scope.Shows(nullptr));

    const PlaybackHandle later = play(Line(fixture.allocator, {{"Later"}}, OneSecond, true), 1.0f);
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.Shows("Later"));
    const uint64 revision = scope.subtitles->Revision();
    REQUIRE(scope.audio->Stop(music, 0));
    REQUIRE(fixture.Frames(StartFrames * 2));
    CHECK(countOf(later, PlaybackEventKind::Started) == 1);
    CHECK(scope.subtitles->ActiveCount(SubtitleType::Subtitle) == 1);
    CHECK(scope.subtitles->Revision() == revision);
    REQUIRE(scope.audio->Stop(later, 0));
    REQUIRE(fixture.RunUntilIdle());
}

// 길이를 모르는 생성기 소리는 자막이 있어도 voice 없이 남기지 않는다: 상한에 지면 VoiceLimit로
// 끝나고 자막도 없다(남기면 끝나지 않는다). voice를 받으면 자막이 뜬다.
TEST(EngineAudio_SubtitleGeneratorWithoutVoice) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    REQUIRE(PrepareOneVoice(settings.Context()));
    AudioEngine fixture(DeterministicOptions(true), &settings.Context());
    REQUIRE(fixture.initialized);
    SubtitleWorld scope(fixture);
    REQUIRE(scope.Ready());
    PlayOptions loud;
    loud.priority = 50.0f;
    const PlaybackHandle music =
        scope.Play(Line(fixture.allocator, {}, OneSecond, true), Move(loud));
    REQUIRE(fixture.Frames(StartFrames));
    REQUIRE(scope.audio->Status(music) == PlaybackStatus::Playing);

    EventLog log(fixture.allocator);
    PlayOptions quiet;
    quiet.priority = 1.0f;
    quiet.onEvent = log.Callback(fixture.allocator);
    REQUIRE(scope.Play(GeneratorLine(fixture.allocator, "Graph"), Move(quiet)).IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    REQUIRE(log.Count(PlaybackEventKind::Ended) == 1);
    CHECK(log.events[0].reason == PlaybackEndReason::VoiceLimit);
    CHECK(scope.Shows(nullptr));
    CHECK(fixture.audio->ControlStats().voicelessPlaybacks == 0);

    REQUIRE(scope.audio->Stop(music, 0));
    REQUIRE(fixture.RunUntilIdle());
    const PlaybackHandle heard = scope.Play(GeneratorLine(fixture.allocator, "Graph"));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.Shows("Graph"));
    REQUIRE(scope.audio->Stop(heard, 0));
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(2));
    CHECK(scope.Shows(nullptr));
}

// 멈춘 채 연 대사(loop 아님)는 voice를 못 받아도 멈춘 동안 자막이 없고, 풀면 소리 없이 자막이
// 뜬다. 자막이 있어서 남는 것이다.
TEST(EngineAudio_SubtitlePausedWithoutVoice) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    REQUIRE(PrepareOneVoice(settings.Context()));
    AudioEngine fixture(DeterministicOptions(true), &settings.Context());
    REQUIRE(fixture.initialized);
    SubtitleWorld scope(fixture);
    REQUIRE(scope.Ready());
    PlayOptions loud;
    loud.priority = 50.0f;
    const PlaybackHandle music =
        scope.Play(Line(fixture.allocator, {}, OneSecond, true), Move(loud));
    REQUIRE(fixture.Frames(StartFrames));

    EventLog log(fixture.allocator);
    PlayOptions quiet;
    quiet.priority = 1.0f;
    quiet.startPaused = true;
    quiet.onEvent = log.Callback(fixture.allocator);
    const PlaybackHandle held =
        scope.Play(Line(fixture.allocator, {{"Held"}}, OneSecond), Move(quiet));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.Shows(nullptr));
    REQUIRE(scope.audio->SetPlaybackPaused(held, false));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.Shows("Held"));
    CHECK(log.Count(PlaybackEventKind::Started) == 0);
    CHECK(log.Count(PlaybackEventKind::Ended) == 0);
    REQUIRE(scope.audio->Stop(held, 0));
    REQUIRE(scope.audio->Stop(music, 0));
    REQUIRE(fixture.RunUntilIdle());
}

// scene 칸을 다시 쓴 새 World는 옛 재생의 시작·끝을 받지 않는다: 시작 전에 해제한 재생과, 자막이
// 뜬 채 해제한 재생 모두다(해제가 재생의 자막을 지운다).
TEST(EngineAudio_SubtitleReusedScene) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundSourceRef line = Line(fixture.allocator, {{"Old"}}, OneSecond, true);
    CountingSubtitleObserver old;
    CountingSubtitleObserver fresh;
    const AudioSceneId first = fixture.audio->RegisterScene();
    fixture.audio->SetSubtitleObserver(first, &old);
    REQUIRE(fixture.audio->Play2DInScene(first, line));
    // 요청이 제어 쪽으로 넘어갔고 결과는 아직 받지 않은 때다.
    REQUIRE(fixture.Frame());
    REQUIRE(old.started == 0);
    fixture.audio->UnregisterScene(first);
    const AudioSceneId second = fixture.audio->RegisterScene();
    REQUIRE(second.index == first.index);
    REQUIRE(second.epoch != first.epoch);
    fixture.audio->SetSubtitleObserver(second, &fresh);
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(2));
    CHECK(old.started == 0 && old.ended == 0);
    CHECK(fresh.started == 0 && fresh.ended == 0);

    auto played = fixture.audio->Play2DInScene(second, line);
    REQUIRE(played);
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fresh.started == 1 && fresh.ended == 0);
    REQUIRE(fixture.audio->Stop(played.Value(), 0));
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(2));
    CHECK(fresh.started == 1 && fresh.ended == 1);
    CHECK(old.started == 0 && old.ended == 0);

    REQUIRE(fixture.audio->Play2DInScene(second, line));
    REQUIRE(fixture.Frames(StartFrames));
    REQUIRE(fresh.started == 2 && fresh.ended == 1);
    fixture.audio->UnregisterScene(second);
    CountingSubtitleObserver last;
    const AudioSceneId third = fixture.audio->RegisterScene();
    REQUIRE(third.index == second.index);
    fixture.audio->SetSubtitleObserver(third, &last);
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(2));
    CHECK(fresh.started == 2 && fresh.ended == 1);
    CHECK(last.started == 0 && last.ended == 0);
    fixture.audio->UnregisterScene(third);
}

// 오디오 엔진이 없는 World도 코드 자막이 audio.subtitles.enabled를 따른다.
TEST(EngineAudio_SubtitleEnabledWithoutAudioEngine) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    SystemAllocator allocator;
    Engine engine(allocator);
    EngineConfig config;
    config.modules = &test::ProcessModules();
    config.fixedFrameDeltaSeconds = 1.0 / 60.0;
    config.settings = &context;
    REQUIRE(engine.Initialize(config));
    const WorldSubsystemType types[] = {SubtitleWorldSubsystem::Type()};
    WorldCreateDesc desc;
    desc.name = "AudioSubtitleNoEngineTest";
    desc.subsystems = Span<const WorldSubsystemType>(types, 1);
    desc.kind = WorldKind::Game;
    desc.beginPlay = true;
    auto world = engine.CreateWorld(desc);
    REQUIRE(world);
    SubtitleWorldSubsystem* subtitles = world.Value()->GetSubsystem<SubtitleWorldSubsystem>();
    REQUIRE(subtitles != nullptr);
    const auto show = [&]() noexcept {
        SubtitleValue value;
        value.text = Text::FromValue("Code");
        auto shown = subtitles->Show(Move(value));
        return shown && shown.Value().IsValid();
    };
    CHECK(show());
    CHECK(subtitles->ActiveCount(SubtitleType::Subtitle) == 1);
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "audio.subtitles.enabled",
                                  "0"));
    REQUIRE(engine.RunFrame());
    REQUIRE(engine.RunFrame());
    CHECK(subtitles->ActiveCount(SubtitleType::Subtitle) == 0);
    CHECK(!show());
    REQUIRE(engine.Shutdown());
}

// World가 끝나면 그 World의 자막만 사라진다. 엔진 소유 재생과 장치 없는 재생은 자막이 없다.
TEST(EngineAudio_SubtitleWorldLifetime) {
    {
        // 호스트 옵션은 프로세스에 하나라 엔진 둘을 겹쳐 만들지 않는다.
        AudioEngine deaf(DeterministicOptions(false));
        REQUIRE(deaf.initialized);
        SubtitleWorld mute(deaf);
        REQUIRE(mute.Ready());
        REQUIRE(mute.Play(Line(deaf.allocator, {{"Line"}}, OneSecond, true)).IsValid());
        REQUIRE(deaf.Frames(StartFrames));
        CHECK(mute.Shows(nullptr));
    }

    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SubtitleWorld scope(fixture);
    SubtitleWorld other(fixture);
    REQUIRE(scope.Ready() && other.Ready());
    const SoundSourceRef line = Line(fixture.allocator, {{"Line"}}, OneSecond, true);
    REQUIRE(scope.Play(line).IsValid());
    REQUIRE(other.Play(line).IsValid());
    auto owned = fixture.audio->Play2D(line);
    REQUIRE(owned);
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.subtitles->ActiveCount(SubtitleType::Subtitle) == 1);
    CHECK(other.subtitles->ActiveCount(SubtitleType::Subtitle) == 1);
    REQUIRE(fixture.engine.DestroyWorld(other.world));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(scope.Shows("Line"));
    REQUIRE(fixture.audio->Stop(owned.Value(), 0));
}

} // namespace rocks::engine_audio_test::audio_subtitle_tests_file
