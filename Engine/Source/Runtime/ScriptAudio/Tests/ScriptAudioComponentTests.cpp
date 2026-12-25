#include "ScriptAudioTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioComponent.h>
#include <EngineAudio/AudioFadeCurve.generated.h>
#include <EngineAudio/AudioFadeCurve.h>
#include <EngineAudio/AudioPlayState.generated.h>
#include <EngineAudio/AudioPlayState.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphProgram.h>

// AudioComponent의 Sparks 함수와 이벤트 시험이다(Docs/Design/AudioSystem 3.63.15절 AU11g4,
// 3.63.16절 4). SoundCaller가 Act의 번호대로 함수를 하나씩 부르고 결과를 Code에 적는다. 소리가
// 바뀌는지는 재생 스냅숏으로 본다. 각 함수의 자세한 규칙은 EngineAudio 시험이 본다.
using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::test::script_audio;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_audio_component_tests_file {

namespace {

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object" },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true },
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "AudioPlayState", "id": @{AudioPlayState}, "kind": "enum", "cases": [ "Playing", "Stopped", "Paused", "FadingIn", "FadingOut" ] },
{ "name": "AudioFadeCurve", "id": @{AudioFadeCurve}, "kind": "enum", "cases": [ "Linear", "Logarithmic", "SCurve", "Sine" ] },
{ "name": "SoundSource", "id": @{SoundSource}, "kind": "asset" },
{ "name": "AttenuationSettings", "id": @{AttenuationSettings}, "kind": "asset" },
{ "name": "SoundCategory", "id": @{SoundCategory}, "kind": "asset" },
{ "name": "AudioComponent", "id": @{AudioComponent}, "kind": "object", "base": "Component", "functions": [
  { "name": "Play", "id": @{AudioComponent:ScriptPlay}, "returns": "Result<void>" },
  { "name": "PlayFrom", "id": @{AudioComponent:ScriptPlayFrom}, "parameters": [ { "name": "startSeconds", "type": "float32" } ], "returns": "Result<void>" },
  { "name": "Stop", "id": @{AudioComponent:ScriptStop} },
  { "name": "FadeIn", "id": @{AudioComponent:ScriptFadeIn}, "parameters": [ { "name": "seconds", "type": "float32" }, { "name": "level", "type": "float32" }, { "name": "curve", "type": "AudioFadeCurve" } ], "returns": "Result<void>" },
  { "name": "FadeOut", "id": @{AudioComponent:ScriptFadeOut}, "parameters": [ { "name": "seconds", "type": "float32" }, { "name": "level", "type": "float32" }, { "name": "curve", "type": "AudioFadeCurve" } ], "returns": "Result<void>" },
  { "name": "AdjustVolume", "id": @{AudioComponent:ScriptAdjustVolume}, "parameters": [ { "name": "seconds", "type": "float32" }, { "name": "level", "type": "float32" }, { "name": "curve", "type": "AudioFadeCurve" } ], "returns": "Result<void>" },
  { "name": "SetPaused", "id": @{AudioComponent:SetPaused}, "parameters": [ { "name": "paused", "type": "bool" } ], "returns": "Result<void>" },
  { "name": "IsPaused", "id": @{AudioComponent:IsPaused}, "returns": "bool", "pure": true },
  { "name": "IsPlaying", "id": @{AudioComponent:IsPlaying}, "returns": "bool", "pure": true },
  { "name": "IsVirtualized", "id": @{AudioComponent:IsVirtualized}, "returns": "bool", "pure": true },
  { "name": "PlayState", "id": @{AudioComponent:PlayState}, "returns": "AudioPlayState", "pure": true },
  { "name": "SetVolumeMultiplier", "id": @{AudioComponent:SetVolumeMultiplier}, "parameters": [ { "name": "value", "type": "float32" } ], "returns": "Result<void>" },
  { "name": "SetPitchMultiplier", "id": @{AudioComponent:SetPitchMultiplier}, "parameters": [ { "name": "value", "type": "float32" } ], "returns": "Result<void>" },
  { "name": "SetLowPassFilter", "id": @{AudioComponent:SetLowPassFilter}, "parameters": [ { "name": "enabled", "type": "bool" }, { "name": "frequency", "type": "float32" } ], "returns": "Result<void>" },
  { "name": "SetHighPassFilter", "id": @{AudioComponent:SetHighPassFilter}, "parameters": [ { "name": "enabled", "type": "bool" }, { "name": "frequency", "type": "float32" } ], "returns": "Result<void>" },
  { "name": "SetFloatParameter", "id": @{AudioComponent:SetFloatParameter}, "parameters": [ { "name": "name", "type": "string" }, { "name": "value", "type": "float32" } ], "returns": "Result<void>" },
  { "name": "SetIntParameter", "id": @{AudioComponent:SetIntParameter}, "parameters": [ { "name": "name", "type": "string" }, { "name": "value", "type": "int32" } ], "returns": "Result<void>" },
  { "name": "SetBoolParameter", "id": @{AudioComponent:SetBoolParameter}, "parameters": [ { "name": "name", "type": "string" }, { "name": "value", "type": "bool" } ], "returns": "Result<void>" },
  { "name": "SetTimeParameter", "id": @{AudioComponent:SetTimeParameter}, "parameters": [ { "name": "name", "type": "string" }, { "name": "seconds", "type": "float64" } ], "returns": "Result<void>" },
  { "name": "SetStringParameter", "id": @{AudioComponent:SetStringParameter}, "parameters": [ { "name": "name", "type": "string" }, { "name": "text", "type": "string" } ], "returns": "Result<void>" },
  { "name": "TriggerParameter", "id": @{AudioComponent:TriggerParameter}, "parameters": [ { "name": "name", "type": "string" } ], "returns": "Result<void>" },
  { "name": "ResetParameters", "id": @{AudioComponent:ResetParameters} },
  { "name": "SetSoundAsset", "id": @{AudioComponent:SetSoundAsset}, "parameters": [ { "name": "asset", "type": "Soft<SoundSource>?" } ], "returns": "Result<void>" },
  { "name": "SetAttenuationAsset", "id": @{AudioComponent:SetAttenuationAsset}, "parameters": [ { "name": "asset", "type": "Soft<AttenuationSettings>?" } ], "returns": "Result<void>" },
  { "name": "SetCategoryAsset", "id": @{AudioComponent:SetCategoryAsset}, "parameters": [ { "name": "asset", "type": "Soft<SoundCategory>?" } ], "returns": "Result<void>" } ],
  "events": [
  { "name": "PlayStateChanged", "id": @{AudioComponent.playStateChanged}, "parameters": [ { "name": "state", "type": "AudioPlayState" } ] },
  { "name": "PlaybackFinished", "id": @{AudioComponent.playbackFinished} },
  { "name": "VirtualizationChanged", "id": @{AudioComponent.virtualizationChanged}, "parameters": [ { "name": "virtualized", "type": "bool" } ] } ] }
] })";

// Act는 아래 enum Act의 값이다. Code는 0 성공, 1 InvalidArgument, 2 다른 오류, -1 부르지 않음이다.
// Current는 PlayState의 값, Heard는 PlayStateChanged가 준 마지막 값이다.
constexpr StringView Program = R"(fn CodeOf(error: Error?): int {
    if (error == null) { return 0; }
    if (error == Error.InvalidArgument) { return 1; }
    return 2;
}

fn NumberOf(state: AudioPlayState): int {
    if (state == AudioPlayState.Playing) { return 0; }
    if (state == AudioPlayState.Stopped) { return 1; }
    if (state == AudioPlayState.Paused) { return 2; }
    if (state == AudioPlayState.FadingIn) { return 3; }
    return 4;
}

class SoundCaller : ScriptableComponent {
    var Speaker: AudioComponent?;
    var Act: int = 0;
    var Code: int = -1;
    var Current: int = -1;
    var Flags: int = -1;
    var Heard: int = -1;
    var Changes: int = 0;
    var Finished: int = 0;
    var Virtuals: int = 0;

    on Speaker.PlayStateChanged(state: AudioPlayState) {
        Heard = NumberOf(state);
        Changes = Changes + 1;
    }

    on Speaker.PlaybackFinished() {
        Finished = Finished + 1;
    }

    on Speaker.VirtualizationChanged(virtualized: bool) {
        if (virtualized) {
            Virtuals = Virtuals + 1;
        } else {
            Virtuals = Virtuals + 10;
        }
    }

    fn CallPlayback(s: AudioComponent) {
        if (Act == 1) { Code = CodeOf(s.SetSoundAsset(Asset("/Game/P1")).Error); }
        if (Act == 2) { Code = CodeOf(s.Play().Error); }
        if (Act == 3) { Code = CodeOf(s.PlayFrom(0.05).Error); }
        if (Act == 4) { Code = CodeOf(s.PlayFrom(-1.0).Error); }
        if (Act == 5) { Code = CodeOf(s.PlayFrom(1000.0).Error); }
        if (Act == 6) { s.Stop(); Code = 0; }
        if (Act == 7) { Code = CodeOf(s.FadeIn(0.5, 1.0, AudioFadeCurve.Linear).Error); }
        if (Act == 8) { Code = CodeOf(s.FadeOut(0.05, 0.0, AudioFadeCurve.Sine).Error); }
        if (Act == 9) { Code = CodeOf(s.AdjustVolume(0.0, 0.5, AudioFadeCurve.SCurve).Error); }
        if (Act == 10) { Code = CodeOf(s.AdjustVolume(-1.0, 0.5, AudioFadeCurve.Logarithmic).Error); }
        if (Act == 11) { Code = CodeOf(s.SetPaused(true).Error); }
        if (Act == 12) { Code = CodeOf(s.SetPaused(false).Error); }
    }

    fn CallValues(s: AudioComponent) {
        if (Act == 20) { Code = CodeOf(s.SetVolumeMultiplier(0.5).Error); }
        if (Act == 21) { Code = CodeOf(s.SetVolumeMultiplier(-1.0).Error); }
        if (Act == 22) { Code = CodeOf(s.SetPitchMultiplier(1.5).Error); }
        if (Act == 23) { Code = CodeOf(s.SetLowPassFilter(true, 5000.0).Error); }
        if (Act == 24) { Code = CodeOf(s.SetHighPassFilter(true, 40.0).Error); }
        if (Act == 25) { Code = CodeOf(s.SetSoundAsset(null).Error); }
        if (Act == 26) { Code = CodeOf(s.SetAttenuationAsset(null).Error); }
        if (Act == 27) { Code = CodeOf(s.SetCategoryAsset(null).Error); }
    }

    fn CallParameters(s: AudioComponent) {
        if (Act == 30) {
            Code = CodeOf(s.SetFloatParameter("Level", 0.25).Error)
                + CodeOf(s.SetIntParameter("Count", 3).Error)
                + CodeOf(s.SetBoolParameter("Wet", true).Error)
                + CodeOf(s.SetTimeParameter("Delay", 0.5).Error)
                + CodeOf(s.SetStringParameter("Ground", "Grass").Error)
                + CodeOf(s.TriggerParameter("Go").Error);
        }

        if (Act == 31) { Code = CodeOf(s.SetFloatParameter("", 0.25).Error); }
        if (Act == 32) { s.ResetParameters(); Code = 0; }
    }

    on Tick() {
        if (let s = Speaker) {
            CallPlayback(s);
            CallValues(s);
            CallParameters(s);
            Act = 0;
            Current = NumberOf(s.PlayState());
            Flags = 0;
            if (s.IsPlaying()) { Flags = Flags + 1; }
            if (s.IsPaused()) { Flags = Flags + 2; }
            if (s.IsVirtualized()) { Flags = Flags + 4; }
        }
    }
}
)";

enum class Act : int64 {
    SetSound = 1,
    Play,
    PlayFrom,
    PlayFromNegative,
    PlayFromPastEnd,
    Stop,
    FadeIn,
    FadeOut,
    AdjustVolume,
    AdjustVolumeBad,
    Pause,
    Resume,
    Volume = 20,
    VolumeBad,
    Pitch,
    LowPass,
    HighPass,
    ClearSound,
    ClearAttenuation,
    ClearCategory,
    Parameters = 30,
    ParameterBad,
    ResetParameters
};

constexpr int64 Succeeded = 0;
constexpr int64 Invalid = 1;
// SoundCaller.Flags의 비트다.
constexpr int64 FlagPlaying = 1;
constexpr int64 FlagPaused = 2;

constexpr TypeId CallerType{0, 0xf01};
constexpr Guid SpeakerId{0, 0xf11};
constexpr Guid ActId{0, 0xf12};
constexpr Guid CodeId{0, 0xf13};
constexpr Guid CurrentId{0, 0xf14};
constexpr Guid FlagsId{0, 0xf15};
constexpr Guid HeardId{0, 0xf16};
constexpr Guid ChangesId{0, 0xf17};
constexpr Guid FinishedId{0, 0xf18};
constexpr Guid VirtualsId{0, 0xf19};
// 명령이 제어 쪽에 닿고 스냅숏에 나타나기까지 넉넉한 엔진 frame 수다.
constexpr uint32 SettleFrames = 4;

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.SoundCaller", "id": "00000000000000000000000000000f01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.SoundCaller.Speaker", "id": "00000000000000000000000000000f11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.SoundCaller.Act", "id": "00000000000000000000000000000f12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.SoundCaller.Code", "id": "00000000000000000000000000000f13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.SoundCaller.Current", "id": "00000000000000000000000000000f14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.SoundCaller.Flags", "id": "00000000000000000000000000000f15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.SoundCaller.Heard", "id": "00000000000000000000000000000f16", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.SoundCaller.Changes", "id": "00000000000000000000000000000f17", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.SoundCaller.Finished", "id": "00000000000000000000000000000f18", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.SoundCaller.Virtuals", "id": "00000000000000000000000000000f19", "aliases": [], "retired": false }
] })json";

// 스크립트가 Level에 쓰는 값과 그래프의 기본값이다.
constexpr float ScriptLevel = 0.25f;
constexpr float GraphDefaultLevel = 0.5f;
constexpr float GraphClipLevel = 0.8f;
constexpr uint32 GraphFrames = engine_audio_test::TestRate * 4;

// OnPlay → Clip Player → Gain(입력 Level) → mono 출력이다.
SoundSourceRef LevelGraph(Allocator& allocator) noexcept {
    using namespace rocks::soundgraph;
    SoundGraphBuilder builder(allocator);
    SoundNodeSettings mono;
    mono.ints[0] = 1;
    auto player = builder.AddNode("Sound.ClipPlayer", mono);
    auto gain = builder.AddNode("Sound.Gain", {});
    auto pcm =
        builder.AddClip(engine_audio_test::MakeConstantPcm(allocator, GraphClipLevel, GraphFrames));
    if (!player || !gain || !pcm) {
        return SoundSourceRef{};
    }

    SoundValue clipValue = SoundValue::Of(SoundPinType::Clip);
    clipValue.intValue = static_cast<int32>(pcm.Value());
    auto clip = builder.AddInput("Clip", SoundPinType::Clip, clipValue);
    auto level =
        builder.AddInput("Level", SoundPinType::Float, SoundValue::Float(GraphDefaultLevel));
    const bool ok = clip && level &&
                    builder.ConnectInput(SoundGraphOnPlayInput, player.Value(), 0).IsOk() &&
                    builder.ConnectInput(clip.Value(), player.Value(), 2).IsOk() &&
                    builder.Connect(player.Value(), 10, gain.Value(), 0).IsOk() &&
                    builder.ConnectInput(level.Value(), gain.Value(), 1).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, gain.Value(), 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        return SoundSourceRef{};
    }

    auto factory = SharedPtr<SoundGraphGeneratorFactory>::TryMake(
        allocator, allocator, Move(built.Value()), engine_audio_test::TestRate);
    if (!factory) {
        return SoundSourceRef{};
    }

    SoundPlayable playable;
    playable.generator = SharedPtr<SoundGeneratorFactory>(Move(factory.Value()));
    auto sound = SoundSourceRef::TryCreate(allocator, playable);
    return sound ? sound.Value() : SoundSourceRef{};
}

// AudioComponent 하나와 그것을 부르는 SoundCaller를 단 Actor다. 소리는 쿠킹한 반복 clip P1이다.
struct ComponentScene : ScriptAudioScene {
    explicit ComponentScene(AssetEnv& sceneEnv) noexcept
        : ScriptAudioScene(sceneEnv, true, {SchemaText, Program, Manifest}) {
        cookedLoop = true;
        componentAssets = true;
    }

    bool Start() noexcept {
        if (!Prepare() || !AddModule() || !MakeWorld() || !world->BeginPlay() ||
            !audio.audio->BeginInspection()) {
            return FailWith("scene", "start");
        }

        auto actor = world->SpawnActorDeferred<Actor>();
        auto added = actor ? world->AddComponent<AudioComponent>(actor.Value())
                           : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        if (!added) {
            return FailWith("spawn", "speaker");
        }

        speaker = added.Value();
        const bool quiet = world
                               ->With<AudioComponent>(speaker,
                                                      [](AudioComponent& value) noexcept {
                                                          value.autoActivate = false;
                                                          value.allowSpatialization = false;
                                                      })
                               .IsOk();
        // 이벤트는 Enable 때 묶으므로 필드를 먼저 쓴다.
        caller = Add(actor.Value(), CallerType);
        return quiet && !caller.IsNull() && WriteRef(caller, SpeakerId, speaker) &&
                       world->FinishSpawning(actor.Value())
                   ? true
                   : FailWith("spawn", "caller");
    }

    // 다음 Tick에 act를 부르게 하고 그 결과를 돌려준다.
    int64 Call(Act act) noexcept {
        if (!WriteInt(caller, CodeId, -1) || !WriteInt(caller, ActId, static_cast<int64>(act)) ||
            !Tick(SettleFrames)) {
            return -1;
        }

        return Read(CodeId);
    }

    int64 Read(Guid id) noexcept {
        return IntOf(caller, id);
    }

    // Tick을 한 번 더 돌려 읽은 상태다.
    int64 State() noexcept {
        return Tick() ? Read(CurrentId) : -1;
    }

    // speaker가 내는 재생의 스냅숏이다(없으면 기본값 — component가 null이라 아래 확인이 실패한다).
    AudioPlaybackSnapshot Snapshot() noexcept {
        for (const AudioPlaybackSnapshot& playback : audio.audio->PlaybackSnapshots()) {
            if (playback.component == speaker) {
                return playback;
            }
        }

        return AudioPlaybackSnapshot{};
    }

    // 지금 들리는 크기다.
    float Peak() noexcept {
        Array<float> chunk(env.allocator);
        if (!chunk.TryResize(static_cast<usize>(engine_audio_test::PumpFrames) * 2) ||
            !audio.Frames(SettleFrames)) {
            return -1.0f;
        }

        const float peak = engine_audio_test::CapturePeak(audio, chunk).left;
        audio.audio->Device()->NullOutput()->CaptureTo(Span<float>());
        return peak;
    }

    // 그래프에 없는 이름이나 다른 타입으로 온 파라미터의 수다.
    uint64 Unknown() noexcept {
        return audio.audio->ControlStats().graphParameterUnknown;
    }

    ObjectHandle speaker;
    ObjectHandle caller;
};

bool Near(float actual, float expected) noexcept {
    constexpr float Tolerance = 1.0e-2f;
    return math::Abs(actual - expected) < Tolerance * math::Max(1.0f, math::Abs(expected));
}

int64 NumberOf(AudioPlayState state) noexcept {
    return static_cast<int64>(state);
}

} // namespace

// 에셋을 정하고 재생, 멈춤, 정지와 페이드를 부른다. 상태 함수와 이벤트가 그것을 따라간다. 잘못된
// 인자는 InvalidArgument로 돌아온다.
TEST(ScriptAudioComponent_PlaybackFunctionsAndEvents) {
    Logs logs;
    AssetEnv env;
    ComponentScene scene(env);
    REQUIRE(scene.Start());
    CHECK(scene.State() == NumberOf(AudioPlayState::Stopped));
    CHECK(scene.Read(FlagsId) == 0);
    CHECK(scene.Call(Act::SetSound) == Succeeded);
    CHECK(scene.Call(Act::Play) == Succeeded);
    CHECK(scene.State() == NumberOf(AudioPlayState::Playing));
    CHECK(scene.Read(FlagsId) == FlagPlaying);
    CHECK(scene.Read(HeardId) == NumberOf(AudioPlayState::Playing));
    CHECK(scene.Snapshot().component == scene.speaker);

    CHECK(scene.Call(Act::Pause) == Succeeded);
    CHECK(scene.State() == NumberOf(AudioPlayState::Paused));
    CHECK((scene.Read(FlagsId) & FlagPaused) != 0);
    CHECK(scene.Snapshot().paused);
    CHECK(scene.Call(Act::Resume) == Succeeded);
    CHECK(scene.State() == NumberOf(AudioPlayState::Playing));
    CHECK(!scene.Snapshot().paused);

    CHECK(scene.Call(Act::AdjustVolume) == Succeeded);
    CHECK(Near(scene.Snapshot().volume, 0.5f));
    CHECK(scene.Call(Act::AdjustVolumeBad) == Invalid);

    CHECK(scene.Read(FinishedId) == 0);
    CHECK(scene.Call(Act::Stop) == Succeeded);
    REQUIRE(scene.audio.RunUntilIdle());
    CHECK(scene.State() == NumberOf(AudioPlayState::Stopped));
    CHECK(scene.Read(FinishedId) == 1);
    CHECK(scene.Read(HeardId) == NumberOf(AudioPlayState::Stopped));

    CHECK(scene.Call(Act::FadeIn) == Succeeded);
    CHECK(scene.State() == NumberOf(AudioPlayState::FadingIn));
    CHECK(scene.Call(Act::FadeOut) == Succeeded);
    // 끝났다는 통지는 소리가 멈춘 다음 엔진 프레임에 온다.
    REQUIRE(scene.audio.RunUntilIdle() && scene.audio.Frames(SettleFrames));
    CHECK(scene.State() == NumberOf(AudioPlayState::Stopped));
    CHECK(scene.Read(FinishedId) == 2);
    // Playing, Paused, Playing, Stopped, FadingIn, FadingOut, Stopped다.
    CHECK(scene.Read(ChangesId) == 7);

    CHECK(scene.Call(Act::PlayFrom) == Succeeded);
    CHECK(scene.State() == NumberOf(AudioPlayState::Playing));
    // 받지 않는 자리는 재생 중인 소리를 건드리지 않는다.
    CHECK(scene.Call(Act::PlayFromNegative) == Invalid);
    CHECK(scene.Call(Act::PlayFromPastEnd) == Invalid);
    CHECK(scene.State() == NumberOf(AudioPlayState::Playing));
    CHECK(scene.Snapshot().component == scene.speaker);
    CHECK(scene.Read(FinishedId) == 2);
    CHECK(scene.session.Runtime()->Session().Faults().Size() == 0);
    CHECK(logs.Warnings() == 0);
}

// 재생 값과 에셋 비우기다.
TEST(ScriptAudioComponent_Values) {
    Logs logs;
    AssetEnv env;
    ComponentScene scene(env);
    REQUIRE(scene.Start());
    CHECK(scene.Call(Act::SetSound) == Succeeded);
    CHECK(scene.Call(Act::Volume) == Succeeded);
    CHECK(scene.Call(Act::VolumeBad) == Invalid);
    CHECK(scene.Call(Act::Pitch) == Succeeded);
    CHECK(scene.Call(Act::LowPass) == Succeeded);
    CHECK(scene.Call(Act::HighPass) == Succeeded);
    CHECK(scene.Call(Act::Play) == Succeeded);
    REQUIRE(scene.Tick(SettleFrames));
    const AudioPlaybackSnapshot playback = scene.Snapshot();
    CHECK(playback.component == scene.speaker);
    CHECK(Near(playback.volume, 0.5f));
    CHECK(Near(playback.pitch, 1.5f));
    CHECK(Near(playback.lowPassHz, 5000.0f));
    CHECK(Near(playback.highPassHz, 40.0f));

    CHECK(scene.Call(Act::ClearAttenuation) == Succeeded);
    CHECK(scene.Call(Act::ClearCategory) == Succeeded);
    CHECK(scene.Call(Act::ClearSound) == Succeeded);
    CHECK(scene.world
              ->With<AudioComponent>(
                  scene.speaker,
                  [](AudioComponent& value) noexcept { CHECK(value.SoundAsset().IsNull()); })
              .IsOk());
    REQUIRE(scene.audio.RunUntilIdle());
    CHECK(scene.State() == NumberOf(AudioPlayState::Stopped));
    CHECK(scene.session.Runtime()->Session().Faults().Size() == 0);
}

// 파라미터가 재생 중인 그래프에 닿는다. 값은 소리의 크기로, 그래프에 없는 나머지 다섯은 모르는
// 이름의 수로 본다. 지우면 다음 재생부터 그래프의 기본값이다.
TEST(ScriptAudioComponent_Parameters) {
    Logs logs;
    AssetEnv env;
    ComponentScene scene(env);
    REQUIRE(scene.Start());
    const SoundSourceRef graph = LevelGraph(env.allocator);
    REQUIRE(graph.IsValid());
    REQUIRE(scene.world->With<AudioComponent>(scene.speaker, [&](AudioComponent& value) noexcept {
        CHECK(value.SetSound(graph).IsOk());
    }));
    CHECK(scene.Call(Act::Play) == Succeeded);
    const float usual = scene.Peak();
    CHECK(usual > 0.0f);
    CHECK(scene.Unknown() == 0);
    CHECK(scene.Call(Act::Parameters) == Succeeded);
    CHECK(Near(scene.Peak(), usual * ScriptLevel / GraphDefaultLevel));
    CHECK(scene.Unknown() == 5);
    CHECK(scene.Call(Act::ParameterBad) == Invalid);

    CHECK(scene.Call(Act::ResetParameters) == Succeeded);
    CHECK(scene.Call(Act::Play) == Succeeded);
    CHECK(Near(scene.Peak(), usual));
    CHECK(scene.Unknown() == 5);
    CHECK(scene.session.Runtime()->Session().Faults().Size() == 0);
}

// 가상이 되거나 돌아온 알림도 스크립트가 받는다.
TEST(ScriptAudioComponent_VirtualizationEvent) {
    Logs logs;
    AssetEnv env;
    ComponentScene scene(env);
    REQUIRE(scene.Start());
    AudioComponent* speaker = nullptr;
    REQUIRE(scene.world->With<AudioComponent>(
        scene.speaker, [&](AudioComponent& value) noexcept { speaker = &value; }));
    speaker->virtualizationChanged.Broadcast(
        {scene.world->Objects(), scene.world->Access(), scene.speaker}, true);
    speaker->virtualizationChanged.Broadcast(
        {scene.world->Objects(), scene.world->Access(), scene.speaker}, false);
    REQUIRE(scene.Tick());
    CHECK(scene.Read(VirtualsId) == 11);
    CHECK(scene.session.Runtime()->Session().Faults().Size() == 0);
    CHECK(logs.Warnings() == 0);
}

} // namespace script_audio_component_tests_file
