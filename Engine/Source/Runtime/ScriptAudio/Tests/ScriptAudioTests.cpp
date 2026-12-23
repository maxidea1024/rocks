#include "../../AssetRuntime/Tests/ManagerTestSupport.h"
#include "../../EngineAudio/Tests/AudioEngineTestSupport.h"
#include "../../EngineAudio/Tests/CookedClipTestSupport.h"

#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <AudioAssets/SoundSource.generated.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <Object/PropertyPath.h>
#include <ScriptAssets/ScriptAssetBridge.h>
#include <ScriptAudio/ScriptAudioBridge.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptAudioSystem.generated.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldContext.generated.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/World.h>

// Sparks 오디오 시험이다(Docs/Design/ScriptRuntime/26-EI5f.ko.md 30.1절 f-D9 — EI5f2): 쿠킹한
// SoundClip 패키지(`/Game/P1` 반복, `/Game/P2` 한 번, `/Game/P3` 상주 아님, `/Game/P4` PCM 없음)를
// AssetManager에 올리고 시험이 PCM을 넣는다(호스트의 LoadCookedClip 자리). 결정적 엔진 오디오
// (Inline 제어·Manual render·Null 장치)를 바깥 Subsystem으로 둔 게임 World에서 스크립트 component가
// `World.Audio.Play2D`·`PlayAt`·`StartLoop`을 부른다. loop 값이 끝나면(null 대입·블록 끝·비활성·
// 파괴·World 종료) fade-stop하고, `IsPlaying`·`Stop`·`Pause`·`Resume`·`IsPaused`(30.5절 EI5f3)는 그
// 재생을 본다. 실패는 null·Warning이고 엔진 오디오가 없으면 실패가 아니다.
using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_audio_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;
// 장면 패키지 id다(경로 /Game/P<id>).
constexpr uint64 Looping = 1;
constexpr uint64 Short = 2;
constexpr uint64 Absent = 3;
constexpr uint64 Silent = 4;
// 반복 사운드의 frame 수다(장치 콜백 몇 번 분량 — 반복이라 길이는 상관없다).
constexpr uint32 LoopingFrames = 4800;
// 한 번 사운드의 frame 수다(엔진 프레임 32번 — RunUntilIdle 상한 안에 끝나고, 몇 프레임 동안은
// 재생 중이다).
constexpr uint32 ShortFrames = engine_audio_test::PumpFrames * 32;
constexpr float Level = 0.25f;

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

constexpr StringView Package = R"({ name: "Game", sparks: 1, profile: "full" })";

const WorldSubsystemType Subsystems[] = {ScriptWorldSubsystem::Type(), AudioWorldSubsystem::Type()};

// World 바깥 Subsystem 조회다: script session과 엔진 오디오 Subsystem.
struct Outer {
    ScriptSession* session = nullptr;
    AudioEngineSubsystem* audio = nullptr;
};

void* FindOuter(const void* context, SubsystemKey key) noexcept {
    const Outer& outer = *static_cast<const Outer*>(context);
    if (key == SubsystemKeyOf<ScriptSession>()) {
        return outer.session;
    }

    if (key == SubsystemKeyOf<AudioEngineSubsystem>() && outer.audio != nullptr) {
        return static_cast<EngineSubsystem*>(outer.audio);
    }

    return nullptr;
}

// 엔진 오디오·쿠킹 SoundClip 넷·AssetManager·bridge 둘·session과 게임 World 한 벌이다. 소멸은
// Shutdown → EndWorld → World 소멸 → session 닫기 → bridge → AssetManager → 엔진 오디오 순이다.
struct Scene {
    Scene(AssetEnv& sceneEnv, bool output) noexcept
        : audio(engine_audio_test::DeterministicOptions(output)), env(sceneEnv), rig(sceneEnv),
          looping(sceneEnv.allocator), shorter(sceneEnv.allocator), absent(sceneEnv.allocator),
          silent(sceneEnv.allocator), schema(sceneEnv.allocator), compiled(sceneEnv.allocator),
          session(sceneEnv.allocator), reason(sceneEnv.allocator) {
    }

    ~Scene() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world).IsOk());
            }

            world.Reset();
        }

        CHECK(session.Close().IsOk());
        audioBridge.Reset();
        assetBridge.Reset();
    }

    // source Registry에 SoundClip의 쿠킹 패키지를 만들어 byte로 쓴다. platform이 비면 빈 clip이고,
    // 아니면 그것을 쿠킹 데이터로 가진 반복 clip(LoopingFrames)이다.
    bool WriteClip(uint64 id, Array<uint8>& out, Span<const uint8> platform = {}) noexcept {
        ObjectRegistry& source = *env.source;
        auto made = NewPackage(source, source.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!made) {
            return false;
        }

        const ObjectHandle asset =
            Make<SoundClip>(source, TypeIdOf<SoundClip>(), made.Value().Handle(), "");
        if (asset.IsNull()) {
            return false;
        }

        TestBulkSource bulk;
        PackageWriteOptions options = CookedOptions();
        if (!platform.IsEmpty()) {
            SoundClip* clip = Pointer<SoundClip>(source, asset);
            if (clip == nullptr) {
                return false;
            }

            clip->looping = true;
            clip->platformData = bulk.Add(1, platform);
            clip->channelCount = 1;
            clip->sampleRate = engine_audio_test::TestRate;
            clip->frameCount = LoopingFrames;
            options.bulkSource = &bulk;
        }

        Array<uint8> bytes = Write(env.allocator, source, made.Value().Handle(), options);
        return !bytes.IsEmpty() && out.TryAppend(bytes.View());
    }

    // clip 넷을 쿠킹해 AssetManager를 띄우고 컴파일한 모듈을 session에 더한다. withAssets가
    // 거짓이면 에셋 bridge를 session에 더하지 않는다.
    bool Prepare(bool withAssets = true) noexcept {
        if (!audio.initialized) {
            return FailWith("audio", "engine");
        }

        if (!env.Ready() || !RegisterScriptWorldTypes(env.modules) ||
            !RegisterAudioAssetsTypes(env.modules)) {
            return FailWith("register", "types");
        }

        Array<uint8> platform(env.allocator);
        if (cookedLoop) {
            platform = engine_audio_test::ConstantPlatformData(env.allocator, Level, LoopingFrames);
            if (platform.IsEmpty()) {
                return FailWith("clip", "platform data");
            }
        }

        if (!WriteClip(Looping, looping, platform.View()) || !WriteClip(Short, shorter) ||
            !WriteClip(Absent, absent) || !WriteClip(Silent, silent)) {
            return FailWith("clip", "cooked packages");
        }

        rig.scene.Add(Looping).cookedPackage = looping.View();
        rig.scene.Add(Short).cookedPackage = shorter.View();
        rig.scene.Add(Absent).cookedPackage = absent.View();
        rig.scene.Add(Silent).cookedPackage = silent.View();
        if (!rig.Cook() || !rig.Start()) {
            return FailWith("rig", "AssetManager");
        }

        auto assets = UniquePtr<ScriptAssetBridge>::TryMake(env.allocator, rig.manager.Get());
        if (!assets) {
            return FailWith("bridge", "allocation");
        }

        assetBridge = Move(assets.Value());
        auto sound = UniquePtr<ScriptAudioBridge>::TryMake(env.allocator, *assetBridge);
        if (!sound) {
            return FailWith("bridge", "allocation");
        }

        audioBridge = Move(sound.Value());
        const NamedTypeId named[] = {{"SoundSource", TypeIdOf<SoundSource>()},
                                     {"ScriptAudioSystem", TypeIdOf<ScriptAudioSystem>()}};
        if (!ExpandSchema(env.types, Span<const NamedTypeId>(named, 2), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest, Package);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        if ((withAssets && !session.AddExtension(assetBridge->Extension())) ||
            !session.AddExtension(audioBridge->Extension())) {
            return FailWith("extension", "bridges");
        }

        return true;
    }

    bool AddModule() noexcept {
        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    // 게임 World를 만든다(BeginPlay는 하지 않는다). initialize가 참이면 초기화도 한다.
    bool MakeWorld(bool initialize = true) noexcept {
        outer.session = &session;
        outer.audio = engineAudio ? audio.audio : nullptr;
        WorldDesc desc;
        desc.name = "ScriptAudio";
        desc.kind = WorldKind::Game;
        desc.context = {0x53415544ull, 1};
        desc.objects.names = &env.names;
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = Subsystems;
        desc.outerSubsystems = {&FindOuter, &outer};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made) {
            return FailWith("world", ErrorCodeName(made.Error()));
        }

        world = Move(made.Value());
        return !initialize || world->Initialize() ? true : FailWith("world", "Initialize");
    }

    // clip 셋을 상주시키고 P1·P2에 PCM을 넣는다(P4는 PCM 없이 둔다 — 하드 리터럴은 상주 에셋만
    // 해석한다, 25장 29.32절 c4-D4).
    bool Preload() noexcept {
        tickets[0] = rig.Request(Looping);
        tickets[1] = rig.Request(Short);
        tickets[2] = rig.Request(Silent);
        if (!rig.Settle() || !rig.IsLoaded(Looping) || !rig.IsLoaded(Short) ||
            !rig.IsLoaded(Silent)) {
            return FailWith("rig", "preload");
        }

        return (cookedLoop || SetPcm(Looping, true, LoopingFrames)) &&
               SetPcm(Short, false, ShortFrames);
    }

    // 상주한 clip에 재생 데이터가 있는지다.
    bool HasPcm(uint64 id) noexcept {
        SoundClip* clip = Pointer<SoundClip>(rig.manager->Registry(), rig.AssetObject(id));
        return clip != nullptr && clip->Pcm();
    }

    bool SetPcm(uint64 id, bool loop, uint32 frames) noexcept {
        const SharedPtr<const SoundPcm> pcm =
            engine_audio_test::MakeConstantPcm(audio.allocator, Level, frames);
        ObjectRegistry& registry = rig.manager->Registry();
        auto borrow =
            registry.ResolveForWrite<SoundClip>(registry.OwnerAccess(), rig.AssetObject(id));
        auto pointer = borrow ? borrow.Value().Get() : Result<SoundClip*>::Failure(borrow.Error());
        if (!pcm || !pointer) {
            return FailWith("clip", "PCM");
        }

        pointer.Value()->looping = loop;
        return pointer.Value()->SetPcm(pcm) ? true : FailWith("clip", "SetPcm");
    }

    // World 한 프레임 뒤 엔진 오디오 count 프레임이다(스크립트 호출 → 제어 처리 → 장치 소비).
    bool Tick(uint32 count = 1) noexcept {
        return world->Tick(Frame) && rig.Settle() && audio.Frames(count)
                   ? true
                   : FailWith("frame", "Tick, Settle or audio");
    }

    ObjectHandle Add(ObjectHandle actor, TypeId type) noexcept {
        auto added = world->AddComponent(actor, type);
        return added ? added.Value() : ObjectHandle{};
    }

    bool WriteInt(ObjectHandle object, Guid id, int64 number) noexcept {
        FieldValue value(env.allocator);
        value.kind = ValueKind::Int64;
        value.signedInteger = number;
        const PathStep step{id};
        return PathWrite(world->Objects(), world->Access(), object,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value)
            .IsOk();
    }

    int64 IntOf(ObjectHandle object, Guid id) noexcept {
        FieldValue value(env.allocator);
        const PathStep step{id};
        return PathRead(world->Objects(), world->Access(), object,
                        PropertyPath{Span<const PathStep>(&step, 1)}, value)
                   ? value.signedInteger
                   : -1;
    }

    // component 활성을 바꾼다(Enable·Disable hook).
    bool Enable(ObjectHandle component, bool enabled) noexcept {
        auto changed = world->With<Component>(
            component, [enabled](Component& value) noexcept { return value.SetEnabled(enabled); });
        return changed ? true : FailWith("component", ErrorCodeName(changed.Error()));
    }

    // 엔진에서 소리를 내는 voice 수다(멈추는 중 포함).
    uint32 Voices() noexcept {
        const AudioControlStats stats = audio.audio->ControlStats();
        return stats.activeVoices + stats.stoppingVoices;
    }

    // Prepare 전에 정한다: P1을 쿠킹 데이터로 만들고 PCM을 넣지 않는다(첫 재생이 준비한다).
    bool cookedLoop = false;
    // MakeWorld 전에 정한다: 거짓이면 World 바깥에 엔진 오디오 Subsystem이 없다.
    bool engineAudio = true;
    engine_audio_test::AudioEngine audio;
    AssetEnv& env;
    ManagerRig rig;
    Array<uint8> looping;
    Array<uint8> shorter;
    Array<uint8> absent;
    Array<uint8> silent;
    LoadTicket tickets[3];
    UniquePtr<ScriptAssetBridge> assetBridge;
    UniquePtr<ScriptAudioBridge> audioBridge;
    StringBuilder<8192> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    StringBuilder<256> reason;
    Outer outer;
    UniquePtr<World> world;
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
