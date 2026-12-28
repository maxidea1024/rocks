// 지형 component가 실제 렌더 장면 subsystem(RenderSceneSubsystem)과 렌더 lane을 지나는 시험이다
// (Docs/Design/Terrain 3.10.5절 TN4b): 늦은 연결, 떼고 다시 붙임, 부분 갱신, 파괴 뒤 제거.
#include <AssetRuntime/DerivedAsset.h>
#include <Terrain/Render/TerrainMaterialCombinationText.h>
#include <WorldIntegration/WorldIntegrationSettings.h>

#include "../../WorldIntegration/Tests/RenderSceneTestSupport.h"
#include "TerrainRenderSendTestSupport.h"

namespace rocks::test::terrain_render_scene_tests_file {

using namespace rocks::test::terrain_render_send;
using render_scene_test_support::MaterialAsset;
using render_scene_test_support::SceneRig;

namespace {

constexpr IntVec2 SceneBases[] = {IntVec2{0, 0}, IntVec2{SendQuads, 0}};
constexpr usize SceneComponents = 2;

// 렌더 lane·연결(rig)과 지형 색인·렌더 장면 subsystem을 넣은 World다. World가 먼저 사라진다.
struct SceneTerrain {
    SceneTerrain() noexcept
        : settings(test::config::DevelopmentRules()), renderScene(RenderSceneSubsystem::Type()),
          fixture(WorldKind::Game, true, true, &settings.Context(), &renderScene) {
    }

    bool Ready() noexcept {
        config::ConfigContext& context = settings.Context();
        // 렌더 장면은 WorldIntegration 설정(render.force_lod 등)을 읽는다.
        if (!RegisterWorldIntegrationSettings(context) ||
            !terrain::RegisterTerrainConsoleSettings(context) || !context.Sync() ||
            !context.CompleteStartup() || !rig.StartConnection() || !fixture.Ready()) {
            return false;
        }

        // 그리는 것은 MaterialAsset의 지형 조합이다(14.7.2절).
        auto combination = DerivedAssetId(
            DerivedAssetRecipeView{TerrainMaterialGeneratorName, MaterialAsset, StringView()});
        if (!combination) {
            return false;
        }

        rig.resources.Ensure(combination.Value()).state = MaterialRenderState::Ready;
        scene = fixture.world->GetSubsystem<RenderSceneSubsystem>();
        return scene != nullptr;
    }

    // World Tick → 연결 Update → BuildFrame이다.
    bool Frame(RenderSceneFrame& frame) noexcept {
        (void)rig.arena.Reset();
        if (!fixture.world->Tick(SendStep)) {
            return false;
        }

        rig.connection->Update();
        return rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame).IsOk();
    }

    SceneRig rig;
    TerrainTestLogs logs;
    test::config::ConfigFixture settings;
    WorldSubsystemType renderScene;
    TerrainTestWorld fixture;
    RenderSceneSubsystem* scene = nullptr;
};

} // namespace

TEST(Terrain_RenderSceneLateConnectionAndReattach) {
    SceneTerrain rig;
    REQUIRE(rig.Ready());
    World& world = *rig.fixture.world;
    SendTerrain desc;
    desc.material = MaterialAsset;
    Array<ObjectHandle> components(TerrainAllocator());
    const ObjectHandle terrain = SendSpawn(world, desc, SceneBases, components);
    const SharedPtr<TerrainRenderTexture> heightmap = SendHeightmap(2);
    REQUIRE(SendAssignPair(world, terrain, components.View(), heightmap));
    REQUIRE(world.BeginPlay());
    REQUIRE(world.Tick(SendStep));
    CHECK(rig.scene->LiveTerrainTextures() == 0 && heightmap->UserCount() == 0);

    // 늦은 연결과 다시 연결 모두 두 component와 텍스처 하나를 처음부터 보낸다.
    RenderSceneFrame frame;
    for (uint32 attempt = 0; attempt < 2; ++attempt) {
        REQUIRE(rig.scene->AttachConnection(rig.rig.connection.Get()));
        REQUIRE(rig.Frame(frame));
        CHECK(rig.scene->LiveTerrainTextures() == 1 && heightmap->UserCount() == 2);
        REQUIRE(frame.packets.Size() == 1);
        CHECK(frame.packets[0].changes.terrainAdds.Size() == SceneComponents);
        rig.rig.connection->Commit(true);
        if (attempt == 0) {
            REQUIRE(rig.scene->AttachConnection(nullptr));
        }
    }

    // 상자가 같은 부분 갱신은 텍스처만 바꾸고, component가 모두 사라지면 텍스처도 사라진다.
    Array<uint8> mips(TerrainAllocator());
    REQUIRE(mips.TryResize(
        TerrainRenderTexture::MipChainByteSize(IntVec2(SendTexels, SendTexels), SendMips)));
    for (uint8& texel : mips) {
        texel = 5;
    }

    const TerrainHeightmapSlot slot = SendSlot(heightmap, 1);
    REQUIRE(world.With<TerrainComponent>(components[1], [&](TerrainComponent& value) noexcept {
        return value.UpdateHeightmap(mips.View(), slot.localBox, slot.mipToMipMaxDeltas.View(),
                                     slot.heightBlocks.View());
    }));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1);
    CHECK(frame.packets[0].changes.terrainAdds.IsEmpty());
    rig.rig.connection->Commit(true);

    REQUIRE(world.DestroyActor(terrain));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1);
    CHECK(frame.packets[0].changes.terrainRemoves.Size() == SceneComponents);
    rig.rig.connection->Commit(true);
    CHECK(rig.scene->LiveTerrainTextures() == 0 && heightmap->UserCount() == 0);
    CHECK(rig.logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test::terrain_render_scene_tests_file
