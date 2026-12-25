#pragma once

#include "../../AssetRuntime/Tests/ManagerTestSupport.h"
#include "../../EngineAudio/Tests/AudioEngineTestSupport.h"
#include "../../EngineAudio/Tests/ComponentAssetWorldTestSupport.h"
#include "../../EngineAudio/Tests/CookedClipTestSupport.h"

#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <AudioAssets/SoundSource.generated.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAudio/AudioFadeCurve.generated.h>
#include <EngineAudio/AudioFadeCurve.h>
#include <EngineAudio/AudioPlayState.generated.h>
#include <EngineAudio/AudioPlayState.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <EngineAudio/EngineAudioTypes.h>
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

// Sparks 오디오 시험의 장면이다(Docs/Design/ScriptRuntime/26-EI5f.ko.md 30.1절,
// Docs/Design/AudioSystem 3.63.15절): 쿠킹한 SoundClip 넷(`/Game/P1` 반복, `/Game/P2` 한 번,
// `/Game/P3` 상주 아님, `/Game/P4` PCM 없음)을 올린 AssetManager, 결정적 엔진 오디오, 스크립트
// session, 게임 World를 묶는다.
namespace rocks::test::script_audio {

using namespace rocks::asset_test;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;

inline constexpr double FrameSeconds = 1.0 / 60.0;
// 장면 패키지 id다(경로 /Game/P<id>).
inline constexpr uint64 Looping = 1;
inline constexpr uint64 Short = 2;
inline constexpr uint64 Absent = 3;
inline constexpr uint64 Silent = 4;
// 반복 사운드의 frame 수다(장치 콜백 몇 번 분량 — 반복이라 길이는 상관없다).
inline constexpr uint32 LoopingFrames = 4800;
// 한 번 사운드의 frame 수다(엔진 프레임 32번 — RunUntilIdle 상한 안에 끝나고, 몇 프레임 동안은
// 재생 중이다).
inline constexpr uint32 ShortFrames = engine_audio_test::PumpFrames * 32;
inline constexpr float ClipLevel = 0.25f;

inline constexpr StringView PackageText = R"({ name: "Game", sparks: 1, profile: "full" })";

// World 바깥 Subsystem 조회다: script session과 엔진 오디오 Subsystem.
struct Outer {
    ScriptSession* session = nullptr;
    AudioEngineSubsystem* audio = nullptr;
};

inline void* FindOuter(const void* context, SubsystemKey key) noexcept {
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
struct ScriptAudioScene {
    // 컴파일할 스크립트와 그 binding schema다(schema 글자의 `@{...}`는 등록 ID로 바뀐다).
    struct Source {
        StringView schema;
        StringView program;
        StringView manifest;
    };

    ScriptAudioScene(AssetEnv& sceneEnv, bool output, const Source& sceneSource) noexcept
        : script(sceneSource), audio(engine_audio_test::DeterministicOptions(output)),
          env(sceneEnv), rig(sceneEnv), looping(sceneEnv.allocator), shorter(sceneEnv.allocator),
          absent(sceneEnv.allocator), silent(sceneEnv.allocator), schema(sceneEnv.allocator),
          compiled(sceneEnv.allocator), session(sceneEnv.allocator), reason(sceneEnv.allocator) {
    }

    ~ScriptAudioScene() {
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
            !RegisterEngineAudioTypes(env.modules)) {
            return FailWith("register", "types");
        }

        Array<uint8> platform(env.allocator);
        if (cookedLoop) {
            platform =
                engine_audio_test::ConstantPlatformData(env.allocator, ClipLevel, LoopingFrames);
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
                                     {"ScriptAudioSystem", TypeIdOf<ScriptAudioSystem>()},
                                     {"AudioPlayState", GeneratedType<AudioPlayState>::Id()},
                                     {"AudioFadeCurve", GeneratedType<AudioFadeCurve>::Id()}};
        if (!ExpandSchema(env.types, named, script.schema, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), script.program, "Main.spark", script.manifest,
                                PackageText);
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
        desc.timeStep = {FrameSeconds, 0.25, 8};
        // World는 이 배열을 Initialize 때까지 가리킨다.
        static const WorldSubsystemType subsystems[] = {
            ScriptWorldSubsystem::Type(), AudioWorldSubsystem::Type(),
            engine_audio_test::ComponentAssetSubsystemType()};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, componentAssets ? 3 : 2);
        desc.outerSubsystems = {&FindOuter, &outer};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made) {
            return FailWith("world", ErrorCodeName(made.Error()));
        }

        world = Move(made.Value());
        if (initialize && !world->Initialize()) {
            return FailWith("world", "Initialize");
        }

        if (!initialize || !componentAssets) {
            return true;
        }

        return engine_audio_test::BindComponentAssets(*world, *rig.manager)
                   ? true
                   : FailWith("world", "component assets");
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
            engine_audio_test::MakeConstantPcm(audio.allocator, ClipLevel, frames);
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
        return world->Tick(FrameSeconds) && rig.Settle() && audio.Frames(count)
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

    // 객체 참조 필드를 쓴다.
    bool WriteRef(ObjectHandle object, Guid id, ObjectHandle target) noexcept {
        FieldValue value(env.allocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = target;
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
    // MakeWorld 전에 정한다: AudioComponent가 에셋 참조를 로드하는 Subsystem을 더한다(초기화까지 할
    // 때만).
    bool componentAssets = false;
    // MakeWorld 전에 정한다: 거짓이면 World 바깥에 엔진 오디오 Subsystem이 없다.
    bool engineAudio = true;
    Source script;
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
    StringBuilder<16384> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    StringBuilder<256> reason;
    Outer outer;
    UniquePtr<World> world;
};

} // namespace rocks::test::script_audio
