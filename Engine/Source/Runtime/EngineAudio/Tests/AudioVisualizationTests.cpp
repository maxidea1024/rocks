#include "AudioEngineTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Config/ConsoleSettings.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Math/MathUtility.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <EngineAudio/AudioVisualization.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/Test.h>
#include <World/Debug/DebugTextBatch.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/World.h>

// 월드 표시 시험이다(Docs/Design/AudioSystem 3.61.4절 AU8b2). 콘솔 변수로 켜고 World의 line
// batcher에 든 마지막 프레임의 선을 본다.
using namespace rocks;
namespace audio_visualization_tests_file {

using namespace rocks::engine_audio_test;

// 색의 두 끝과 종류다. 끈 소리는 늘 회색이다.
TEST(EngineAudio_VisualizationColors) {
    const Color red = Color::Red();
    const Color green = Color::Green();
    AudioPlaybackSnapshot playback;
    playback.volume = 1.0f;
    CHECK(AudioVisualizationColor(AudioVisualizationMode::Volume, playback) == green);
    CHECK(AudioVisualizationColor(AudioVisualizationMode::VolumeDecibels, playback) == green);
    CHECK(AudioVisualizationColor(AudioVisualizationMode::Off, playback) == Color::White());
    playback.volume = 0.0f;
    CHECK(AudioVisualizationColor(AudioVisualizationMode::Volume, playback) == red);
    CHECK(AudioVisualizationColor(AudioVisualizationMode::VolumeDecibels, playback) == red);
    // -20 dB는 선형으로는 거의 빨강이지만 dB로는 아니다.
    playback.volume = 0.1f;
    CHECK(AudioVisualizationColor(AudioVisualizationMode::VolumeDecibels, playback).g >
          AudioVisualizationColor(AudioVisualizationMode::Volume, playback).g);

    playback.maxDistance = 1000.0f;
    CHECK(AudioVisualizationColor(AudioVisualizationMode::Distance, playback) == green);
    playback.distance = 1000.0f;
    CHECK(AudioVisualizationColor(AudioVisualizationMode::Distance, playback) == red);
    playback.maxDistance = 0.0f;
    CHECK(AudioVisualizationColor(AudioVisualizationMode::Distance, playback) == green);

    CHECK(AudioVisualizationColor(AudioVisualizationMode::Occlusion, playback) == green);
    playback.occluded = true;
    CHECK(AudioVisualizationColor(AudioVisualizationMode::Occlusion, playback) == red);

    playback.order = 1;
    const Color first = AudioVisualizationColor(AudioVisualizationMode::PerPlayback, playback);
    playback.order = 2;
    CHECK(!(AudioVisualizationColor(AudioVisualizationMode::PerPlayback, playback) == first));

    playback.silenced = true;
    const Color silenced = AudioVisualizationColor(AudioVisualizationMode::Volume, playback);
    CHECK(silenced.r == silenced.g && silenced.g == silenced.b);
    CHECK(AudioVisualizationColor(AudioVisualizationMode::PerPlayback, playback) == silenced);
}

// 글은 이름과 mode의 값이다. 이름이 없으면 순번이고, 가상 재생은 mode와 무관하게 가상인 시간이다.
TEST(EngineAudio_VisualizationTexts) {
    AudioPlaybackSnapshot playback;
    playback.order = 7;
    playback.activity = PlaybackActivity::Playing;
    playback.volume = 0.25f;
    playback.playedSeconds = 1.5;
    playback.distance = 350.0f;
    playback.lowPassHz = 500.0f;
    playback.occlusionLowPassHz = 800.0f;
    playback.occlusionVolume = 0.5f;
    const auto reads = [&](AudioVisualizationMode mode, StringView name,
                           StringView expected) noexcept {
        char storage[128];
        FixedStringBuilder text{Span<char>(storage)};
        AppendAudioVisualizationText(mode, playback, name, text);
        return text.View() == expected;
    };
    CHECK(reads(AudioVisualizationMode::Volume, "Step", "Step (Vol: 0.250 [Played: 1.50s])"));
    CHECK(reads(AudioVisualizationMode::VolumeDecibels, "Step",
                "Step (Vol: -12.0 dB [Played: 1.50s])"));
    CHECK(reads(AudioVisualizationMode::Distance, "Step", "Step (Dist: 350.0)"));
    CHECK(reads(AudioVisualizationMode::Occlusion, "Step",
                "Step (Occlusion Vol: 0.500, Occlusion LPF: 800 Hz)"));
    CHECK(reads(AudioVisualizationMode::PerPlayback, "Step", "Step"));
    CHECK(reads(AudioVisualizationMode::PerPlayback, "", "#7"));
    playback.maxDistance = 4000.0f;
    CHECK(reads(AudioVisualizationMode::Distance, "Step", "Step (Dist: 350.0, Max: 4000.0)"));
    playback.volume = 0.0f;
    CHECK(reads(AudioVisualizationMode::VolumeDecibels, "Step",
                "Step (Vol: -96.0 dB [Played: 1.50s])"));
    playback.activity = PlaybackActivity::Virtual;
    playback.virtualSeconds = 2.25;
    CHECK(reads(AudioVisualizationMode::Volume, "Step", "Step [Virt: 2.25s]"));
}

#if ROCKS_DEBUG_DRAWING

namespace {

constexpr uint32 SettleFrames = 6;
constexpr double PositionTolerance = 1.0e-3;
// 구 하나의 선 수(변² × 2)다.
constexpr usize PlaybackSphereLines = 8 * 8 * 2;
constexpr usize AreaSphereLines = 10 * 10 * 2;
constexpr usize CrossLines = 3;
constexpr usize BoxLines = 12;
constexpr usize ArrowLines = 3;
constexpr double PlaybackRadius = 10.0;
constexpr double LabelHeight = 32.0;
constexpr double AudibleEdge = 4000.0;
constexpr Color OuterAreaColor = Color(155, 155, 255);
constexpr Color InnerAreaColor = Color(55, 55, 255);

SoundAttenuation Area(SoundAttenuationShape shape, const Vec3& extents) noexcept {
    SoundAttenuation attenuation;
    attenuation.shape = shape;
    attenuation.shapeExtents = extents;
    return attenuation;
}

SoundAttenuation DefaultArea() noexcept {
    return Area(SoundAttenuationShape::Sphere, Vec3(400.0f, 0.0f, 0.0f));
}

// 설정 문맥, 엔진, World 둘이다. World마다 오디오와 line batcher가 있다.
struct Scene {
    Scene() noexcept
        : settings(test::config::DevelopmentRules()), context(settings.Context()),
          configured(RegisterEngineAudioSettings(context).IsOk() && context.Sync().IsOk() &&
                     context.CompleteStartup().IsOk()),
          fixture(DeterministicOptions(true), &context) {
        types[0] = LineBatchSubsystem::Type();
        types[1] = AudioWorldSubsystem::Type();
        types[2] = DebugTextSubsystem::Type();
        world = Create("AudioVisualizationTest");
        other = Create("AudioVisualizationOther");
    }

    bool Ready() const noexcept {
        return configured && fixture.initialized && world != nullptr && other != nullptr;
    }

    // subsystems개만 넣는다. 마지막은 글자를 모으는 DebugTextSubsystem이다.
    World* Create(StringView name, usize subsystems = 3) noexcept {
        WorldCreateDesc desc;
        desc.name = name;
        desc.subsystems = Span<const WorldSubsystemType>(types, subsystems);
        auto created = fixture.engine.CreateWorld(desc);
        return created ? created.Value() : nullptr;
    }

    // 콘솔 줄을 실행하고 새 설정의 그림이 나올 때까지 프레임을 돈다.
    bool Run(std::initializer_list<StringView> lines) noexcept {
        for (const StringView line : lines) {
            auto executed = context.ExecuteConsoleLine(line, nullptr);
            if (!executed || executed.Value() == config::ConsoleLineResult::Rejected) {
                return false;
            }
        }

        return fixture.Frames(SettleFrames);
    }

    PlaybackHandle Play(World& target, const SoundAttenuation& attenuation, const Vec3d& position,
                        const Quatd& rotation = Quatd::Identity()) noexcept {
        const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(fixture.allocator, 0.2f, TestRate);
        auto played = target.GetSubsystem<AudioWorldSubsystem>()->PlayAt(
            MakeSound(fixture.allocator, pcm, true, 0, 0, attenuation), position, rotation);
        return played ? played.Value() : PlaybackHandle{};
    }

    test::config::ConfigFixture settings;
    config::ConfigContext& context;
    bool configured = false;
    AudioEngine fixture;
    WorldSubsystemType types[3];
    World* world = nullptr;
    World* other = nullptr;
};

// 마지막 프레임에 그린 선이다(앞 프레임의 일시 선이 batcher에 남아 있을 수 있다).
Array<BatchedLine> LastLines(Allocator& allocator, World& world, LineBatcherType type) noexcept {
    Array<BatchedLine> result(allocator);
    const LineBatcher& batcher = world.GetSubsystem<LineBatchSubsystem>()->Batcher(type);
    uint64 last = 0;
    for (const BatchedLine& line : batcher.Lines()) {
        last = math::Max(last, line.frame);
    }

    for (const BatchedLine& line : batcher.Lines()) {
        if (line.frame == last && !result.TryPushBack(line)) {
            return Array<BatchedLine>(allocator);
        }
    }

    return result;
}

// 화면 하나를 그릴 때처럼 공급자를 부른 글자다.
const DebugTextBatch& Texts(World& world) noexcept {
    const DebugDrawView view;
    auto* texts = world.GetSubsystem<DebugTextSubsystem>();
    texts->DrawSources(&view);
    return texts->SourceBatch();
}

usize CountColor(const Array<BatchedLine>& lines, Color color) noexcept {
    usize count = 0;
    for (const BatchedLine& line : lines) {
        count += line.color == color ? 1u : 0u;
    }

    return count;
}

// center에서 가장 먼 끝점까지의 거리다(그 색의 선만).
double FarthestFrom(const Array<BatchedLine>& lines, const Vec3d& center, Color color) noexcept {
    double farthest = 0.0;
    for (const BatchedLine& line : lines) {
        if (line.color == color) {
            farthest = math::Max(
                farthest, math::Max((line.start - center).Length(), (line.end - center).Length()));
        }
    }

    return farthest;
}

bool Near(double actual, double expected) noexcept {
    return math::Abs(actual - expected) <= PositionTolerance * math::Max(expected, 1.0);
}

} // namespace

// 켜면 자기 World의 재생만 재생 자리에 구로 그린다. 끄면 그리지 않고 들여다보기도 놓는다.
TEST(EngineAudio_VisualizationDrawsOwnWorld) {
    Scene scene;
    REQUIRE(scene.Ready());
    const Vec3d position(100.0, 20.0, 30.0);
    REQUIRE(scene.Play(*scene.world, DefaultArea(), position).generation != 0);
    // 2D 재생은 자리가 없어 그리지 않는다.
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(scene.fixture.allocator, 0.2f, TestRate);
    REQUIRE(scene.world->GetSubsystem<AudioWorldSubsystem>()->Play2D(
        MakeSound(scene.fixture.allocator, pcm, true)));
    REQUIRE(scene.fixture.Frames(SettleFrames));
    Allocator& allocator = scene.fixture.allocator;
    CHECK(LastLines(allocator, *scene.world, LineBatcherType::Foreground).IsEmpty());
    CHECK(!scene.fixture.audio->IsInspecting());

    REQUIRE(scene.Run({"audio.visualize 1"}));
    CHECK(scene.fixture.audio->IsInspecting());
    const Array<BatchedLine> lines =
        LastLines(allocator, *scene.world, LineBatcherType::Foreground);
    CHECK(lines.Size() == PlaybackSphereLines);
    CHECK(CountColor(lines, Color::Green()) == PlaybackSphereLines);
    CHECK(Near(FarthestFrom(lines, position, Color::Green()), PlaybackRadius));
    CHECK(LastLines(allocator, *scene.world, LineBatcherType::World).IsEmpty());
    CHECK(LastLines(allocator, *scene.other, LineBatcherType::Foreground).IsEmpty());

    REQUIRE(scene.Run({"audio.visualize 0"}));
    CHECK(!scene.fixture.audio->IsInspecting());
    CHECK(LastLines(allocator, *scene.world, LineBatcherType::Foreground).IsEmpty());
}

// 가상 재생은 파란 십자다. 종류(mode 0)와 따로 켜고 끈다. 듣는 자리는 화살표 셋과 구다.
TEST(EngineAudio_VisualizationVirtualAndListener) {
    Scene scene;
    REQUIRE(scene.Ready());
    const Vec3d listener(0.0, 0.0, 170.0);
    scene.world->GetSubsystem<AudioWorldSubsystem>()->SetListener(listener, Quatd::Identity());
    const Vec3d outside(AudibleEdge + 50000.0, 0.0, 0.0);
    REQUIRE(scene.Play(*scene.world, DefaultArea(), outside).generation != 0);
    REQUIRE(scene.Run({"audio.visualize 1", "audio.visualize.mode 0"}));
    Allocator& allocator = scene.fixture.allocator;
    Array<BatchedLine> lines = LastLines(allocator, *scene.world, LineBatcherType::Foreground);
    CHECK(lines.Size() == CrossLines);
    CHECK(CountColor(lines, Color::Blue()) == CrossLines);
    CHECK(Near(FarthestFrom(lines, outside, Color::Blue()), PlaybackRadius));

    REQUIRE(scene.Run({"audio.visualize.virtual 0", "audio.visualize.listeners 1"}));
    lines = LastLines(allocator, *scene.world, LineBatcherType::Foreground);
    CHECK(lines.Size() == ArrowLines * 3 + PlaybackSphereLines);
    CHECK(CountColor(lines, Color::Red()) == ArrowLines);
    CHECK(CountColor(lines, Color::Green()) == ArrowLines);
    CHECK(CountColor(lines, Color::Blue()) == ArrowLines);
    CHECK(Near(FarthestFrom(lines, listener, Color::Red()), 30.0));

    // 거리를 재는 자리가 따로 있으면 노란 구가 더 있다(3.64.5절).
    const Vec3d body(300.0, 0.0, 0.0);
    scene.world->GetSubsystem<AudioWorldSubsystem>()->SetListenerAttenuationPosition(body);
    REQUIRE(scene.Run({"audio.visualize.listeners 1"}));
    lines = LastLines(allocator, *scene.world, LineBatcherType::Foreground);
    CHECK(CountColor(lines, Color::Yellow()) == PlaybackSphereLines);
    CHECK(Near(FarthestFrom(lines, body, Color::Yellow()), 5.0));
}

// 구와 십자가 있는 재생에만 같은 색의 글자가 위에 뜬다. 다른 World와 끈 뒤에는 없다.
TEST(EngineAudio_VisualizationLabels) {
    Scene scene;
    REQUIRE(scene.Ready());
    const Vec3d position(100.0, 0.0, 0.0);
    REQUIRE(scene.Play(*scene.world, DefaultArea(), position).generation != 0);
    REQUIRE(scene.fixture.Frames(SettleFrames));
    CHECK(Texts(*scene.world).IsEmpty());

    REQUIRE(scene.Run({"audio.visualize 1"}));
    const DebugTextBatch& sounding = Texts(*scene.world);
    REQUIRE(sounding.Labels().Size() == 1);
    const DebugTextLabel& label = sounding.Labels()[0];
    CHECK(label.location == position + Vec3d(0.0, 0.0, LabelHeight));
    CHECK(label.color == Color::Green());
    CHECK(sounding.TextOf(label).StartsWith("#1 (Vol: 1.000 [Played: "));
    CHECK(sounding.Lines().IsEmpty() && Texts(*scene.other).IsEmpty());

    // 거른 재생에는 글자도 없다.
    REQUIRE(scene.Run({"audio.visualize.source 1"}));
    CHECK(Texts(*scene.world).IsEmpty());
    REQUIRE(scene.Run({"audio.visualize.source 0", "audio.visualize 0"}));

    // 멈춘 World에서 켜도 글자가 나온다.
    scene.world->SetPaused(true);
    REQUIRE(scene.Run({"audio.visualize.mode 3", "audio.visualize 1"}));
    const DebugTextBatch& paused = Texts(*scene.world);
    REQUIRE(paused.Labels().Size() == 1);
    CHECK(paused.TextOf(paused.Labels()[0]).StartsWith("#1 (Dist: 100.0, Max: "));
    scene.world->SetPaused(false);

    // 소리 나는 재생을 끄면 가상 재생만 남는다.
    const Vec3d outside(AudibleEdge + 50000.0, 0.0, 0.0);
    REQUIRE(scene.Play(*scene.world, DefaultArea(), outside).generation != 0);
    REQUIRE(scene.Run({"audio.visualize.mode 0"}));
    const DebugTextBatch& virtualOnly = Texts(*scene.world);
    REQUIRE(virtualOnly.Labels().Size() == 1);
    CHECK(virtualOnly.Labels()[0].color == Color::Blue());
    CHECK(virtualOnly.TextOf(virtualOnly.Labels()[0]).StartsWith("#2 [Virt: "));

    REQUIRE(scene.Run({"audio.visualize 0"}));
    CHECK(Texts(*scene.world).IsEmpty());
}

// 자리가 없는 2D 재생에는 글자가 없고, 끈 소리의 글자는 회색이다.
TEST(EngineAudio_VisualizationLabelsMutedAnd2D) {
    Scene scene;
    REQUIRE(scene.Ready());
    Allocator& allocator = scene.fixture.allocator;
    const AssetId asset{Guid{1, 2}};
    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(allocator, 0.2f, TestRate);
    playable.looping = true;
    playable.asset = asset;
    auto sound = SoundSourceRef::TryCreate(allocator, playable);
    REQUIRE(sound);
    AudioWorldSubsystem* audio = scene.world->GetSubsystem<AudioWorldSubsystem>();
    REQUIRE(audio->Play2D(sound.Value()));
    REQUIRE(scene.Run({"audio.visualize 1"}));
    CHECK(Texts(*scene.world).IsEmpty());

    playable.attenuation = DefaultArea();
    auto placed = SoundSourceRef::TryCreate(allocator, playable);
    REQUIRE(placed && audio->PlayAt(placed.Value(), Vec3d(100.0, 0.0, 0.0)));
    REQUIRE(scene.fixture.audio->SetSoundMuted(asset, true));
    REQUIRE(scene.fixture.Frames(SettleFrames));
    const DebugTextBatch& batch = Texts(*scene.world);
    REQUIRE(batch.Labels().Size() == 1);
    CHECK(batch.Labels()[0].color == Color(128, 128, 128));
    // World의 에셋에서 찾지 못한 id는 순번으로 부른다.
    CHECK(batch.TextOf(batch.Labels()[0]).StartsWith("#2 ("));
}

// 앞 공급자가 묶음을 거의 채웠으면 남은 자리만 쓰고 멈춘다. 넘친 것으로 적히지 않는다.
TEST(EngineAudio_VisualizationLabelsStopWhenFull) {
    Scene scene;
    REQUIRE(scene.Ready());
    REQUIRE(scene.Play(*scene.world, DefaultArea(), Vec3d(100.0, 0.0, 0.0)).generation != 0);
    REQUIRE(scene.Play(*scene.world, DefaultArea(), Vec3d(200.0, 0.0, 0.0)).generation != 0);
    REQUIRE(scene.Run({"audio.visualize 1"}));
    AudioWorldSubsystem* audio = scene.world->GetSubsystem<AudioWorldSubsystem>();
    const DebugDrawView view;
    DebugTextBatch batch(scene.fixture.allocator);
    audio->DrawDebugText(view, batch);
    CHECK(batch.Labels().Size() == 2);

    batch.Clear();
    for (usize at = 0; at + 1 < DebugTextBatchMaxItems; ++at) {
        batch.AddLabel(Vec3d(0.0, 0.0, 0.0), "x");
    }

    REQUIRE(!batch.IsFull() && !batch.IsIncomplete());
    audio->DrawDebugText(view, batch);
    REQUIRE(batch.Labels().Size() == DebugTextBatchMaxItems);
    CHECK(batch.TextOf(batch.Labels()[DebugTextBatchMaxItems - 1]).StartsWith("#1 ("));
    CHECK(batch.IsFull() && !batch.IsIncomplete());
}

// 글자를 모으는 서브시스템이 없는 World도 재생과 선은 그대로다.
TEST(EngineAudio_VisualizationWithoutDebugText) {
    Scene scene;
    REQUIRE(scene.Ready());
    World* bare = scene.Create("AudioVisualizationBare", 2);
    REQUIRE(bare != nullptr && bare->GetSubsystem<DebugTextSubsystem>() == nullptr);
    REQUIRE(scene.Play(*bare, DefaultArea(), Vec3d(100.0, 0.0, 0.0)).generation != 0);
    REQUIRE(scene.Run({"audio.visualize 1"}));
    CHECK(LastLines(scene.fixture.allocator, *bare, LineBatcherType::Foreground).Size() ==
          PlaybackSphereLines);
    REQUIRE(scene.fixture.engine.DestroyWorld(bare));
    REQUIRE(scene.fixture.Frames(SettleFrames));
}

// 고르기: 컴포넌트(emitter) 재생만, 그 밖만이다.
TEST(EngineAudio_VisualizationSource) {
    Scene scene;
    REQUIRE(scene.Ready());
    AudioWorldSubsystem* audio = scene.world->GetSubsystem<AudioWorldSubsystem>();
    const Vec3d attachedAt(0.0, 300.0, 0.0);
    const Vec3d placedAt(0.0, -300.0, 0.0);
    auto emitter = audio->RegisterEmitter(attachedAt);
    REQUIRE(emitter);
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(scene.fixture.allocator, 0.2f, TestRate);
    REQUIRE(audio->PlayAttached(
        emitter.Value(), MakeSound(scene.fixture.allocator, pcm, true, 0, 0, DefaultArea())));
    REQUIRE(scene.Play(*scene.world, DefaultArea(), placedAt).generation != 0);
    Allocator& allocator = scene.fixture.allocator;
    REQUIRE(scene.Run({"audio.visualize 1"}));
    CHECK(LastLines(allocator, *scene.world, LineBatcherType::Foreground).Size() ==
          PlaybackSphereLines * 2);
    REQUIRE(scene.Run({"audio.visualize.source 1"}));
    Array<BatchedLine> lines = LastLines(allocator, *scene.world, LineBatcherType::Foreground);
    CHECK(lines.Size() == PlaybackSphereLines);
    CHECK(Near(FarthestFrom(lines, attachedAt, Color::Green()), PlaybackRadius));
    REQUIRE(scene.Run({"audio.visualize.source 2"}));
    lines = LastLines(allocator, *scene.world, LineBatcherType::Foreground);
    CHECK(lines.Size() == PlaybackSphereLines);
    CHECK(Near(FarthestFrom(lines, placedAt, Color::Green()), PlaybackRadius));
}

// 감쇠 모양 넷: 안쪽과 falloff 끝을 두 색으로 그린다. 장면 깊이로 가려지는 쪽(World)이다.
TEST(EngineAudio_VisualizationAttenuationShapes) {
    struct Case {
        SoundAttenuationShape shape;
        Vec3 extents;
        double inner;
        double outer;
    };
    // 기본 falloff는 3600이다. 상자의 가장 먼 점은 꼭짓점이다.
    constexpr double Falloff = 3600.0;
    const double root3 = math::Sqrt(3.0);
    const Case cases[] = {
        {SoundAttenuationShape::Sphere, Vec3(400.0f, 0.0f, 0.0f), 400.0, 400.0 + Falloff},
        {SoundAttenuationShape::Box, Vec3(100.0f, 100.0f, 100.0f), 100.0 * root3,
         (100.0 + Falloff) * root3},
        {SoundAttenuationShape::Capsule, Vec3(300.0f, 100.0f, 0.0f), 300.0, 300.0 + Falloff},
        {SoundAttenuationShape::Cone, Vec3(500.0f, 30.0f, 15.0f), 500.0, 500.0 + Falloff},
    };
    for (const Case& test : cases) {
        Scene scene;
        REQUIRE(scene.Ready());
        const Vec3d position(50.0, 0.0, 0.0);
        const SoundAttenuation area = Area(test.shape, test.extents);
        REQUIRE(scene.Play(*scene.world, area, position).generation != 0);
        // 같은 자리에 겹쳐 낸 소리는 한 번만 그린다.
        REQUIRE(scene.Play(*scene.world, area, position).generation != 0);
        REQUIRE(scene.Run({"audio.visualize 1", "audio.visualize.attenuation 1"}));
        const Array<BatchedLine> lines =
            LastLines(scene.fixture.allocator, *scene.world, LineBatcherType::World);
        const usize inner = CountColor(lines, InnerAreaColor);
        const usize outer = CountColor(lines, OuterAreaColor);
        CHECK(inner != 0 && inner == outer && inner + outer == lines.Size());
        if (test.shape == SoundAttenuationShape::Sphere) {
            CHECK(inner == AreaSphereLines);
        } else if (test.shape == SoundAttenuationShape::Box) {
            CHECK(inner == BoxLines);
        }

        CHECK(Near(FarthestFrom(lines, position, InnerAreaColor), test.inner));
        CHECK(Near(FarthestFrom(lines, position, OuterAreaColor), test.outer));
    }
}

// 겹친 모양은 실제로 그린 것과 견준다: 시작을 기다리는 재생은 뒤 재생을 가리지 않고, 방향이 다른
// 상자는 따로 그린다.
TEST(EngineAudio_VisualizationOverlappingAreas) {
    Scene scene;
    REQUIRE(scene.Ready());
    AudioWorldSubsystem* audio = scene.world->GetSubsystem<AudioWorldSubsystem>();
    Allocator& allocator = scene.fixture.allocator;
    const Vec3d position(50.0, 0.0, 0.0);
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(allocator, 0.2f, TestRate);
    const SoundSourceRef sound = MakeSound(
        allocator, pcm, true, 0, 0, Area(SoundAttenuationShape::Box, Vec3(100.0f, 200.0f, 300.0f)));
    auto clock = scene.fixture.audio->CreateBeatClock(AudioSceneId{}, BeatClockSettings{});
    REQUIRE(clock);
    // 돌지 않는 박자표를 기다린다.
    PlayOptions onBeat;
    BeatPlay beat;
    beat.clock = clock.Value();
    beat.boundary.quantization = audio::BeatQuantization::Bar;
    onBeat.beat = Move(beat);
    REQUIRE(audio->PlayAt(sound, position, Move(onBeat)));
    REQUIRE(scene.Run({"audio.visualize 1", "audio.visualize.attenuation 1"}));
    CHECK(LastLines(allocator, *scene.world, LineBatcherType::World).IsEmpty());

    REQUIRE(audio->PlayAt(sound, position));
    REQUIRE(scene.fixture.Frames(SettleFrames));
    CHECK(LastLines(allocator, *scene.world, LineBatcherType::World).Size() == BoxLines * 2);

    const Quatd turned = Quatd::FromUnitAxisAngle(Vec3d::Up(), math::HalfPi<double>);
    REQUIRE(audio->PlayAt(sound, position, turned));
    REQUIRE(scene.fixture.Frames(SettleFrames));
    CHECK(LastLines(allocator, *scene.world, LineBatcherType::World).Size() == BoxLines * 4);
}

// 고른 재생이 있으면 그 모양만 그리고, 끝나면 다시 모두 그린다.
TEST(EngineAudio_VisualizationSelectedPlayback) {
    Scene scene;
    REQUIRE(scene.Ready());
    const Vec3d first(100.0, 0.0, 0.0);
    const Vec3d second(-100.0, 0.0, 0.0);
    REQUIRE(scene.Play(*scene.world, DefaultArea(), first).generation != 0);
    const PlaybackHandle chosen = scene.Play(*scene.world, DefaultArea(), second);
    REQUIRE(chosen.generation != 0);
    Allocator& allocator = scene.fixture.allocator;
    REQUIRE(scene.Run({"audio.visualize 1", "audio.visualize.attenuation 1"}));
    CHECK(LastLines(allocator, *scene.world, LineBatcherType::World).Size() == AreaSphereLines * 4);

    scene.fixture.audio->SetVisualizedPlayback(chosen);
    REQUIRE(scene.fixture.Frames(2));
    const Array<BatchedLine> lines = LastLines(allocator, *scene.world, LineBatcherType::World);
    CHECK(lines.Size() == AreaSphereLines * 2);
    CHECK(Near(FarthestFrom(lines, second, InnerAreaColor), 400.0));

    REQUIRE(scene.world->GetSubsystem<AudioWorldSubsystem>()->Stop(chosen, 0));
    REQUIRE(scene.fixture.Frames(SettleFrames));
    CHECK(scene.fixture.audio->VisualizedPlayback().generation == 0);
    CHECK(LastLines(allocator, *scene.world, LineBatcherType::World).Size() == AreaSphereLines * 2);
}

// 리버브 영역: 듣는 자리가 들었으면 노랑, 아니면 청록, 리버브를 쓰지 않으면 회색이다.
TEST(EngineAudio_VisualizationReverbZones) {
    Scene scene;
    REQUIRE(scene.Ready());
    AudioWorldSubsystem* audio = scene.world->GetSubsystem<AudioWorldSubsystem>();
    constexpr double HalfExtent = 500.0;
    auto box =
        VolumeShape::TryBox(Vec3d(), Quatd::Identity(), Vec3d(HalfExtent, HalfExtent, HalfExtent));
    REQUIRE(box);
    REQUIRE(audio->RegisterReverbZone(box.Value(), ReverbZoneValue{}));
    audio->SetListener(Vec3d(), Quatd::Identity());
    Allocator& allocator = scene.fixture.allocator;
    REQUIRE(scene.Run({"audio.visualize 1", "audio.visualize.reverb 1"}));
    Array<BatchedLine> lines = LastLines(allocator, *scene.world, LineBatcherType::World);
    CHECK(lines.Size() == BoxLines && CountColor(lines, Color::Yellow()) == BoxLines);
    CHECK(LastLines(allocator, *scene.other, LineBatcherType::World).IsEmpty());

    audio->SetListener(Vec3d(HalfExtent * 4.0, 0.0, 0.0), Quatd::Identity());
    REQUIRE(scene.fixture.Frames(SettleFrames));
    lines = LastLines(allocator, *scene.world, LineBatcherType::World);
    CHECK(lines.Size() == BoxLines && CountColor(lines, Color::Cyan()) == BoxLines);
}

// World가 끝나면 쥐고 있던 들여다보기를 놓는다(다른 World가 쥔 것은 남는다).
TEST(EngineAudio_VisualizationReleasesOnWorldEnd) {
    Scene scene;
    REQUIRE(scene.Ready());
    REQUIRE(scene.Run({"audio.visualize 1"}));
    CHECK(scene.fixture.audio->IsInspecting());
    REQUIRE(scene.fixture.engine.DestroyWorld(scene.world));
    CHECK(scene.fixture.audio->IsInspecting());
    REQUIRE(scene.fixture.engine.DestroyWorld(scene.other));
    CHECK(!scene.fixture.audio->IsInspecting());
}

#endif

} // namespace audio_visualization_tests_file
