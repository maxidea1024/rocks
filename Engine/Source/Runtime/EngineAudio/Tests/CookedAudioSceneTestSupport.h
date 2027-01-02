#pragma once

#include "../../AssetRuntime/Tests/ManagerTestSupport.h"
#include "../../AssetRuntime/Tests/SavedEntriesPreparer.h"
#include "AudioEngineTestSupport.h"
#include "CookedClipTestSupport.h"

#include <AssetRuntime/AssetManager.h>
#include <Audio/Panner.h>
#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/AudioObjectKey.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <World/Level.generated.h>
#include <World/WorldCreationPermit.h>

// 쿠킹한 오디오 에셋을 실제 AssetManager와 ComponentAssetLoader로 읽는 World 시험 장면이다
// (Docs/Design/AudioSystem 3.63절). 장면마다 PrepareTypes → AddAsset·AddClip(id는 1부터 차례로) →
// StartWorld 순서로 준비한다. 로더 IO와 worker는 rig.Settle이 손으로 돌리므로 시간 대기가 없다.
namespace rocks::engine_audio_test {

// 재생 명령이 소리로 나오기까지 넉넉한 frame 수다.
inline constexpr uint32 CookedSceneStartFrames = 6;
inline constexpr float CookedSceneLevelTolerance = 1.0e-2f;

// 쿠킹한 오디오 에셋만이다(엔진 없음). Save에 넘길 다른 판은 이것으로 만든다: 호스트 옵션은
// 프로세스에 한 번만 등록되어 CookedAudioScene을 둘 띄울 수 없다.
struct CookedAudioAssets {
    explicit CookedAudioAssets(asset_test::AssetEnv& sceneEnv) noexcept
        : env(sceneEnv), preparer(sceneEnv.allocator), rig(sceneEnv), files(sceneEnv.allocator),
          packages(sceneEnv.allocator), assets(sceneEnv.allocator) {
    }

    bool PrepareTypes() noexcept {
        return env.Ready() && RegisterAudioAssetsTypes(env.modules).IsOk();
    }

    // 쓴 에셋을 쿠킹한다.
    bool Cook(uint64 lastAsset) noexcept {
        for (uint64 id = 1; id <= lastAsset; ++id) {
            rig.scene.Add(id).cookedPackage = files[id - 1].View();
        }

        packages.Clear();
        assets.Clear();
        return rig.Cook();
    }

    // fill로 값을 채운 T 에셋 하나를 쿠킹 패키지로 쓴다. 파일은 id 순서로 쌓인다.
    template <class T, class Fill>
    bool AddAsset(uint64 id, Fill&& fill, PackageBulkSource* bulk = nullptr) noexcept {
        ObjectRegistry& source = *env.source;
        auto made =
            NewPackage(source, source.OwnerAccess(), asset_test::FixedId(id), PackageKind::Cooked);
        if (!made || files.Size() != id - 1) {
            return false;
        }

        if (!packages.TryPushBack(Move(made.Value()))) {
            return false;
        }

        const ObjectHandle package = packages[packages.Size() - 1].Handle();
        const ObjectHandle asset = asset_test::Make<T>(source, TypeIdOf<T>(), package, "");
        if (!assets.TryPushBack(asset)) {
            return false;
        }

        // 컨테이너와 참조를 바꾸는 동안 owner의 Borrow를 쥐어야 한다.
        if (!asset_test::WithBorrow<T>(source, asset, [&](T& object) noexcept {
                fill(object);
                return true;
            })) {
            return false;
        }

        PackageWriteOptions options = asset_test::CookedOptions();
        options.bulkSource = bulk;
        Array<uint8> bytes = asset_test::Write(env.allocator, source, package, options);
        return !bytes.IsEmpty() && files.TryPushBack(Move(bytes)).IsOk();
    }

    bool AddClip(uint64 id, Span<const uint8> platform, uint32 frames) noexcept {
        return AddClip(id, platform, frames, [](SoundClip&) noexcept {});
    }

    template <class Setup>
    bool AddClip(uint64 id, Span<const uint8> platform, uint32 frames, Setup&& setup) noexcept {
        asset_test::TestBulkSource bulk;
        return !platform.IsEmpty() && AddAsset<SoundClip>(
                                          id,
                                          [&](SoundClip& clip) noexcept {
                                              clip.platformData = bulk.Add(1, platform);
                                              clip.channelCount = 1;
                                              clip.sampleRate = TestRate;
                                              clip.frameCount = frames;
                                              setup(clip);
                                          },
                                          &bulk);
    }

    asset_test::AssetEnv& env;
    // rig의 AssetManager가 빌린다.
    asset_test::SavedEntriesPreparer preparer;
    asset_test::ManagerRig rig;
    Array<Array<uint8>> files;
    // 쓰는 동안 살려 두는 원본 패키지와 그 안의 에셋이다(id − 1 차례). fill이 도는 동안에는 지금
    // 채우는 에셋이 마지막이므로, 다른 에셋을 참조하는 필드는 assets[id − 1]로 잇는다.
    Array<RootRef<Package>> packages;
    Array<ObjectHandle> assets;
};

struct CookedAudioScene : CookedAudioAssets {
    // output이 거짓이면 소리를 내지 않는 실행이다(서버).
    explicit CookedAudioScene(asset_test::AssetEnv& sceneEnv, bool output = true) noexcept
        : CookedAudioAssets(sceneEnv),
          audio(DeterministicOptions(output), nullptr, &sceneEnv.allocator),
          chunk(sceneEnv.allocator) {
    }

    bool PrepareTypes() noexcept {
        return audio.initialized && CookedAudioAssets::PrepareTypes() &&
               chunk.TryResize(static_cast<usize>(PumpFrames) * 2).IsOk();
    }

    // 에셋 id를 version의 내용으로 다시 저장한다(refreshable이어야 한다). 새 내용은 Settle 뒤에
    // 온다. version은 Cook을 부른 다른 장면이고 이 장면보다 오래 산다(byte를 빌린다).
    bool Save(CookedAudioAssets& version, uint64 id) noexcept {
        const AssetId asset = asset_test::FixedId(id);
        if (!refreshable || !rig.io.AddScene(version.rig.scene) ||
            !preparer.Save(version.rig.scene.EntryOf(id)) ||
            !rig.manager->RefreshAssets(Span<const AssetId>(&asset, 1)) || !rig.Pump()) {
            return false;
        }

        // 게임과 에디터에서는 렌더 장면이 프레임마다 부른다.
        Loader().RequestChangedAssets();
        return true;
    }

    // 쓴 에셋을 쿠킹하고 World를 만든다.
    bool StartWorld(const char* name, uint64 lastAsset) noexcept {
        if (!Cook(lastAsset)) {
            return false;
        }

        if (refreshable) {
            for (const CookedManifestEntry& entry : rig.scene.manifest.entries) {
                if (!preparer.Save(entry)) {
                    return false;
                }
            }

            rig.config.preparer = &preparer;
        }

        if (!rig.Start()) {
            return false;
        }

        subsystems[0] = ComponentAssetLoader::Type();
        subsystems[1] = AudioWorldSubsystem::Type();
        subsystems[2] = DebugTextSubsystem::Type();
        WorldCreateDesc desc;
        desc.name = name;
        desc.kind = kind;
        desc.beginPlay = kind != WorldKind::Editor;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 3);
        auto created = audio.engine.CreateWorld(desc);
        world = created ? created.Value() : nullptr;
        return world != nullptr && Loader().BindManager(*rig.manager).IsOk();
    }

    ComponentAssetLoader& Loader() noexcept {
        return *world->GetSubsystem<ComponentAssetLoader>();
    }

    // 다른 World에서 fill(World&, 레벨 handle)로 채운 레벨을 저장하고, 다시 읽어 이 World의 주
    // 레벨로 편입한다(맵을 여는 길). fill이 거짓이거나 실패하면 null handle이다.
    template <class Fill>
    ObjectHandle OpenMainLevel(Fill&& fill) noexcept {
        WorldCreateDesc desc;
        desc.name = "Author";
        // 편집 World의 레벨만 주 레벨에 필요한 WorldSettings를 가진다.
        desc.kind = WorldKind::Editor;
        desc.beginPlay = false;
        auto author = audio.engine.CreateWorld(desc);
        if (!author) {
            return ObjectHandle{};
        }

        World& source = *author.Value();
        auto made = source.CreateLevel("Map");
        if (!made || !fill(source, made.Value())) {
            return ObjectHandle{};
        }

        auto bytes =
            SaveObjectGraph(env.allocator, source.Objects(), source.Access(), made.Value());
        if (!bytes || !audio.engine.DestroyWorld(&source)) {
            return ObjectHandle{};
        }

        auto permit = world->BeginExternalCreation();
        if (!permit) {
            return ObjectHandle{};
        }

        ObjectGraphLoadOptions options;
        options.worldOnlyCreationKey = permit.Value().CreationKey();
        auto body = LoadObjectGraph(env.allocator, world->Objects(), world->Objects().Types(),
                                    world->Access(), bytes.Value().View(), options);
        if (!body) {
            return ObjectHandle{};
        }

        const ObjectHandle level = body.Value().Handle();
        LevelAdoptOptions adopt;
        adopt.main = true;
        return world->AdoptLevel(Move(body.Value()), Move(adopt)) ? level : ObjectHandle{};
    }

    // OpenMainLevel의 fill이 처음 놓은 Actor다(0번은 WorldSettings다, 없으면 null).
    ObjectHandle FirstActor(ObjectHandle level) noexcept {
        ObjectHandle actor;
        (void)world->With<rocks::Level>(level, [&](rocks::Level& value) noexcept {
            actor = value.Actors().Size() > 1 ? value.Actors()[1] : ObjectHandle{};
        });
        return actor;
    }

    template <class T>
    SoftObjectRef<T> Ref(uint64 id) noexcept {
        SoftObjectRef<T> asset(env.allocator);
        (void)asset.TryAssign(asset_test::FixedId(id), StringView());
        return asset;
    }

    // component의 slot이 id 에셋을 잡고 있으면 그 객체의 키다(아니면 0).
    uint64 HeldKey(ObjectHandle component, uint32 slot, uint64 id) noexcept {
        const AssetLease* lease = Loader().FindLease(component, slot);
        return lease != nullptr && lease->Asset() == asset_test::FixedId(id)
                   ? AudioObjectKey(lease->Object())
                   : 0;
    }

    // component에 function을 부른 결과다(없으면 거짓).
    template <class T, class Function>
    bool Ask(ObjectHandle component, Function&& function) noexcept {
        bool result = false;
        const bool found = world
                               ->With<T>(component,
                                         [&](T& value) noexcept {
                                             result = function(value);
                                             return Result<void>::Success();
                                         })
                               .IsOk();
        return found && result;
    }

    // frame을 돌린 뒤의 출력 크기(왼쪽, 원본 크기로 되돌린 값)다.
    float Level(uint32 frames = CookedSceneStartFrames) noexcept {
        if (!audio.Frames(frames)) {
            return -1.0f;
        }

        const float peak = engine_audio_test::CapturePeak(audio, chunk).left;
        audio.audio->Device()->NullOutput()->CaptureTo(Span<float>());
        return peak / audio::MonoUpmixLinearGain;
    }

    bool Hears(float level, uint32 frames = CookedSceneStartFrames) noexcept {
        return math::Abs(Level(frames) - level) < CookedSceneLevelTolerance;
    }

    // 밑 구조체의 AssetManager보다 먼저 없어진다: World가 lease를 놓은 뒤에 끝나야 한다.
    AudioEngine audio;
    Array<float> chunk;
    WorldSubsystemType subsystems[3];
    // StartWorld 전에 바꾼다.
    WorldKind kind = WorldKind::Game;
    // 참이면 Save로 에셋을 다시 저장할 수 있다(에디터의 AssetManager). StartWorld 전에 정한다.
    bool refreshable = false;
    World* world = nullptr;
};

} // namespace rocks::engine_audio_test
