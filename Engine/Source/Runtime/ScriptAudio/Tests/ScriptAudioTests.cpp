#include "ScriptAudioTestSupport.h"

// Sparks 오디오 시험이다(Docs/Design/ScriptRuntime/26-EI5f.ko.md 30.1절 f-D9 — EI5f2): 쿠킹한
// SoundClip 패키지(`/Game/P1` 반복, `/Game/P2` 한 번, `/Game/P3` 상주 아님, `/Game/P4` PCM 없음)를
// AssetManager에 올리고 시험이 PCM을 넣는다(호스트의 LoadCookedClip 자리). 결정적 엔진 오디오
// (Inline 제어·Manual render·Null 장치)를 바깥 Subsystem으로 둔 게임 World에서 스크립트 component가
// `World.Audio.Play2D`·`PlayAt`·`StartLoop`을 부른다. loop 값이 끝나면(null 대입·블록 끝·비활성·
// 파괴·World 종료) fade-stop하고, `IsPlaying`·`Stop`·`Pause`·`Resume`·`IsPaused`(30.5절 EI5f3)는 그
// 재생을 본다. 실패는 null·Warning이고 엔진 오디오가 없으면 실패가 아니다.
using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::test::script_audio;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_audio_tests_file {

namespace {

// `World.Audio`는 ScriptAudioSystem(문맥 필드 `audio`), 함수와 `LoopHandle`은 ScriptAudio의 ID다.
constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object" },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true },
{ "name": "SoundAsset", "id": @{SoundSource}, "kind": "asset" },
{ "name": "LoopHandle", "id": "00000000534155440000004c4f4f5001", "kind": "object", "held": true, "functions": [
  { "name": "IsPlaying", "id": "00000000534155440000004953504c01", "returns": "bool", "pure": true },
  { "name": "Stop", "id": "000000005341554400000053544f5001" },
  { "name": "Pause", "id": "00000000534155440000005041555301" },
  { "name": "Resume", "id": "00000000534155440000005245535501" },
  { "name": "IsPaused", "id": "00000000534155440000004953504101", "returns": "bool", "pure": true } ] },
{ "name": "AudioSystem", "id": @{ScriptAudioSystem}, "kind": "object", "functions": [
  { "name": "Play2D", "id": "0000000053415544000000504c324401", "parameters": [ { "name": "sound", "type": "SoundAsset" } ], "oneShot": true },
  { "name": "PlayAt", "id": "0000000053415544000000504c415401", "parameters": [ { "name": "sound", "type": "SoundAsset" }, { "name": "location", "type": "vec3" } ], "oneShot": true },
  { "name": "StartLoop", "id": "0000000053415544000000534c4f5001", "parameters": [ { "name": "sound", "type": "SoundAsset" } ], "returns": "LoopHandle?", "effects": [ "acquire" ] } ] },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "fields": [
  { "name": "Audio", "computed": true, "getter": @{ScriptWorldContext:Audio}, "type": "AudioSystem", "access": "read" } ], "events": [
  { "name": "GameStarted", "id": @{ScriptWorldContext.gameStarted} } ] }
] })";

// Looper는 Enable에서 반복 사운드 loop를 쥐고(SL 7.1절 — 획득은 Tick 계열에서 할 수 없다), Tick마다
// IsPlaying을 Playing에 적는다. Drop이 1이면 null을 넣는다. Once는 한 번 사운드로 Play2D·PlayAt과
// loop를 시작하고 Halt가 1이면 Stop한다. Scoped는 GameStarted 지역 값으로 두 번 기다린다.
// Broken은 상주 아닌 사운드·PCM 없는 사운드를 부른다. Pauser는 반복 loop를 쥐고 Tick마다 Act(1
// Pause, 2 Resume, 3 null 대입)를 한 뒤 IsPaused·IsPlaying을 적는다.
constexpr StringView Program = R"(class Looper : ScriptableComponent {
    var Drop: int = 0;
    var Playing: int = -1;
    var Hum: LoopHandle? = null;

    on Enable() {
        Hum = World.Audio.StartLoop(Asset("/Game/P1"));
    }

    on Tick() {
        if (Drop == 1) {
            Hum = null;
            Drop = 0;
        }

        if (Hum?.IsPlaying() ?? false) {
            Playing = 1;
        } else {
            Playing = 0;
        }
    }
}

class Once : ScriptableComponent {
    var Halt: int = 0;
    var Playing: int = -1;
    var Hum: LoopHandle? = null;

    on Enable() {
        World.Audio.Play2D(Asset("/Game/P2"));
        World.Audio.PlayAt(Asset("/Game/P2"), vec3(100.0, 0.0, 0.0));
        Hum = World.Audio.StartLoop(Asset("/Game/P2"));
    }

    on Tick() {
        if (Halt == 1) {
            Hum?.Stop();
            Halt = 0;
        }

        if (Hum?.IsPlaying() ?? false) {
            Playing = 1;
        } else {
            Playing = 0;
        }
    }
}

class Scoped : ScriptableComponent {
    var Step: int = 0;

    @skipWhileBusy
    on World.GameStarted() {
        let hum = World.Audio.StartLoop(Asset("/Game/P1"));
        Step = 1;
        await NextTick();
        Step = 2;
        await NextTick();
        Step = 3;
    }
}

class Broken : ScriptableComponent {
    var Nulls: int = 0;
    var Gone: LoopHandle? = null;
    var Mute: LoopHandle? = null;

    on Enable() {
        Gone = World.Audio.StartLoop(Asset("/Game/P3"));
        Mute = World.Audio.StartLoop(Asset("/Game/P4"));
        World.Audio.Play2D(Asset("/Game/P4"));
        if (Gone == null) {
            Nulls += 1;
        }

        if (Mute == null) {
            Nulls += 1;
        }
    }
}

class Pauser : ScriptableComponent {
    var Act: int = 0;
    var Paused: int = -1;
    var Playing: int = -1;
    var Hum: LoopHandle? = null;

    on Enable() {
        Hum = World.Audio.StartLoop(Asset("/Game/P1"));
    }

    on Tick() {
        if (Act == 1) {
            Hum?.Pause();
        }

        if (Act == 2) {
            Hum?.Resume();
        }

        if (Act == 3) {
            Hum = null;
        }

        Act = 0;
        if (Hum?.IsPaused() ?? false) {
            Paused = 1;
        } else {
            Paused = 0;
        }

        if (Hum?.IsPlaying() ?? false) {
            Playing = 1;
        } else {
            Playing = 0;
        }
    }
}
)";

constexpr TypeId LooperType{0, 0xe01};
constexpr Guid LooperDropId{0, 0xe11};
constexpr Guid LooperPlayingId{0, 0xe13};
constexpr TypeId OnceType{0, 0xe02};
constexpr Guid OnceHaltId{0, 0xe21};
constexpr Guid OncePlayingId{0, 0xe22};
constexpr TypeId ScopedType{0, 0xe03};
constexpr Guid ScopedStepId{0, 0xe31};
constexpr TypeId BrokenType{0, 0xe04};
constexpr Guid BrokenNullsId{0, 0xe41};
constexpr TypeId PauserType{0, 0xe05};
constexpr Guid PauserActId{0, 0xe51};
constexpr Guid PauserPausedId{0, 0xe52};
constexpr Guid PauserPlayingId{0, 0xe53};
// Pauser.Act의 값이다.
constexpr int64 ActPause = 1;
constexpr int64 ActResume = 2;
constexpr int64 ActDrop = 3;
// 멈춤·이음 명령이 제어 쪽에 닿기를 기다리는 엔진 frame 수다.
constexpr uint32 PauseSettleFrames = 4;

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Looper", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Looper.Drop", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Looper.Playing", "id": "00000000000000000000000000000e13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Looper.Hum", "id": "00000000000000000000000000000e14", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Once", "id": "00000000000000000000000000000e02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Once.Halt", "id": "00000000000000000000000000000e21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Once.Playing", "id": "00000000000000000000000000000e22", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Once.Hum", "id": "00000000000000000000000000000e23", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Scoped", "id": "00000000000000000000000000000e03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Scoped.Step", "id": "00000000000000000000000000000e31", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Broken", "id": "00000000000000000000000000000e04", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Broken.Nulls", "id": "00000000000000000000000000000e41", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Broken.Gone", "id": "00000000000000000000000000000e42", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Broken.Mute", "id": "00000000000000000000000000000e43", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Pauser", "id": "00000000000000000000000000000e05", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pauser.Act", "id": "00000000000000000000000000000e51", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pauser.Paused", "id": "00000000000000000000000000000e52", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pauser.Playing", "id": "00000000000000000000000000000e53", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pauser.Hum", "id": "00000000000000000000000000000e54", "aliases": [], "retired": false }
] })json";

struct Scene : ScriptAudioScene {
    Scene(AssetEnv& sceneEnv, bool output) noexcept
        : ScriptAudioScene(sceneEnv, output, {SchemaText, Program, Manifest}) {
    }
};

} // namespace

// 필드 보관(f-D5): Enable에서 얻으면 반복 재생이 voice 하나로 돌고 IsPlaying이 참이다. null을
// 넣으면 fade-stop해 voice가 없어지고, 다시 켜면 다시 얻고, 끄면 멈춘다. 소유 Actor 파괴도 멈춘다.
TEST(ScriptAudio_LoopFieldHold) {
    Logs logs;
    AssetEnv env;
    Scene scene(env, true);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.AddModule());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.world->BeginPlay());
    REQUIRE(scene.Preload());
    auto actor = scene.world->SpawnActor<Actor>();
    REQUIRE(actor);
    const ObjectHandle looper = scene.Add(actor.Value(), LooperType);
    REQUIRE(!looper.IsNull());
    REQUIRE(scene.Tick(4));
    CHECK(scene.audioBridge->LoopCount() == 1);
    CHECK(scene.Voices() == 1);
    REQUIRE(scene.Tick());
    CHECK(scene.IntOf(looper, LooperPlayingId) == 1);

    REQUIRE(scene.WriteInt(looper, LooperDropId, 1));
    REQUIRE(scene.Tick());
    CHECK(scene.IntOf(looper, LooperDropId) == 0);
    CHECK(scene.IntOf(looper, LooperPlayingId) == 0);
    CHECK(scene.audioBridge->LoopCount() == 0);
    REQUIRE(scene.audio.RunUntilIdle());
    CHECK(scene.Voices() == 0);

    REQUIRE(scene.Enable(looper, false));
    REQUIRE(scene.Enable(looper, true));
    REQUIRE(scene.Tick(4));
    CHECK(scene.audioBridge->LoopCount() == 1);
    CHECK(scene.Voices() == 1);
    REQUIRE(scene.Enable(looper, false));
    REQUIRE(scene.Tick());
    CHECK(scene.audioBridge->LoopCount() == 0);
    REQUIRE(scene.audio.RunUntilIdle());
    CHECK(scene.Voices() == 0);

    REQUIRE(scene.Enable(looper, true));
    REQUIRE(scene.Tick(4));
    CHECK(scene.Voices() == 1);
    REQUIRE(scene.world->DestroyActor(actor.Value()));
    REQUIRE(scene.Tick());
    CHECK(scene.audioBridge->LoopCount() == 0);
    REQUIRE(scene.audio.RunUntilIdle());
    CHECK(scene.Voices() == 0);
    CHECK(scene.audioBridge->PlayFailures() == 0);
    CHECK(scene.session.Runtime()->Session().Faults().Size() == 0);
    CHECK(logs.Warnings() == 0);
}

// 지역 보관(SL 7.1절 규칙 2): GameStarted handler의 지역 값은 두 번 기다리는 동안 재생하고 블록이
// 끝나면 멈춘다.
TEST(ScriptAudio_LoopScoped) {
    Logs logs;
    AssetEnv env;
    Scene scene(env, true);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.AddModule());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.Preload());
    auto actor = scene.world->SpawnActor<Actor>();
    REQUIRE(actor);
    const ObjectHandle scoped = scene.Add(actor.Value(), ScopedType);
    REQUIRE(!scoped.IsNull());
    REQUIRE(scene.world->BeginPlay());
    REQUIRE(scene.Tick(4));
    CHECK(scene.IntOf(scoped, ScopedStepId) == 1);
    CHECK(scene.audioBridge->LoopCount() == 1);
    CHECK(scene.Voices() == 1);
    REQUIRE(scene.Tick());
    CHECK(scene.IntOf(scoped, ScopedStepId) == 2);
    CHECK(scene.audioBridge->LoopCount() == 1);
    REQUIRE(scene.Tick());
    CHECK(scene.IntOf(scoped, ScopedStepId) == 3);
    CHECK(scene.audioBridge->LoopCount() == 0);
    REQUIRE(scene.audio.RunUntilIdle());
    CHECK(scene.Voices() == 0);
    CHECK(scene.session.Runtime()->Session().Faults().Size() == 0);
    CHECK(logs.Warnings() == 0);
}

// 일회성·Stop·자연 종료(f-D2·D5): Once 둘이 Play2D·PlayAt·loop로 voice 셋씩을 낸다. 한쪽의 Stop은
// 그 loop만 멈추고(IsPlaying 거짓, 값은 계속 쥔다), 한 번 사운드는 끝까지 재생된 뒤 모두 거짓이다.
// 끝난 값의 해제(Actor 파괴)는 조용하다.
TEST(ScriptAudio_OneShotsAndStop) {
    Logs logs;
    AssetEnv env;
    Scene scene(env, true);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.AddModule());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.world->BeginPlay());
    REQUIRE(scene.Preload());
    auto first = scene.world->SpawnActor<Actor>();
    auto second = scene.world->SpawnActor<Actor>();
    REQUIRE(first);
    REQUIRE(second);
    const ObjectHandle halted = scene.Add(first.Value(), OnceType);
    const ObjectHandle natural = scene.Add(second.Value(), OnceType);
    REQUIRE(!halted.IsNull());
    REQUIRE(!natural.IsNull());
    REQUIRE(scene.Tick(2));
    CHECK(scene.Voices() == 6);
    CHECK(scene.audioBridge->LoopCount() == 2);
    REQUIRE(scene.Tick());
    CHECK(scene.IntOf(halted, OncePlayingId) == 1);
    CHECK(scene.IntOf(natural, OncePlayingId) == 1);

    REQUIRE(scene.WriteInt(halted, OnceHaltId, 1));
    REQUIRE(scene.Tick(4));
    REQUIRE(scene.Tick());
    CHECK(scene.IntOf(halted, OnceHaltId) == 0);
    CHECK(scene.IntOf(halted, OncePlayingId) == 0);
    CHECK(scene.IntOf(natural, OncePlayingId) == 1);
    CHECK(scene.Voices() == 5);
    CHECK(scene.audioBridge->LoopCount() == 2);

    REQUIRE(scene.audio.RunUntilIdle());
    // 끝 결과(Ended)는 다음 엔진 프레임 앞에 전달되므로 World 프레임 둘 뒤에 본다.
    REQUIRE(scene.Tick());
    REQUIRE(scene.Tick());
    CHECK(scene.Voices() == 0);
    CHECK(scene.IntOf(natural, OncePlayingId) == 0);
    REQUIRE(scene.world->DestroyActor(first.Value()));
    REQUIRE(scene.world->DestroyActor(second.Value()));
    REQUIRE(scene.Tick());
    CHECK(scene.audioBridge->LoopCount() == 0);
    CHECK(scene.audioBridge->PlayFailures() == 0);
    CHECK(scene.session.Runtime()->Session().Faults().Size() == 0);
    CHECK(logs.Warnings() == 0);
}

// 실패(f-D4): 상주 아닌 사운드(에셋 bridge의 해석 Error와 Warning)·PCM 없는 사운드(NotReady)는
// loop가 null이고 일회성도 Warning이다. 부른 쪽은 계속한다(fault 없음).
TEST(ScriptAudio_Failures) {
    Logs logs;
    AssetEnv env;
    Scene scene(env, true);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.AddModule());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.world->BeginPlay());
    REQUIRE(scene.Preload());
    auto actor = scene.world->SpawnActor<Actor>();
    REQUIRE(actor);
    const ObjectHandle broken = scene.Add(actor.Value(), BrokenType);
    REQUIRE(!broken.IsNull());
    REQUIRE(scene.Tick(2));
    CHECK(scene.IntOf(broken, BrokenNullsId) == 2);
    CHECK(scene.audioBridge->PlayFailures() == 3);
    CHECK(scene.audioBridge->LoopCount() == 0);
    CHECK(scene.Voices() == 0);
    CHECK(logs.Contains("the sound asset is not resident"));
    CHECK(logs.Contains("the sound has no playable data (NotReady)"));
    CHECK(scene.session.Runtime()->Session().Faults().Size() == 0);
    CHECK(logs.Warnings() == 4);
}

// 엔진 오디오가 없는 실행(서버·`--no-sound` — f-D4)은 실패가 아니다: loop는 null이 아닌 값을 쥐고
// IsPlaying이 거짓이며 Warning이 없다.
TEST(ScriptAudio_NoAudioOutput) {
    Logs logs;
    AssetEnv env;
    Scene scene(env, false);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.AddModule());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.world->BeginPlay());
    REQUIRE(scene.Preload());
    auto actor = scene.world->SpawnActor<Actor>();
    REQUIRE(actor);
    const ObjectHandle looper = scene.Add(actor.Value(), LooperType);
    const ObjectHandle once = scene.Add(actor.Value(), OnceType);
    const ObjectHandle pauser = scene.Add(actor.Value(), PauserType);
    REQUIRE(!looper.IsNull());
    REQUIRE(!once.IsNull());
    REQUIRE(!pauser.IsNull());
    REQUIRE(scene.Tick(2));
    REQUIRE(scene.Tick());
    CHECK(scene.audioBridge->LoopCount() == 3);
    CHECK(scene.IntOf(looper, LooperPlayingId) == 0);
    CHECK(scene.IntOf(once, OncePlayingId) == 0);
    CHECK(scene.Voices() == 0);
    // 엔진 오디오가 없으면 Pause는 할 일이 없고 IsPaused는 거짓이다(30.5절 f3-D1).
    REQUIRE(scene.WriteInt(pauser, PauserActId, ActPause));
    REQUIRE(scene.Tick());
    CHECK(scene.IntOf(pauser, PauserPausedId) == 0);
    CHECK(scene.IntOf(pauser, PauserPlayingId) == 0);
    REQUIRE(scene.WriteInt(looper, LooperDropId, 1));
    REQUIRE(scene.Tick());
    CHECK(scene.audioBridge->LoopCount() == 2);
    CHECK(scene.audioBridge->PlayFailures() == 0);
    CHECK(logs.Warnings() == 0);
}

// 쿠킹한 clip은 호스트가 데이터를 올리지 않아도 첫 재생이 준비해 소리가
// 난다(Docs/Design/AudioSystem 3.60.4절).
TEST(ScriptAudio_CookedClipPlays) {
    Logs logs;
    AssetEnv env;
    Scene scene(env, true);
    scene.cookedLoop = true;
    REQUIRE(scene.Prepare());
    REQUIRE(scene.AddModule());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.world->BeginPlay());
    REQUIRE(scene.Preload());
    CHECK(!scene.HasPcm(Looping));
    auto actor = scene.world->SpawnActor<Actor>();
    REQUIRE(actor);
    const ObjectHandle looper = scene.Add(actor.Value(), LooperType);
    REQUIRE(!looper.IsNull());
    REQUIRE(scene.Tick(4));
    CHECK(scene.HasPcm(Looping));
    CHECK(scene.audioBridge->LoopCount() == 1);
    CHECK(scene.Voices() == 1);
    REQUIRE(scene.Tick());
    CHECK(scene.IntOf(looper, LooperPlayingId) == 1);
    CHECK(scene.audioBridge->PlayFailures() == 0);
    CHECK(scene.session.Runtime()->Session().Faults().Size() == 0);
    CHECK(logs.Warnings() == 0);
}

// 엔진 오디오 Subsystem 자체가 없는 실행이다: 데이터를 올리지 않고, 데이터 없는 사운드도 실패로
// 세지 않으며 Warning이 없다.
TEST(ScriptAudio_NoEngineAudioSubsystem) {
    Logs logs;
    AssetEnv env;
    Scene scene(env, false);
    scene.cookedLoop = true;
    scene.engineAudio = false;
    REQUIRE(scene.Prepare());
    REQUIRE(scene.AddModule());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.world->BeginPlay());
    REQUIRE(scene.Preload());
    auto actor = scene.world->SpawnActor<Actor>();
    REQUIRE(actor);
    const ObjectHandle looper = scene.Add(actor.Value(), LooperType);
    REQUIRE(!looper.IsNull());
    REQUIRE(scene.Tick(2));
    REQUIRE(scene.Tick());
    CHECK(!scene.HasPcm(Looping));
    CHECK(scene.audioBridge->LoopCount() == 1);
    CHECK(scene.IntOf(looper, LooperPlayingId) == 0);
    CHECK(scene.audioBridge->PlayFailures() == 0);
    CHECK(scene.session.Runtime()->Session().Faults().Size() == 0);
    CHECK(logs.Warnings() == 0);
}

// 재생별 일시정지(30.5절 f3-D1·f3-D3): Pause하면 IsPaused·IsPlaying이 참이고 엔진에서 수동 정지
// 재생이 하나·voice가 남는다(다시 Pause해도 같다). Resume하면 IsPaused가 거짓이고 수동 정지가
// 풀린다. 멈춘 채 null을 넣으면 칸이 비고 voice가 없어진다.
TEST(ScriptAudio_LoopPause) {
    Logs logs;
    AssetEnv env;
    Scene scene(env, true);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.AddModule());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.world->BeginPlay());
    REQUIRE(scene.Preload());
    auto actor = scene.world->SpawnActor<Actor>();
    REQUIRE(actor);
    const ObjectHandle pauser = scene.Add(actor.Value(), PauserType);
    REQUIRE(!pauser.IsNull());
    REQUIRE(scene.Tick(4));
    CHECK(scene.audioBridge->LoopCount() == 1);
    CHECK(scene.Voices() == 1);
    REQUIRE(scene.Tick());
    CHECK(scene.IntOf(pauser, PauserPausedId) == 0);
    CHECK(scene.IntOf(pauser, PauserPlayingId) == 1);

    REQUIRE(scene.WriteInt(pauser, PauserActId, ActPause));
    REQUIRE(scene.Tick());
    CHECK(scene.IntOf(pauser, PauserPausedId) == 1);
    CHECK(scene.IntOf(pauser, PauserPlayingId) == 1);
    REQUIRE(scene.audio.Frames(PauseSettleFrames));
    CHECK(scene.audio.audio->ControlStats().manualPausedPlaybacks == 1);
    CHECK(scene.Voices() == 1);
    REQUIRE(scene.WriteInt(pauser, PauserActId, ActPause));
    REQUIRE(scene.Tick());
    CHECK(scene.IntOf(pauser, PauserPausedId) == 1);
    CHECK(scene.IntOf(pauser, PauserPlayingId) == 1);

    REQUIRE(scene.WriteInt(pauser, PauserActId, ActResume));
    REQUIRE(scene.Tick());
    CHECK(scene.IntOf(pauser, PauserPausedId) == 0);
    CHECK(scene.IntOf(pauser, PauserPlayingId) == 1);
    REQUIRE(scene.audio.Frames(PauseSettleFrames));
    CHECK(scene.audio.audio->ControlStats().manualPausedPlaybacks == 0);
    CHECK(scene.Voices() == 1);

    REQUIRE(scene.WriteInt(pauser, PauserActId, ActPause));
    REQUIRE(scene.Tick());
    CHECK(scene.IntOf(pauser, PauserPausedId) == 1);
    REQUIRE(scene.WriteInt(pauser, PauserActId, ActDrop));
    REQUIRE(scene.Tick());
    CHECK(scene.IntOf(pauser, PauserPausedId) == 0);
    CHECK(scene.IntOf(pauser, PauserPlayingId) == 0);
    CHECK(scene.audioBridge->LoopCount() == 0);
    REQUIRE(scene.audio.RunUntilIdle());
    CHECK(scene.Voices() == 0);
    CHECK(scene.audioBridge->PlayFailures() == 0);
    CHECK(scene.session.Runtime()->Session().Faults().Size() == 0);
    CHECK(logs.Warnings() == 0);
}

// World 종료(f-D5): 쥔 loop는 World가 끝날 때 놓이고(그 World 재생도 끝난다) 해제가 조용하다.
TEST(ScriptAudio_WorldEndReleasesLoops) {
    Logs logs;
    AssetEnv env;
    Scene scene(env, true);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.AddModule());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.world->BeginPlay());
    REQUIRE(scene.Preload());
    auto actor = scene.world->SpawnActor<Actor>();
    REQUIRE(actor);
    REQUIRE(!scene.Add(actor.Value(), LooperType).IsNull());
    REQUIRE(scene.Tick(4));
    CHECK(scene.Voices() == 1);
    REQUIRE(scene.world->Shutdown());
    CHECK(scene.session.EndWorld(*scene.world).IsOk());
    scene.world.Reset();
    CHECK(scene.audioBridge->LoopCount() == 0);
    REQUIRE(scene.audio.RunUntilIdle());
    CHECK(scene.Voices() == 0);
    CHECK(logs.Warnings() == 0);
}

// 에셋 bridge가 같은 session에 없으면 오디오 bridge install이 사유와 함께 거부되어 World가 script
// session을 묶지 못한다(f-D6).
TEST(ScriptAudio_NeedsAssetBridge) {
    Logs logs;
    AssetEnv env;
    Scene scene(env, true);
    REQUIRE(scene.Prepare(false));
    REQUIRE(scene.AddModule());
    REQUIRE(scene.MakeWorld(false));
    CHECK(!scene.world->Initialize());
    CHECK(logs.Contains("needs the script asset bridge installed first"));
    scene.world.Reset();
}

} // namespace script_audio_tests_file
