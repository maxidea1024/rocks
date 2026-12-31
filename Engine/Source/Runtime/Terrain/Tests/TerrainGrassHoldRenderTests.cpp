// 미리 심은 grass의 메시와 머티리얼까지 보는 시험이다(Docs/Design/Terrain 6.8.8절 시험 5, 6, 10): 실제
// 렌더 장면 subsystem과 가짜 렌더 자원 위에서 돈다.
#include <Base/InitializerList.h>
#include <Material/EngineMaterialIds.h>
#include <Terrain/Grass/TerrainGrassHold.h>
#include <WorldIntegration/WorldIntegrationSettings.h>

#include "../../WorldIntegration/Tests/RenderSceneTestSupport.h"
#include "TerrainGrassSystemTestSupport.h"

namespace rocks::test::terrain_grass_hold_render_tests_file {

namespace {

using namespace rocks::test::terrain_grass_system;
using render_scene_test_support::MaterialAsset;
using render_scene_test_support::SceneRig;
using terrain_render_send::SendSpawn;
using terrain_render_send::SendStep;
using State = TerrainGrassHoldState;

constexpr IntVec2 OneBase[] = {{0, 0}};
constexpr Vec3d NearView{GrassSize * 0.5, GrassSize * 0.5, 0.0};
// 심고, 렌더러가 받아들이고, 답을 볼 만큼의 프레임 수다.
constexpr int32 PlantFrames = 6;

// 렌더 연결(rig)과 지형 색인·렌더 장면을 넣은 게임 World다. World가 먼저 사라진다.
struct HoldScene {
    HoldScene() noexcept
        : settings(test::config::DevelopmentRules()), renderScene(RenderSceneSubsystem::Type()),
          fixture(WorldKind::Game, true, true, &settings.Context(), &renderScene) {
    }

    ~HoldScene() {
        // 마지막 packet이 World가 할당한 것을 나눠 가지므로 World보다 먼저 버린다.
        (void)rig.arena.Reset();
    }

    bool Start() noexcept {
        config::ConfigContext& context = settings.Context();
        if (!RegisterWorldIntegrationSettings(context) ||
            !terrain::RegisterTerrainConsoleSettings(context) || !context.Sync() ||
            !context.CompleteStartup() || !rig.StartConnection() || !fixture.Ready() ||
            !env.Ready() || !RegisterTerrainTypes(env.modules)) {
            return false;
        }

        rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        TerrainGrassType* type = types.Open(MeadowId);
        if (type == nullptr ||
            !AddGrassVariety(env.allocator, *type, GrassDensity, GrassCull, true)) {
            return false;
        }

        Grass().SetTypeSource(&types);
        auto* scene = fixture.world->GetSubsystem<RenderSceneSubsystem>();
        return scene != nullptr && fixture.world->BeginPlay().IsOk() &&
               scene->AttachConnection(rig.connection.Get()).IsOk();
    }

    TerrainGrassSystem& Grass() noexcept {
        return fixture.Subsystem()->Grass();
    }

    // 원점에 component 하나인 지형을 더한다.
    ObjectHandle AddTerrain(uint64 guid) noexcept {
        World& world = *fixture.world;
        SendTerrain place;
        place.guidLow = guid;
        place.root =
            Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d(GrassScale, GrassScale, GrassScale));
        Array<ObjectHandle> components(TerrainAllocator());
        const ObjectHandle terrain = SendSpawn(world, place, OneBase, components);
        const bool isSet = SetGrassMapOf(world, components[0], 255) &&
                           SetGrassTypeOf(world, components[0], fixture.Intern("Meadow"), MeadowId);
        CHECK(isSet);
        return isSet ? terrain : ObjectHandle{};
    }

    bool SetHidden(ObjectHandle terrain, bool hidden) noexcept {
        return fixture.world
            ->With<TerrainProxy>(
                terrain,
                [&](TerrainProxy& proxy) noexcept { return proxy.SetActorHiddenInGame(hidden); })
            .IsOk();
    }

    TerrainGrassHold Hold() noexcept {
        auto held = Grass().HoldAround(NearView);
        CHECK(held);
        return held ? Move(held.Value()) : TerrainGrassHold();
    }

    // 프레임 count개: Tick → 새 컴포넌트에 메시 사본 → 연결 Update → BuildFrame → 받아들임.
    bool Frames(int32 count = 1) noexcept {
        for (int32 index = 0; index < count; ++index) {
            (void)rig.arena.Reset();
            RenderSceneFrame frame;
            if (!fixture.world->Tick(SendStep) || !LoadMeshes()) {
                return false;
            }

            rig.connection->Update();
            if (!rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame)) {
                return false;
            }

            lastAdds = 0;
            for (const auto& packet : frame.packets) {
                lastAdds += packet.changes.adds.Size();
            }

            rig.connection->Commit(true);
        }

        return true;
    }

    // 다음 Tick부터 카메라 하나가 location에 있다.
    bool LookFrom(const Vec3d& location) noexcept {
        return fixture.world->SetViewLocations(Span<const Vec3d>(&location, 1)).IsOk();
    }

    // 렌더 장면이 지금 그릴 수 있다고 답하는 grass 컴포넌트의 수다.
    uint32 DrawnGrass() noexcept {
        static constexpr usize MaxComponents = 16;
        World& world = *fixture.world;
        const auto* scene = world.GetSubsystem<RenderSceneSubsystem>();
        uint32 drawn = 0;
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            if (!world.With<TerrainGrassActor>(actor, [](TerrainGrassActor&) noexcept {})) {
                return;
            }

            ObjectHandle listed[MaxComponents];
            auto count = world.GetComponents(actor, Span<ObjectHandle>(listed));
            for (uint32 index = 0; count && index < count.Value(); ++index) {
                RenderPrimitiveId id;
                (void)world.With<GrassInstancedStaticMeshComponent>(
                    listed[index], [&](GrassInstancedStaticMeshComponent& value) noexcept {
                        id.slot = value.RenderPrimitiveSlot();
                    });
                drawn += scene->PrimitiveReadiness(id).state == RenderPrimitiveReadinessState::Drawn
                             ? 1
                             : 0;
            }
        });
        return drawn;
    }

    // 에셋을 읽은 것처럼 grass 컴포넌트에 메시 사본을 준다. 이미 있으면 그대로다.
    bool LoadMeshes() noexcept {
        static constexpr usize MaxComponents = 16;
        World& world = *fixture.world;
        Array<ObjectHandle> actors(TerrainAllocator());
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            if (world.With<TerrainGrassActor>(actor, [](TerrainGrassActor&) noexcept {})) {
                SendMust(actors.TryPushBack(actor));
            }
        });
        bool ok = true;
        for (const ObjectHandle actor : actors) {
            ObjectHandle listed[MaxComponents];
            auto count = world.GetComponents(actor, Span<ObjectHandle>(listed));
            for (uint32 index = 0; count && index < count.Value(); ++index) {
                (void)world.With<GrassInstancedStaticMeshComponent>(
                    listed[index], [&](GrassInstancedStaticMeshComponent& value) noexcept {
                        if (value.HasLoadedMeshInfo()) {
                            return;
                        }

                        StaticMeshLoadInfo info(env.allocator);
                        info.materialSlotCount = 1;
                        info.renderLodCount = 1;
                        info.bounds.boxExtent = Vec3d(10.0, 10.0, 10.0);
                        info.bounds.sphereRadius = 20.0;
                        ok = ok && info.renderSlotMaterials.TryPushBack(MaterialAsset).IsOk() &&
                             value.ApplyLoadedMeshInfo(GrassMeshId, info).IsOk();
                    });
            }
        }

        return ok;
    }

    SceneRig rig;
    TerrainTestLogs logs;
    test::config::ConfigFixture settings;
    WorldSubsystemType renderScene;
    asset_test::AssetEnv env;
    GrassTypes types{env};
    TerrainTestWorld fixture;
    // 마지막 프레임의 packet이 더한 인스턴스 수다.
    usize lastAdds = 0;
};

bool Is(const TerrainGrassHold& hold, State state, ErrorCode error = ErrorCode::None) noexcept {
    return hold.State() == state && hold.Error() == error;
}

} // namespace

// 심은 것만으로는 끝나지 않는다. 메시를 읽고 버퍼까지 올라가야 끝난다.
TEST(Terrain_GrassHoldWaitsForTheMesh) {
    HoldScene scene;
    REQUIRE(scene.Start() && !scene.AddTerrain(1).IsNull());
    auto& resources = scene.rig.resources;
    resources.meshReady = false;
    const TerrainGrassHold hold = scene.Hold();
    REQUIRE(scene.Frames(PlantFrames));
    CHECK(scene.Grass().Stats().sections == 1 && Is(hold, State::Loading));

    resources.meshReady = true;
    resources.meshUploading = true;
    REQUIRE(scene.Frames(PlantFrames));
    CHECK(Is(hold, State::Loading));
    resources.meshUploading = false;
    REQUIRE(scene.Frames(PlantFrames));
    CHECK(Is(hold, State::Ready));
}

// 컷의 첫 프레임이다: 쥐고 기다린 자리로 카메라를 옮기면 그 프레임에 렌더러로 더 보낼 것이 없고
// 풀이 이미 장면에 있다. 쥐지 않았으면 그 프레임에는 풀이 없다(견줌).
TEST(Terrain_GrassHoldShowsOnTheFirstFrameOfACut) {
    for (const bool isHeld : {true, false}) {
        HoldScene scene;
        REQUIRE(scene.Start() && !scene.AddTerrain(1).IsNull());
        REQUIRE(scene.LookFrom(Vec3d(-100000.0, 0.0, 0.0)));
        const TerrainGrassHold hold = isHeld ? scene.Hold() : TerrainGrassHold();
        REQUIRE(scene.Frames(PlantFrames));
        REQUIRE(hold.IsSettled() && hold.Error() == ErrorCode::None);

        const uint64 started = scene.Grass().Stats().startedJobs;
        REQUIRE(scene.LookFrom(NearView) && scene.Frames());
        CHECK(scene.DrawnGrass() == (isHeld ? 1u : 0u));
        CHECK(scene.lastAdds == 0);
        CHECK(scene.Grass().Stats().startedJobs == started + (isHeld ? 0u : 1u));
    }
}

// 메시나 머티리얼을 준비하지 못했으면 기다리지 않고 알린다. 메시를 고치면 오류가 없어진다.
TEST(Terrain_GrassHoldReportsAFailedMeshOrMaterial) {
    {
        HoldScene scene;
        REQUIRE(scene.Start() && !scene.AddTerrain(1).IsNull());
        scene.rig.resources.meshFailed = true;
        const TerrainGrassHold hold = scene.Hold();
        REQUIRE(scene.Frames(PlantFrames));
        CHECK(Is(hold, State::Ready, ErrorCode::DependencyFailed) && hold.IsSettled());
        scene.rig.resources.meshFailed = false;
        REQUIRE(scene.Frames(PlantFrames));
        CHECK(Is(hold, State::Ready));
    }

    HoldScene scene;
    REQUIRE(scene.Start() && !scene.AddTerrain(1).IsNull());
    scene.rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Failed;
    const TerrainGrassHold hold = scene.Hold();
    REQUIRE(scene.Frames(PlantFrames));
    CHECK(Is(hold, State::Ready, ErrorCode::DependencyFailed));
}

// 숨긴 지형은 심기만 하고 메시를 기다리지 않는다. 겹친 보이는 지형은 기다린다. 지형을 보이면 다음
// Tick부터 메시를 마저 기다린다.
TEST(Terrain_GrassHoldOnAHiddenTerrain) {
    HoldScene scene;
    REQUIRE(scene.Start());
    const ObjectHandle hidden = scene.AddTerrain(1);
    REQUIRE(!hidden.IsNull() && scene.SetHidden(hidden, true));
    auto& resources = scene.rig.resources;
    resources.meshReady = false;
    const TerrainGrassHold hold = scene.Hold();
    REQUIRE(scene.Frames(PlantFrames));
    CHECK(scene.Grass().Stats().sections == 1 && Is(hold, State::Ready));

    REQUIRE(!scene.AddTerrain(2).IsNull());
    REQUIRE(scene.Frames(PlantFrames));
    CHECK(scene.Grass().Stats().sections == 2 && Is(hold, State::Loading));
    resources.meshReady = true;
    REQUIRE(scene.Frames(PlantFrames));
    CHECK(Is(hold, State::Ready));

    REQUIRE(scene.SetHidden(hidden, false));
    // 아직 앞 Tick의 답이다.
    CHECK(Is(hold, State::Ready));
    REQUIRE(scene.Frames());
    CHECK(Is(hold, State::Loading));
    REQUIRE(scene.Frames(PlantFrames));
    CHECK(Is(hold, State::Ready));
}

} // namespace rocks::test::terrain_grass_hold_render_tests_file
