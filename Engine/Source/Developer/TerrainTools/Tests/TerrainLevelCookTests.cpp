// 지형이 있는 레벨을 저장하고 쿠킹해 게임 World에 올리는 시험이다(Docs/Design/Terrain 9.7.5절
// TN12a4): 화면이 있는 profile은 지형 component와 충돌 행을 모두 내고, 전용 서버 profile은 충돌만
// 낸다. stripPhysicsWhenCookedServer는 너겟이 있는 상태에서 껐다 켜도 결과가 따라 바뀐다. 쿠킹
// 순서는 제품과 같다(CookProject, LevelCookProcessor, LevelLoader).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetCooker/AssetCooker.module.generated.h>
#include <AssetCooker/CookArtifacts.h>
#include <AssetCooker/CookConfig.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetCooker/CookProject.h>
#include <AssetCooker/CookRootLock.h>
#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetCacheSettings.h>
#include <AssetRuntime/CookedManifest.h>
#include <AssetRuntime/Tests/GateStreamedIoTestSupport.h>
#include <AssetRuntime/Tests/ManagerTestSupport.h>
#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/LevelLoader.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <Platform/File.h>
#include <TargetProfiles/TargetProfile.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Query/TerrainHeightfieldSource.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainModule.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Cook/TerrainCollisionDataCooker.h>
#include <TerrainTools/Cook/TerrainComponentDataCooker.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/World/TerrainCreate.h>
#include <TerrainTools/World/TerrainPackageLayers.h>
#include <TerrainTools/World/TerrainWorldMerge.h>
#include <TestSupport/Test.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/World.h>

#include "../../../Runtime/Terrain/Tests/TerrainWorldTestSupport.h"

namespace rocks::test::terrain_level_cook_tests_file {

using namespace rocks::editor_set_test;

namespace {

constexpr uint64 LevelId = 0x5700;
constexpr StringView LevelPath = "/Game/Maps/Valley";
constexpr StringView MapsDirectory = "/Game/Maps/";
constexpr int32 LevelQuads = 7;
constexpr int32 LevelComponentsX = 2;
constexpr int32 LevelComponentsY = 1;
constexpr usize LevelComponents = 2;
constexpr uint16 LevelHeightBase = 32768;
constexpr uint16 LevelHeightStepX = 128;
constexpr uint16 LevelHeightStepY = 384;
constexpr double LevelTraceTop = 10000.0;
constexpr double LevelHitTolerance = 0.05;
// 레벨 요청 하나가 끝날 때까지 돌리는 진행 횟수의 상한이다(시간에 기대지 않는다).
constexpr uint32 LevelLoadRounds = 16;
constexpr usize LevelSubsystemCount = 3;
const QueryFilter LevelStaticBodies =
    QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic));

ContentHash LevelHashOf(StringView text) noexcept {
    return ContentHasher::Hash(
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

bool LevelCookedRoot(StringBuilderBase& out, StringView profile) noexcept {
    return out.TryAppend("Saved/Cooked/").IsOk() && out.TryAppend(profile).IsOk();
}

WorldDesc LevelWorldDesc(const char* name, WorldKind kind, uint64 salt, AssetEnv& env,
                         Span<const WorldSubsystemType> subsystems) noexcept {
    constexpr uint64 ContextHigh = 0x56414c4c4559ull;
    WorldDesc desc;
    desc.name = name;
    desc.kind = kind;
    desc.context = {ContextHigh, salt};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    desc.subsystems = subsystems;
    desc.objects.names = &env.names;
    return desc;
}

// 만들 셰이더가 없는 산출물 단계다. 화면이 있는 profile은 단계가 있어야 쿠킹한다.
class EmptyShaderStage final : public CookArtifactStage {
public:
    CookArtifactKind Kind() const noexcept override {
        return CookArtifactKind::ShaderLibrary;
    }

    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{};
    }

    Result<void> Run(const CookArtifactRequest&, CookArtifactSink&) noexcept override {
        return Result<void>::Success();
    }
};

// 지형 하나를 저장한 레벨의 프로젝트다. 편집 World를 열어 둔 채 고쳐 다시 저장하고 쿠킹한다.
struct LevelCookProject {
    LevelCookProject(AssetEnv& sceneEnv, const char* tag) noexcept
        : env(sceneEnv), root(tag), layout(env.allocator),
          files(env.allocator, Initialized(layout, root)), index(env.allocator, layout),
          hooks(env.allocator, env.types), tokens(env.allocator), set(env.allocator, SetConfig()),
          nuggetSettings(env.allocator), heights(env.allocator) {
        subsystems[0] = PhysicsWorldSubsystem::Type();
        subsystems[1] = TerrainWorldSubsystem::Type();
        ready = Build();
    }

    ~LevelCookProject() {
        if (world) {
            CHECK(world->Shutdown());
        }
    }

    static StringView Initialized(ProjectLayout& projectLayout, const TempProject& temp) noexcept {
        return projectLayout.Initialize(temp.Root(), StringView()) ? projectLayout.Root()
                                                                   : temp.Root();
    }

    EditorPackageSetConfig SetConfig() noexcept {
        constexpr uint64 SetContextHigh = 0x56414c534554ull;
        EditorPackageSetConfig config;
        config.types = &env.types;
        config.files = &files;
        config.layout = &layout;
        config.index = &index;
        config.read.engineVersion = TestEngineVersion;
        config.registryContext = ContextId{SetContextHigh, 1};
        config.registryOptions.names = &env.names;
        config.hooks = &hooks;
        return config;
    }

    bool Build() noexcept {
        auto levelHooks = RegisterLevelAssetHooks(hooks);
        PackageReadOptions read;
        read.engineVersion = TestEngineVersion;
        return levelHooks && tokens.TryPushBack(Move(levelHooks.Value())) && root.made &&
               files.Ready() && files.AddDirectory("Content") &&
               files.AddDirectory("Content/Maps") && index.Rebuild(files, read) &&
               set.Initialize() && lock.Acquire(layout, 0) && Author() && Save() && OpenNuggets();
    }

    // 편집 World에 지형을 만들고 병합한다.
    bool Author() noexcept {
        auto made = UniquePtr<World>::TryMake(
            env.allocator, env.allocator, env.types,
            LevelWorldDesc("ValleyEditor", WorldKind::Editor, 1, env,
                           Span<const WorldSubsystemType>(subsystems, 2)));
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        auto path = ParseLogicalPath(env.allocator, LevelPath);
        if (!path ||
            !NewLevelAsset(env.allocator, set, env.types, path.Value(), FixedId(LevelId))) {
            return false;
        }

        auto opened = OpenLevel(env.allocator, set, *world, FixedId(LevelId));
        if (!opened) {
            return false;
        }

        level = opened.Value().level;
        TerrainCreateParams params;
        params.level = level;
        params.sizing.subsectionSizeQuads = LevelQuads;
        params.sizing.numSubsections = 1;
        params.sizing.componentCountX = LevelComponentsX;
        params.sizing.componentCountY = LevelComponentsY;
        for (int32 y = 0; y < params.sizing.VertexCountY(); ++y) {
            for (int32 x = 0; x < params.sizing.VertexCountX(); ++x) {
                if (!heights.TryPushBack(static_cast<uint16>(
                        LevelHeightBase + x * LevelHeightStepX + y * LevelHeightStepY))) {
                    return false;
                }
            }
        }

        TerrainDiscardChangeSink sink;
        ObjectAccessScope scope(world->Access());
        auto created = CreateTerrain(*world, params, heights.View(), sink);
        if (!created) {
            return false;
        }

        terrain = created.Value();
        auto guid = world->With<TerrainProxy>(
            terrain, [](TerrainProxy& proxy) noexcept { return proxy.terrainGuid; });
        if (!guid) {
            return false;
        }

        terrainGuid = guid.Value();
        TerrainPackageLayers layers(set, env.names);
        return TerrainWorldMerge::Process(*world, terrainGuid, layers, layers, world->Access())
            .IsOk();
    }

    bool Save() noexcept {
        return world->Settle() &&
               SaveLevel(env.allocator, set, lock, *world, level, FixedId(LevelId)).IsOk();
    }

    bool StripOnServer(bool strip) noexcept {
        return world->With<TerrainProxy>(terrain, [strip](TerrainProxy& proxy) noexcept {
            proxy.stripPhysicsWhenCookedServer = strip;
        }) && Save();
    }

    // 너겟은 실제 파일에 둔다(임시 프로젝트 폴더).
    bool OpenNuggets() noexcept {
        auto made = UniquePtr<NuggetCache>::TryMake(env.allocator, env.allocator,
                                                    platform::PhysicalFileSystem(), clock);
        if (!made || !nuggetSettings.localPath.TryAssign(NuggetDefaultLocalPath)) {
            return false;
        }

        nuggets = Move(made.Value());
        return nuggets->Open(nuggetSettings, root.Root()).IsOk();
    }

    // name profile로 쿠킹한다. server면 그래픽 backend가 없다.
    Result<void> Cook(StringView name, bool server) noexcept {
        TargetProfile profile(env.allocator);
        if (auto assigned = profile.id.TryAssign(name); !assigned) {
            return assigned;
        }

        if (!server) {
            // 쿠킹 manifest는 backend마다 셰이더 형식 목록을 요구한다.
            String backend(env.allocator);
            String key(env.allocator);
            ShaderFormatList list(env.allocator);
            if (!backend.TryAssign("Vulkan") || !key.TryAssign("Vulkan") ||
                !list.formats.TryEmplaceBack(env.allocator) ||
                !list.formats[0].TryAssign("VULKAN_SM5") ||
                !profile.graphicsBackends.TryPushBack(Move(backend)) ||
                !profile.shaderFormats.Insert(Move(key), Move(list))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        CookRootLock cookLock;
        if (auto acquired = cookLock.Acquire(env.allocator, layout.SavedDirectory(),
                                             CookRootKind::Game, name, 0);
            !acquired) {
            return acquired;
        }

        LevelCookProcessor levelCook(env.allocator);
        TerrainComponentDataCooker componentCooker;
        TerrainCollisionDataCooker collisionCooker;
        DefaultCookProcessor fallback;
        CookProcessorTable processors(env.allocator, env.types, fallback);
        if (auto registered = RegisterLevelCookProcessor(&levelCook, processors); !registered) {
            return registered;
        }

        if (auto added = levelCook.AddComponentDataCooker(GeneratedType<TerrainComponent>::Id(),
                                                          componentCooker);
            !added) {
            return added;
        }

        if (auto added = levelCook.AddComponentDataCooker(
                GeneratedType<TerrainCollisionComponent>::Id(), collisionCooker);
            !added) {
            return added;
        }

        CookSettings settings(env.allocator);
        String maps(env.allocator);
        if (!maps.TryAssign(MapsDirectory) || !settings.alwaysCook.TryPushBack(Move(maps))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        EmptyShaderStage stage;
        CookArtifactStageTable stages;
        if (auto registered = stages.Register(stage); !registered) {
            return registered;
        }

        EngineContentSettings engineContent(env.allocator);
        CookProjectRequest request;
        request.files = &files;
        request.layout = &layout;
        request.lock = &lock;
        request.cookLock = &cookLock;
        request.index = &index;
        request.packages = &set;
        request.types = &env.types;
        request.processors = &processors;
        request.profile = &profile;
        request.profileSettings = LevelHashOf(name);
        request.settings = &settings;
        request.cookSettings = LevelHashOf("settings");
        request.engineContent = &engineContent;
        request.engineContentSettings = LevelHashOf("engine content");
        request.cookedBy = TestEngineVersion;
        request.nuggets = nuggets.Get();
        request.stages = &stages;
        CookProjectResult result(env.allocator);
        if (auto cooked = CookProject(env.allocator, request, result); !cooked) {
            return cooked;
        }

        return result.published ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    AssetEnv& env;
    TempProject root;
    ProjectLayout layout;
    MemoryFileSystem files;
    AssetIndex index;
    AssetTypeHookTable hooks;
    Array<AssetTypeHookRegistration> tokens;
    EditorPackageSet set;
    AssetDatabaseLock lock;
    NuggetCacheSettings nuggetSettings;
    NuggetSystemClock clock;
    UniquePtr<NuggetCache> nuggets;
    WorldSubsystemType subsystems[2] = {};
    UniquePtr<World> world;
    ObjectHandle level{};
    ObjectHandle terrain{};
    Guid terrainGuid{};
    Array<uint16> heights;
    bool ready = false;
};

// 한 profile의 쿠킹 출력을 올린 게임 World다.
struct LevelCookedGame {
    explicit LevelCookedGame(AssetEnv& sceneEnv) noexcept
        : env(sceneEnv), manifest(sceneEnv.allocator), root(sceneEnv.allocator),
          streamed(sceneEnv.allocator), rig(sceneEnv) {
        subsystems[0] = PhysicsWorldSubsystem::Type();
        subsystems[1] = TerrainWorldSubsystem::Type();
        subsystems[2] = LevelLoader::Type();
    }

    ~LevelCookedGame() {
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
    }

    bool AddFile(LevelCookProject& project, StringView path, bool isStreamed) noexcept {
        return rig.io.Add(path, project.files.Bytes(path)) &&
               (!isStreamed || streamed.Add(path, project.files.Bytes(path)));
    }

    bool AddCookedFiles(LevelCookProject& project, StringView profile) noexcept {
        StringBuilder<128> rootPath(env.allocator);
        StringBuilder<128> manifestPath(env.allocator);
        if (!LevelCookedRoot(rootPath, profile) || !root.TryAssign(rootPath.View()) ||
            !manifestPath.TryAppend(root.View()) ||
            !manifestPath.TryAppend("/CookedManifest.rman")) {
            return false;
        }

        auto read = ReadCookedManifest(env.allocator, project.files.Bytes(manifestPath.View()));
        if (!read) {
            return false;
        }

        manifest = Move(read.Value());
        for (const CookedManifestEntry& entry : manifest.entries) {
            StringBuilder<256> path(env.allocator);
            if (!path.TryAppend(root.View()) || !path.TryAppendAscii('/') ||
                !AppendCookedPackagePath(path, entry.asset, entry.packageHash) ||
                !AddFile(project, path.View(), false)) {
                return false;
            }

            StringBuilder<256> sidecar(env.allocator);
            if (entry.sidecarBytes != 0 &&
                (!sidecar.TryAppend(root.View()) || !sidecar.TryAppendAscii('/') ||
                 !AppendCookedSidecarPath(sidecar, entry.asset, entry.sidecarHash) ||
                 !AddFile(project, sidecar.View(), true))) {
                return false;
            }
        }

        return true;
    }

    // 쿠킹한 레벨을 게임 World에 올린다.
    bool Start(LevelCookProject& project, StringView profile, uint64 salt) noexcept {
        if (!AddCookedFiles(project, profile)) {
            return false;
        }

        constexpr uint64 ManagerContextHigh = 0x56414c4d4752ull;
        rig.config.loader.allocator = &env.allocator;
        rig.config.loader.types = &env.types;
        rig.config.loader.manifest = &manifest;
        rig.config.loader.cookedRoot = root.View();
        rig.config.loader.runtimeProfile = profile;
        rig.config.loader.io = &rig.io;
        rig.config.loader.worker = &rig.worker;
        rig.config.registryContext = ContextId{ManagerContextHigh, salt};
        rig.config.registryOptions.names = &env.names;
        rig.config.streamedIo = &streamed;
        if (!rig.Start()) {
            return false;
        }

        auto made = UniquePtr<World>::TryMake(
            env.allocator, env.allocator, env.types,
            LevelWorldDesc("ValleyGame", WorldKind::Game, salt, env,
                           Span<const WorldSubsystemType>(subsystems, LevelSubsystemCount)));
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        loader = world->GetSubsystem<LevelLoader>();
        return loader != nullptr && loader->BindManager(*rig.manager) && LoadLevel();
    }

    bool LoadLevel() noexcept {
        SoftObjectRef<LevelAsset> asset(env.allocator);
        auto callback = LevelLoadCallback::TryCreate(env.allocator,
                                                     [this](Result<LoadedLevel> result) noexcept {
                                                         ++calls;
                                                         loaded = result.IsOk();
                                                     });
        if (!asset.TryAssign(FixedId(LevelId), "") || !callback) {
            return false;
        }

        auto ticket = loader->RequestLevel(asset, LevelLoadOptions{}, Move(callback.Value()));
        if (!ticket) {
            return false;
        }

        for (uint32 round = 0; round < LevelLoadRounds && calls == 0; ++round) {
            if (!rig.Settle()) {
                return false;
            }

            loader->Advance();
        }

        return calls == 1 && loaded;
    }

    TerrainWorldSubsystem& Subsystem() noexcept {
        return *world->GetSubsystem<TerrainWorldSubsystem>();
    }

    AssetEnv& env;
    CookedManifest manifest;
    String root;
    // AssetManager보다 오래 산다(그래서 rig보다 먼저 선언한다).
    asset_test::GateStreamedIo streamed;
    asset_test::ManagerRig rig;
    WorldSubsystemType subsystems[LevelSubsystemCount] = {};
    UniquePtr<World> world;
    LevelLoader* loader = nullptr;
    uint32 calls = 0;
    bool loaded = false;
};

// 정점 (x, y) 자리의 높이 질의와 아래로 쏜 ray다.
struct LevelGround {
    Optional<double> height;
    bool hit = false;
    double hitZ = 0.0;
};

LevelGround LevelGroundAt(World& world, const Guid& terrain, double x, double y) noexcept {
    LevelGround ground;
    TerrainWorldSubsystem* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const Vec3d top(x, y, LevelTraceTop);
    ground.height =
        subsystem->CollisionHeightAtLocation(terrain, top, TerrainHeightfieldSource::Complex);
    QueryParams params;
    params.traceComplex = true;
    HitResult hit;
    ground.hit =
        LineTraceFirst(world, top, Vec3d(x, y, -LevelTraceTop), LevelStaticBodies, params, hit);
    ground.hitZ = ground.hit ? hit.impactPoint.z : 0.0;
    return ground;
}

// 화면에 그릴 값(heightmap)이 있는 component 수다.
usize LevelDrawnComponents(LevelCookedGame& game, const Guid& terrain) noexcept {
    const TerrainInfo* info = game.Subsystem().FindInfo(terrain);
    usize drawn = 0;
    for (int32 x = 0; info != nullptr && x < LevelComponentsX; ++x) {
        const ObjectHandle component = info->FindComponent(IntVec2{x, 0});
        auto has =
            game.world->With<TerrainComponent>(component, [](TerrainComponent& value) noexcept {
                CHECK(value.EditData() == nullptr);
                return static_cast<bool>(value.HeightmapSlot().heightmap);
            });
        drawn += has && has.Value() ? 1 : 0;
    }

    return drawn;
}

// 게임의 높이 질의와 ray가 편집 World와 같은지 정점 사이 여러 점에서 본다. 짝이 없으면 둘 다 답이
// 없어야 한다.
void LevelCheckGround(LevelCookProject& project, LevelCookedGame& game,
                      bool hasCollision) noexcept {
    constexpr double Points[][2] = {
        {-650.0, -300.0}, {-20.0, 10.0}, {333.0, 215.0}, {640.0, -120.0}};
    for (const double (&point)[2] : Points) {
        const LevelGround editor =
            LevelGroundAt(*project.world, project.terrainGuid, point[0], point[1]);
        const LevelGround cooked =
            LevelGroundAt(*game.world, project.terrainGuid, point[0], point[1]);
        REQUIRE(editor.height.HasValue() && editor.hit);
        CHECK(cooked.height.HasValue() == hasCollision && cooked.hit == hasCollision);
        if (cooked.height && cooked.hit) {
            CHECK(*cooked.height == *editor.height);
            CHECK(math::Abs(cooked.hitZ - editor.hitZ) <= LevelHitTolerance);
        }
    }
}

bool LevelRegisterTypes(AssetEnv& env) noexcept {
    return env.Ready() && RegisterWorldTypes(env.modules).IsOk() &&
           RegisterLevelAssetsTypes(env.modules).IsOk() &&
           RegisterTerrainTypes(env.modules).IsOk() &&
           generated::AssetCooker::RegisterModuleTypes(env.modules).IsOk();
}

} // namespace

// 화면이 있는 profile은 렌더 값과 충돌을 모두 올린다.
TEST(TerrainTools_LevelCookLoadsInAGame) {
    AssetEnv env;
    REQUIRE(LevelRegisterTypes(env));
    TerrainTestLogs logs;
    LevelCookProject project(env, "terrain-level-cook");
    REQUIRE(project.ready);
    REQUIRE(project.Cook("Windows", false));
    LevelCookedGame game(env);
    REQUIRE(game.Start(project, "Windows", 1));
    CHECK(LevelDrawnComponents(game, project.terrainGuid) == LevelComponents);
    LevelCheckGround(project, game, true);
    CHECK(!game.Subsystem().HasMergeRequests(project.terrainGuid));
    CHECK(logs.Errors() == 0 && logs.ToolErrors() == 0);
}

// 전용 서버 profile은 화면 값 없이 충돌 질의에 답한다. 빼기 필드를 켜면 충돌도 빠지고, 다시 끄면
// 돌아온다(행의 편집 byte는 그대로라 너겟 키가 필드를 따라야 한다). 화면이 있는 profile은 필드를
// 보지 않는다.
TEST(TerrainTools_LevelCookStripsServerCollision) {
    AssetEnv env;
    REQUIRE(LevelRegisterTypes(env));
    TerrainTestLogs logs;
    LevelCookProject project(env, "terrain-level-strip");
    REQUIRE(project.ready);
    uint64 salt = 1;
    for (const bool strip : {false, true, false}) {
        REQUIRE(project.StripOnServer(strip));
        REQUIRE(project.Cook("WindowsServer", true));
        LevelCookedGame server(env);
        REQUIRE(server.Start(project, "WindowsServer", salt++));
        CHECK(LevelDrawnComponents(server, project.terrainGuid) == 0u);
        LevelCheckGround(project, server, !strip);
    }

    REQUIRE(project.StripOnServer(true));
    REQUIRE(project.Cook("Windows", false));
    LevelCookedGame game(env);
    REQUIRE(game.Start(project, "Windows", salt));
    LevelCheckGround(project, game, true);
    CHECK(logs.Errors() == 0 && logs.ToolErrors() == 0);
}

} // namespace rocks::test::terrain_level_cook_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
