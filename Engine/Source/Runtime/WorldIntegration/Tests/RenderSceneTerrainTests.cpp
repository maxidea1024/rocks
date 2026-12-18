#include "RenderSceneTestSupport.h"

#include <RenderData/RenderTerrainDesc.h>
#include <TestSupport/Test.h>
#include <World/Terrain/RenderTerrainScene.h>

// 지형 전달 시험이다(Docs/Design/Renderer 45.2.1절 TNR1a): World의 렌더 지형 장면은 렌더 장면
// subsystem이고, 텍스처는 lane에 바로 만들고 사각형을 갱신하며 지우면 받아들여진 packet 뒤
// 회수한다. component는 머티리얼이 Ready이고 그 추가가 렌더러에 간 뒤에만 지형 추가로 실리고(그
// 전엔 기다리는 수), 값이 바뀌면 값 교체(거부되면 다음 packet에 다시), 빼면 제거다.
namespace rocks::test {

namespace render_scene_terrain_tests_file {

using namespace rocks::test::render_scene_test_support;

constexpr uint32 TextureSize = 4;
constexpr uint32 TexelBytes = 4;
// 4×4 BGRA8에 mip 3개(4×4 + 2×2 + 1×1)다.
constexpr uint32 TextureMips = 3;
constexpr usize TextureBytes = (16 + 4 + 1) * TexelBytes;

render::TerrainRenderDesc TerrainValues(SlotHandle heightmap, double x) noexcept {
    static const uint8 lods[2] = {0, 0};
    render::TerrainRenderDesc desc;
    desc.componentSizeQuads = 3;
    desc.subsectionSizeQuads = 3;
    desc.numSubsections = 1;
    desc.localToWorld = Mat4d::Identity();
    desc.localToWorld.At(3, 0) = x;
    desc.actorWorldPosition = Vec3d(x, 0.0, 0.0);
    desc.localBounds.extent = Vec3d(1.5, 1.5, 1.0);
    desc.localBounds.sphereRadius = 2.5;
    desc.bounds.boxExtent = Vec3d(1.5, 1.5, 1.0);
    desc.bounds.sphereRadius = 2.5;
    desc.heightmap = render::RenderTextureRef{heightmap};
    desc.lodToMaterial = lods;
    desc.lastLodIndex = 1;
    return desc;
}

} // namespace render_scene_terrain_tests_file

using namespace render_scene_terrain_tests_file;

TEST(WorldIntegration_RenderSceneTerrain) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    RenderTerrainScene* terrain = rig.world->GetRenderTerrainScene();
    REQUIRE(terrain == static_cast<RenderTerrainScene*>(rig.scene));

    // 텍스처: 크기·byte가 맞지 않으면 InvalidArgument다.
    uint8 pixels[TextureBytes] = {};
    const render::TerrainTextureDesc textureDesc{TextureSize, TextureSize, TextureMips};
    CHECK(terrain->AddTexture(textureDesc, Span<const uint8>(pixels, TextureBytes - 1)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(terrain->AddTexture({TextureSize, TextureSize, TextureMips + 1}, pixels).Error() ==
          ErrorCode::InvalidArgument);
    auto texture = terrain->AddTexture(textureDesc, pixels);
    REQUIRE(texture.IsOk() && !texture.Value().IsNull());
    CHECK(rig.scene->LiveTerrainTextures() == 1);

    // 사각형 갱신: mip 1의 2×2 전체는 되고, 밖이거나 byte가 다르거나 모르는 텍스처면 거부다.
    const uint8 region[2 * 2 * TexelBytes] = {};
    CHECK(terrain->UpdateTextureRegion(texture.Value(), 1, 0, 0, 2, 2, region).IsOk());
    CHECK(terrain->UpdateTextureRegion(texture.Value(), 1, 1, 0, 2, 2, region).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(terrain
              ->UpdateTextureRegion(texture.Value(), TextureMips, 0, 0, 1, 1,
                                    Span<const uint8>(region, TexelBytes))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(terrain->UpdateTextureRegion(texture.Value(), 0, 0, 0, 2, 1, region).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(terrain
              ->UpdateTextureRegion(SlotHandle{9, 1}, 0, 0, 0, 1, 1,
                                    Span<const uint8>(region, TexelBytes))
              .Error() == ErrorCode::StaleHandle);

    // component: 머티리얼이 Loading이면 싣지 않고 기다리는 수에 센다.
    const AssetId materials[1] = {MaterialAsset};
    auto component =
        terrain->AddComponent(TerrainValues(texture.Value(), 0.0), materials, AssetId{});
    REQUIRE(component.IsOk());
    CHECK(rig.scene->LiveTerrainComponents() == 1);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.terrainAdds.IsEmpty() &&
          frame.packets[0].changes.pendingLoads >= 1);
    rig.connection->Commit(true);

    // Ready면 머티리얼 추가와 함께 지형 추가가 실린다(값은 렌더러 id로 바뀐다).
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& added = frame.packets[0].changes;
    REQUIRE(added.terrainAdds.Size() == 1 && added.materialAdds.Size() == 1);
    const render::RenderTerrainAdd& add = added.terrainAdds[0];
    REQUIRE(add.desc.materials.Size() == 1 && add.desc.lodToMaterial.Size() == 2);
    CHECK(add.desc.materials[0] == added.materialAdds[0].id);
    CHECK(add.desc.heightmap.slot == texture.Value() && add.desc.holeMaterial.IsNull());
    CHECK(add.desc.componentSizeQuads == 3 && add.desc.lastLodIndex == 1);
    const render::RenderTerrainId id = add.id;
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.terrainAdds.IsEmpty() &&
          frame.packets[0].changes.terrainUpdates.IsEmpty());
    rig.connection->Commit(true);

    // 값 교체: 거부되면 다음 packet에 다시 실린다.
    REQUIRE(terrain->UpdateComponent(component.Value(), TerrainValues(texture.Value(), 300.0),
                                     materials, AssetId{}));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.terrainUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.terrainUpdates[0].id == id);
    CHECK(frame.packets[0].changes.terrainUpdates[0].desc.localToWorld.At(3, 0) == 300.0);
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.terrainUpdates.Size() == 1);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.terrainUpdates.IsEmpty());
    rig.connection->Commit(true);

    // 제거: 지형 제거가 실리고(거부되면 다시), 받아들여진 뒤엔 다시 싣지 않는다. 텍스처는 그 뒤
    // 회수한다.
    terrain->RemoveComponent(component.Value());
    terrain->RemoveTexture(texture.Value());
    CHECK(rig.scene->LiveTerrainComponents() == 0 && rig.scene->LiveTerrainTextures() == 0);
    CHECK(terrain
              ->UpdateTextureRegion(texture.Value(), 0, 0, 0, 1, 1,
                                    Span<const uint8>(region, TexelBytes))
              .Error() == ErrorCode::StaleHandle);
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.terrainRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.terrainRemoves[0] == id);
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.terrainRemoves.Size() == 1);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.terrainRemoves.IsEmpty() &&
          frame.packets[0].changes.terrainAdds.IsEmpty());
    rig.connection->Commit(true);

    // 다시 추가한 component는 새 generation으로 간다.
    auto again = terrain->AddComponent(TerrainValues(SlotHandle{}, 0.0), materials, AssetId{});
    REQUIRE(again.IsOk());
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.terrainAdds.Size() == 1);
    CHECK(frame.packets[0].changes.terrainAdds[0].id.slot.index == id.slot.index &&
          frame.packets[0].changes.terrainAdds[0].id.slot.generation > id.slot.generation);
    rig.connection->Commit(true);
    terrain->RemoveComponent(again.Value());
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
}

} // namespace rocks::test

namespace rocks::test {

namespace render_scene_terrain_tests_file {

// 시험 전용 두 번째 머티리얼 에셋이다(Loading으로 시작한다).
constexpr AssetId SecondTerrainMaterial{Guid{0x5254455252000000ull, 20}};

// lane이 받은 Retire 수다(대기 + 끝남).
uint64 LaneRetires(const SceneRig& rig) noexcept {
    const render::RenderLaneStats stats = rig.lane.Stats();
    return stats.retiresPending + stats.retiresCompleted;
}

} // namespace render_scene_terrain_tests_file

// 늦은 해제(45.2.1절): 교체 값이 새 머티리얼을 기다리는 동안 렌더러는 옛 값(옛 heightmap)을
// 그리므로, 지운 옛 텍스처는 교체가 받아들여진 packet 뒤에야 회수한다. 같은 값을 거듭 교체해도
// 기다리는 머티리얼의 사용자는 0을 지나지 않는다(자원 놓기 없음).
TEST(WorldIntegration_RenderSceneTerrainLateRelease) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    RenderTerrainScene* terrain = rig.world->GetRenderTerrainScene();
    REQUIRE(terrain != nullptr);
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    uint8 pixels[TextureBytes] = {};
    const render::TerrainTextureDesc textureDesc{TextureSize, TextureSize, TextureMips};
    auto oldTexture = terrain->AddTexture(textureDesc, pixels);
    auto newTexture = terrain->AddTexture(textureDesc, pixels);
    REQUIRE(oldTexture.IsOk() && newTexture.IsOk());

    const AssetId first[1] = {MaterialAsset};
    auto component =
        terrain->AddComponent(TerrainValues(oldTexture.Value(), 0.0), first, AssetId{});
    REQUIRE(component.IsOk());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.terrainAdds.Size() == 1);
    rig.connection->Commit(true);

    // 새 heightmap·새 머티리얼(Loading)로 교체하고 옛 텍스처를 지운다: 교체가 아직 가지 않아
    // 회수하지 않는다.
    const AssetId second[1] = {SecondTerrainMaterial};
    REQUIRE(terrain->UpdateComponent(component.Value(), TerrainValues(newTexture.Value(), 0.0),
                                     second, AssetId{}));
    terrain->RemoveTexture(oldTexture.Value());
    const uint64 retires = LaneRetires(rig);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.terrainUpdates.IsEmpty());
    rig.connection->Commit(true);
    CHECK(LaneRetires(rig) == retires);

    REQUIRE(terrain->UpdateComponent(component.Value(), TerrainValues(newTexture.Value(), 0.0),
                                     second, AssetId{}));
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    const FakeResources::Entry* waiting = rig.resources.Find(SecondTerrainMaterial);
    REQUIRE(waiting != nullptr);
    CHECK(waiting->users == 1 && waiting->releases == 0);
    CHECK(LaneRetires(rig) == retires);

    // 새 머티리얼이 준비되면 교체가 가고, 그 packet이 받아들여진 뒤 옛 텍스처를 회수한다.
    rig.resources.Ensure(SecondTerrainMaterial).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.terrainUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.terrainUpdates[0].desc.heightmap.slot == newTexture.Value());
    rig.connection->Commit(true);
    CHECK(LaneRetires(rig) == retires + 1);

    terrain->RemoveComponent(component.Value());
    terrain->RemoveTexture(newTexture.Value());
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    CHECK(LaneRetires(rig) == retires + 2);
}

} // namespace rocks::test
