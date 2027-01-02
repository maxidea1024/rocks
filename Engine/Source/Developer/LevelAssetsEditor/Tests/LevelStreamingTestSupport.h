#pragma once

#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/WorldLayerAsset.generated.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <Navigation/NavigationModule.h>
#include <StaticLighting/StaticLightingModule.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <string.h>

// 스트리밍 레벨 시험이 함께 쓰는 편집 World 장면이다(LevelStreamingDescriptorTests·
// LevelStreamingCookTests).
namespace rocks::level_streaming_test {

using namespace editor_set_test;
using world_fixture::SavePlacement;

inline constexpr uint64 MainId = 5480;
inline constexpr uint64 NightId = 5482;
inline constexpr uint64 RainId = 5483;
inline constexpr uint64 MissingLayerId = 5499;
inline constexpr Guid PlacedInstance{0x504c4344ull, 9};

// 메시지에 needle이 든 로그를 수준마다 센다.
class DescriptorLogCounter final : public RuntimeLogSink {
public:
    explicit DescriptorLogCounter(const char* text) noexcept : needle(text) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        const usize bytes = strlen(needle);
        const StringView text = event.message;
        for (usize start = 0; start + bytes <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle, bytes) == 0) {
                warnings += event.level == LogLevel::Warning ? 1 : 0;
                infos += event.level == LogLevel::Info ? 1 : 0;
                errors += event.level == LogLevel::Error ? 1 : 0;
                break;
            }
        }

        return Result<void>::Success();
    }

    const char* needle = nullptr;
    uint32 warnings = 0;
    uint32 infos = 0;
    uint32 errors = 0;
};

struct DescriptorLogs {
    explicit DescriptorLogs(const char* text) noexcept
        : counter(text), logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    void Pump() noexcept {
        (void)logs.Pump();
    }

    DescriptorLogCounter counter;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// SavePlacement의 인스턴스 Guid hook이다(memberOf 없이도 배치 행을 만든다).
inline Result<Guid> PlacementInstance(const InstancedStruct<>& element) noexcept {
    return Result<Guid>::Success(element.Get<SavePlacement>()->instance);
}

inline Result<void> PlacementDerive(const EntityRemapAssets*, const InstancedStruct<>&, Guid,
                                    Array<EntityRemap>&) noexcept {
    return Result<void>::Success();
}

inline Result<void> PlacementApply(Allocator&, const EntityRemapAssets*, InstancedStruct<>& element,
                                   Guid fresh, Span<const EntityRemap>) noexcept {
    element.Get<SavePlacement>()->instance = fresh;
    return Result<void>::Success();
}

// 구운 배치는 레벨 인스턴스 Guid를 target에 적는다(이 장면의 배치는 target을 달리 쓰지 않는다).
inline Result<void> PlacementEmbed(Allocator&, InstancedStruct<>& element,
                                   const EntityRemapEmbed& embed,
                                   Span<const EntityRemap>) noexcept {
    element.Get<SavePlacement>()->target.entity = embed.levelInstance;
    return Result<void>::Success();
}

inline Result<Guid> PlacementEmbeddedIn(const InstancedStruct<>& element) noexcept {
    return Result<Guid>::Success(element.Get<SavePlacement>()->target.entity);
}

inline constexpr EntityRemapPlacementHook PlacementRemap{&PlacementInstance, &PlacementDerive,
                                                         &PlacementApply,    nullptr,
                                                         &PlacementEmbed,    &PlacementEmbeddedIn};

inline Result<uint32> SpawnNone(World&, ObjectHandle, Span<const uint32>, void*) noexcept {
    return Result<uint32>::Success(0);
}

// With가 부른 함수의 성공 여부다(빌리지 못했으면 거짓).
inline bool Done(const Result<bool>& result) noexcept {
    return result && result.Value();
}

// 시험용 Actor·배치 타입(WorldTestFixtures)을 등록한다. 성공하면 참이다.
[[nodiscard]] bool RegisterFixtureTypes(ModuleRegistration& modules) noexcept;

struct DescriptorScene;

// scene의 Main 레벨을 버리고 빈 레벨을 levelTransform에 편입해 Main 패키지의 레벨로 삼는다.
// 성공하면 참이다.
[[nodiscard]] bool AdoptMovedMain(DescriptorScene& scene, const Transform& levelTransform) noexcept;

// 빈 레벨 Main과 층 에셋 Night·Rain이 있는 프로젝트, 이름 pool을 함께 쓰는 편집 World다.
struct DescriptorScene {
    explicit DescriptorScene(const char* name) noexcept
        : sources(env.allocator), root(name), project(env.allocator, root.Root()),
          hooks(env.allocator, env.types), set(env.allocator, SaveConfig(env, project, hooks)) {
        ready = env.Ready() && RegisterWorldTypes(env.modules).IsOk() &&
                RegisterLevelAssetsTypes(env.modules).IsOk() &&
                RegisterStaticLightingTypes(env.modules).IsOk() &&
                RegisterNavigationTypes(env.modules).IsOk() && RegisterFixtureTypes(env.modules) &&
                MakeSources(env, sources) && root.made && project.ready && project.files.Ready() &&
                project.files.AddFile("Base.rasset", sources.base.View()) && project.Rebuild();
        if (!ready) {
            return;
        }

        auto registered = RegisterLevelAssetHooks(hooks);
        auto remap =
            RegisterLevelPlacementRemap(hooks, GeneratedType<SavePlacement>::Id(), PlacementRemap);
        auto main = ParseLogicalPath(env.allocator, "/Game/Maps/Main");
        ready =
            registered.IsOk() && remap.IsOk() && main.IsOk() && set.Initialize().IsOk() &&
            lock.Acquire(project.layout, 0).IsOk() &&
            NewLevelAsset(env.allocator, set, env.types, main.Value(), FixedId(MainId)).IsOk() &&
            NewLayer(NightId, "/Game/Layers/Night", WorldLayerType::Runtime) &&
            NewLayer(RainId, "/Game/Layers/Rain", WorldLayerType::Runtime);
        if (!ready) {
            return;
        }

        levelRegistration = Move(registered.Value());
        remapRegistration = Move(remap.Value());
        ready = StartWorld(1);
    }

    ~DescriptorScene() {
        StopWorld();
    }

    bool NewLayer(uint64 id, const char* path, WorldLayerType type) noexcept {
        auto logical = ParseLogicalPath(env.allocator, path);
        return logical &&
               set.Create(logical.Value(), GeneratedType<WorldLayerAsset>::Id(), FixedId(id)) &&
               SaveLayerType(id, type);
    }

    // 층 에셋의 종류를 바꾸고 저장한다(색인도 새 파일을 본다).
    bool SaveLayerType(uint64 id, WorldLayerType type) noexcept {
        {
            auto borrowed = set.Registry().ResolveForWrite<WorldLayerAsset>(
                set.Access(), RepresentativeOf(set, id));
            if (!borrowed) {
                return false;
            }

            auto layer = borrowed.Value().Get();
            if (!layer) {
                return false;
            }

            layer.Value()->layerType = type;
        }

        return set.MarkDirty(FixedId(id)) && set.Save(FixedId(id), lock, EditorSaveOptions{});
    }

    // navigation이 있으면 레벨을 열기 전에 World에 꽂는다(World보다 오래 산다).
    bool StartWorld(uint64 salt, NavigationSystem* navigation = nullptr) noexcept {
        WorldDesc desc;
        desc.name = "LevelStreamingDescriptors";
        desc.kind = WorldKind::Editor;
        desc.context = {0x4c534445ull, salt};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.objects.names = &env.names;
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        if (navigation != nullptr && !world->SetNavigationSystem(navigation)) {
            return false;
        }

        LevelPlacementHooks table;
        table.spawn = &SpawnNone;
        if (!world->BindLevelPlacementHooks(GeneratedType<SavePlacement>::Id(), table)) {
            return false;
        }

        auto opened = OpenLevel(env.allocator, set, *world, FixedId(MainId));
        if (!opened) {
            return false;
        }

        level = opened.Value().level;
        return true;
    }

    void StopWorld() noexcept {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
    }

    // level의 WorldSettings 스트리밍 설정을 쓴다.
    template <class Write>
    bool Settings(Write&& write) noexcept {
        return world
            ->With<WorldSettings>(
                world->LevelWorldSettings(level),
                [&](WorldSettings& settings) noexcept { write(settings.streaming); })
            .IsOk();
    }

    template <class T>
    ObjectHandle Spawn() noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<T>(params);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    // actor에 T를 더해 location에 둔다. root면 root Component로 한다.
    template <class T>
    ObjectHandle AddScene(ObjectHandle actor, const Vec3d& location, bool root) noexcept {
        auto made = world->AddComponent<T>(actor);
        if (!made) {
            return {};
        }

        const bool placed =
            Done(world->With<SceneComponent>(made.Value(), [&](SceneComponent& scene) noexcept {
                return scene.SetRelativeLocation(location).IsOk();
            }));
        const bool rooted = !root || Done(world->With<Actor>(actor, [&](Actor& owner) noexcept {
            return owner.SetRootComponent(made.Value()).IsOk();
        }));
        return placed && rooted ? made.Value() : ObjectHandle{};
    }

    ObjectHandle AddBox(ObjectHandle actor, const Vec3d& location, const Vec3d& extent,
                        bool root) noexcept {
        const ObjectHandle box = AddScene<BoxComponent>(actor, location, root);
        const bool sized =
            !box.IsNull() && Done(world->With<BoxComponent>(box, [&](BoxComponent& value) noexcept {
                return value.SetBoxExtent(extent).IsOk();
            }));
        return sized ? box : ObjectHandle{};
    }

    Result<LevelSaveResult> Save(AssetDiagnostic* failure = nullptr) noexcept {
        return SaveLevel(env.allocator, set, lock, *world, level, FixedId(MainId), failure);
    }

    const LevelAsset* Asset(uint64 id = MainId) noexcept {
        if (!set.Open(FixedId(id))) {
            return nullptr;
        }

        return Pointer<LevelAsset>(set.Registry(), RepresentativeOf(set, id));
    }

    // id 레벨의 entity 행이다(없으면 null).
    const StreamingActorDescriptor* Row(const Guid& entity, uint64 id = MainId) noexcept {
        const LevelAsset* asset = Asset(id);
        if (asset == nullptr) {
            return nullptr;
        }

        for (const StreamingActorDescriptor& row : asset->streamingDescriptors) {
            if (row.entity == entity) {
                return &row;
            }
        }

        return nullptr;
    }

    const StreamingActorDescriptor* RowOf(ObjectHandle actor) noexcept {
        return Row(world->GetEntityId(actor));
    }

    AssetEnv env;
    Sources sources;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    AssetTypeHookRegistration levelRegistration;
    AssetTypeHookRegistration remapRegistration;
    AssetDatabaseLock lock;
    EditorPackageSet set;
    UniquePtr<World> world;
    ObjectHandle level;
    bool ready = false;
};

// actor의 층을 ids로 바꾼다.
inline bool SetLayers(DescriptorScene& scene, ObjectHandle actor, Span<const uint64> ids) noexcept {
    Array<SoftObjectRef<Object>> layers(scene.env.allocator);
    for (const uint64 id : ids) {
        SoftObjectRef<Object> layer(scene.env.allocator);
        if (!layer.TryAssign(FixedId(id), "") || !layers.TryPushBack(Move(layer))) {
            return false;
        }
    }

    return Done(scene.world->With<Actor>(
        actor, [&](Actor& value) noexcept { return value.SetWorldLayers(layers.View()).IsOk(); }));
}

} // namespace rocks::level_streaming_test
