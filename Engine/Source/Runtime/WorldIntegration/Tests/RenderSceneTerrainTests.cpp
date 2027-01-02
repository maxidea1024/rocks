#include "RenderSceneTestSupport.h"

#include <RenderData/RenderTerrainDesc.h>
#include <TestSupport/Test.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>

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
    const SceneMaterialRef materials[1] = {SceneMaterialRef(MaterialAsset)};
    auto component =
        terrain->AddComponent(ObjectHandle{}, TerrainValues(texture.Value(), 0.0), materials);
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
    CHECK(add.desc.heightmap.slot == texture.Value());
    CHECK(add.desc.componentSizeQuads == 3 && add.desc.lastLodIndex == 1);
    const render::RenderTerrainId id = add.id;
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.terrainAdds.IsEmpty() &&
          frame.packets[0].changes.terrainUpdates.IsEmpty());
    rig.connection->Commit(true);

    // 값 교체: 거부되면 다음 packet에 다시 실린다.
    REQUIRE(terrain->UpdateComponent(component.Value(), TerrainValues(texture.Value(), 300.0),
                                     materials));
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

    // 다시 추가한 component는 새 generation으로 간다(heightmap은 등록부에 있어야 한다 — 지운
    // 텍스처·null은 InvalidArgument, Renderer 45.2.9절).
    CHECK(terrain->AddComponent(ObjectHandle{}, TerrainValues(SlotHandle{}, 0.0), materials)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(terrain->AddComponent(ObjectHandle{}, TerrainValues(texture.Value(), 0.0), materials)
              .Error() == ErrorCode::InvalidArgument);
    auto secondTexture = terrain->AddTexture(textureDesc, pixels);
    REQUIRE(secondTexture.IsOk());
    auto again =
        terrain->AddComponent(ObjectHandle{}, TerrainValues(secondTexture.Value(), 0.0), materials);
    REQUIRE(again.IsOk());
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.terrainAdds.Size() == 1);
    CHECK(frame.packets[0].changes.terrainAdds[0].id.slot.index == id.slot.index &&
          frame.packets[0].changes.terrainAdds[0].id.slot.generation > id.slot.generation);
    rig.connection->Commit(true);
    terrain->RemoveComponent(again.Value());
    terrain->RemoveTexture(secondTexture.Value());
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
}

// 준비에 실패한 머티리얼은 null로 그린다. 고쳐 저장해 새 판이 나오면 그 머티리얼의 추가와 함께 값
// 교체로 다시 보낸다(Docs/Design/RocksStrata 49.5절).
TEST(WorldIntegration_RenderSceneTerrainRecoversFailedMaterial) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    RenderTerrainScene* terrain = rig.world->GetRenderTerrainScene();
    REQUIRE(terrain != nullptr);
    uint8 pixels[TextureBytes] = {};
    auto texture = terrain->AddTexture({TextureSize, TextureSize, TextureMips}, pixels);
    REQUIRE(texture.IsOk());
    FakeResources::Entry& entry = rig.resources.Ensure(MaterialAsset);
    entry.state = MaterialRenderState::Failed;
    const SceneMaterialRef materials[1] = {SceneMaterialRef(MaterialAsset)};
    auto component =
        terrain->AddComponent(ObjectHandle{}, TerrainValues(texture.Value(), 0.0), materials);
    REQUIRE(component.IsOk());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.terrainAdds.Size() == 1);
    const render::RenderTerrainAdd& add = frame.packets[0].changes.terrainAdds[0];
    REQUIRE(add.desc.materials.Size() == 1);
    CHECK(add.desc.materials[0].IsNull());
    const render::RenderTerrainId id = add.id;
    rig.connection->Commit(true);
    // 텍스처의 크기를 재지 않는 사용자로 세면 둘이다.
    CHECK(entry.users == entry.unmeasuredUsers + 1);

    entry.state = MaterialRenderState::Ready;
    rig.resources.listedMaterials[0] = MaterialAsset;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& changes = frame.packets[0].changes;
    REQUIRE(changes.materialAdds.Size() == 1 && changes.terrainUpdates.Size() == 1);
    CHECK(changes.terrainUpdates[0].id == id);
    REQUIRE(changes.terrainUpdates[0].desc.materials.Size() == 1);
    CHECK(changes.terrainUpdates[0].desc.materials[0] == changes.materialAdds[0].id);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.terrainUpdates.IsEmpty());
    rig.connection->Commit(true);
    terrain->RemoveComponent(component.Value());
    terrain->RemoveTexture(texture.Value());
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
}

// heightmap 크기·내용 revision(Renderer 45.2.9절): 값은 삽입 텍스처 등록부에서 채우고(공급자 값은
// 무시한다), 사각형 갱신은 revision을 올려 그 텍스처를 쓰는 component를 값 교체로 다시 보낸다(다른
// 텍스처의 component는 그대로다).
TEST(WorldIntegration_RenderSceneTerrainHeightmapValues) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    RenderTerrainScene* terrain = rig.world->GetRenderTerrainScene();
    REQUIRE(terrain != nullptr);
    uint8 pixels[TextureBytes] = {};
    const render::TerrainTextureDesc textureDesc{TextureSize, TextureSize, TextureMips};
    auto shared = terrain->AddTexture(textureDesc, pixels);
    auto other = terrain->AddTexture(textureDesc, pixels);
    REQUIRE(shared.IsOk() && other.IsOk());
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    const SceneMaterialRef materials[1] = {SceneMaterialRef(MaterialAsset)};
    render::TerrainRenderDesc first = TerrainValues(shared.Value(), 0.0);
    first.heightmapSize = IntVec2(999, 999);
    first.heightmapRevision = 42;
    auto a = terrain->AddComponent(ObjectHandle{}, first, materials);
    auto b = terrain->AddComponent(ObjectHandle{}, TerrainValues(shared.Value(), 300.0), materials);
    auto c = terrain->AddComponent(ObjectHandle{}, TerrainValues(other.Value(), 600.0), materials);
    REQUIRE(a.IsOk() && b.IsOk() && c.IsOk());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& added = frame.packets[0].changes;
    REQUIRE(added.terrainAdds.Size() == 3);
    for (const render::RenderTerrainAdd& add : added.terrainAdds) {
        CHECK(add.desc.heightmapSize.x == static_cast<int32>(TextureSize) &&
              add.desc.heightmapSize.y == static_cast<int32>(TextureSize) &&
              add.desc.heightmapRevision == 0);
    }

    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.terrainUpdates.IsEmpty());
    rig.connection->Commit(true);

    // 같은 텍스처를 쓰는 둘만 revision 1로 다시 간다.
    const uint8 region[2 * 2 * TexelBytes] = {};
    REQUIRE(terrain->UpdateTextureRegion(shared.Value(), 1, 0, 0, 2, 2, region));
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& updated = frame.packets[0].changes;
    REQUIRE(updated.terrainUpdates.Size() == 2);
    for (const render::RenderTerrainUpdate& update : updated.terrainUpdates) {
        CHECK(update.desc.heightmap.slot == shared.Value() && update.desc.heightmapRevision == 1 &&
              update.desc.heightmapSize.x == static_cast<int32>(TextureSize));
    }

    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.terrainUpdates.IsEmpty());
    rig.connection->Commit(true);

    // 값 교체는 지금 revision을 싣는다.
    REQUIRE(terrain->UpdateComponent(a.Value(), TerrainValues(shared.Value(), 50.0), materials));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.terrainUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.terrainUpdates[0].desc.heightmapRevision == 1);
    rig.connection->Commit(true);
    terrain->RemoveComponent(a.Value());
    terrain->RemoveComponent(b.Value());
    terrain->RemoveComponent(c.Value());
    terrain->RemoveTexture(shared.Value());
    terrain->RemoveTexture(other.Value());
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
}

// 한 heightmap을 나누는 component(Renderer 45.2.12절): 사각형 갱신은 그 texel을 읽는 component의
// 내용 번호만 올리고 다시 보낸다. 거친 mip의 texel 하나는 여러 component에 걸칠 수 있다. 값 교체는
// 같은 영역이면 내용 번호를 지키고, 영역이 바뀌면 텍스처 번호를 받는다. 높이 묶음은 사본으로 간다.
TEST(WorldIntegration_RenderSceneTerrainHeightmapAreas) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    RenderTerrainScene* terrain = rig.world->GetRenderTerrainScene();
    REQUIRE(terrain != nullptr);
    // 8×8 텍스처를 4×4 영역 넷으로 나눈다(mip 4개: 8, 4, 2, 1).
    constexpr uint32 sharedSize = 8;
    constexpr uint32 sharedMips = 4;
    constexpr usize sharedBytes = (64 + 16 + 4 + 1) * TexelBytes;
    uint8 pixels[sharedBytes] = {};
    auto texture = terrain->AddTexture({sharedSize, sharedSize, sharedMips}, pixels);
    REQUIRE(texture.IsOk());
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    const SceneMaterialRef materials[1] = {SceneMaterialRef(MaterialAsset)};
    const auto values = [&](double x, float biasX, float biasY) noexcept {
        render::TerrainRenderDesc desc = TerrainValues(texture.Value(), x);
        desc.heightmapScaleBias = Vec4(0.125f, 0.125f, biasX, biasY);
        return desc;
    };

    Vec2 blocks[1] = {Vec2(-1.0f, 2.0f)};
    render::TerrainRenderDesc first = values(0.0, 0.0f, 0.0f);
    first.heightBlocks = blocks;
    auto a = terrain->AddComponent(ObjectHandle{}, first, materials);
    auto b = terrain->AddComponent(ObjectHandle{}, values(300.0, 0.5f, 0.0f), materials);
    auto c = terrain->AddComponent(ObjectHandle{}, values(600.0, 0.0f, 0.5f), materials);
    REQUIRE(a.IsOk() && b.IsOk() && c.IsOk());
    blocks[0] = Vec2(9.0f, 9.0f);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.terrainAdds.Size() == 3);
    for (const render::RenderTerrainAdd& add : frame.packets[0].changes.terrainAdds) {
        if (add.desc.localToWorld.At(3, 0) == 0.0) {
            REQUIRE(add.desc.heightBlocks.Size() == 1);
            CHECK(add.desc.heightBlocks[0].x == -1.0f && add.desc.heightBlocks[0].y == 2.0f);
        } else {
            CHECK(add.desc.heightBlocks.IsEmpty());
        }
    }

    rig.connection->Commit(true);

    // b 영역의 왼쪽 위 texel 하나: b만 1로 다시 간다.
    const uint8 texels[4 * 4 * TexelBytes] = {};
    const auto region = [&](uint32 mip, uint32 x, uint32 y, uint32 size) noexcept {
        return terrain->UpdateTextureRegion(
            texture.Value(), mip, x, y, size, size,
            Span<const uint8>(texels, usize{size} * size * TexelBytes));
    };
    REQUIRE(region(0, 4, 0, 1));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.terrainUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.terrainUpdates[0].desc.localToWorld.At(3, 0) == 300.0 &&
          frame.packets[0].changes.terrainUpdates[0].desc.heightmapRevision == 1);
    rig.connection->Commit(true);

    // 아무도 읽지 않는 넷째 영역은 다시 보내는 것이 없다.
    REQUIRE(region(1, 2, 2, 2));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.terrainUpdates.IsEmpty());
    rig.connection->Commit(true);

    // 1×1 mip은 셋 모두가 읽는다.
    REQUIRE(region(3, 0, 0, 1));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.terrainUpdates.Size() == 3);
    for (const render::RenderTerrainUpdate& update : frame.packets[0].changes.terrainUpdates) {
        CHECK(update.desc.heightmapRevision == 3);
    }

    rig.connection->Commit(true);

    // b를 한 번 더 바꾼 뒤 a의 값을 교체해도 a의 번호는 그대로다. a가 c의 영역으로 옮기면 텍스처
    // 번호를 받는다.
    REQUIRE(region(0, 7, 3, 1));
    REQUIRE(terrain->UpdateComponent(a.Value(), values(50.0, 0.0f, 0.0f), materials));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.terrainUpdates.Size() == 2);
    for (const render::RenderTerrainUpdate& update : frame.packets[0].changes.terrainUpdates) {
        const bool isA = update.desc.localToWorld.At(3, 0) == 50.0;
        CHECK(update.desc.heightmapRevision == (isA ? 3u : 4u));
    }

    rig.connection->Commit(true);
    REQUIRE(terrain->UpdateComponent(a.Value(), values(50.0, 0.0f, 0.5f), materials));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.terrainUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.terrainUpdates[0].desc.heightmapRevision == 4);
    rig.connection->Commit(true);
    terrain->RemoveComponent(a.Value());
    terrain->RemoveComponent(b.Value());
    terrain->RemoveComponent(c.Value());
    terrain->RemoveTexture(texture.Value());
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
}

} // namespace rocks::test

namespace rocks::test {

namespace render_scene_terrain_tests_file {

// 시험 전용 두 번째 머티리얼 에셋이다(Loading으로 시작한다).
constexpr AssetId SecondTerrainMaterial{Guid{0x5254455252000000ull, 20}};

// 늦은 연결 시험의 컴포넌트 수다(전에 있던 Actor마다 64개 제한을 넘는다).
constexpr usize LateConnectionComponents = 70;

// lane이 받은 Retire 수다(대기 + 끝남).
uint64 LaneRetires(const SceneRig& rig) noexcept {
    const render::RenderLaneStats stats = rig.lane.Stats();
    return stats.retiresPending + stats.retiresCompleted;
}

} // namespace render_scene_terrain_tests_file

// 연결 번호(45.2.1절 개정 601): 연결이 없으면 0이고 붙을 때마다 새 값이다. 늦게 붙은 연결은 한
// Actor의 컴포넌트를 수와 관계없이 모두 장면에 넣는다.
TEST(WorldIntegration_RenderSceneTerrainConnectionSerial) {
    SceneRig rig;
    REQUIRE(rig.StartConnection());
    REQUIRE(rig.world->Initialize());
    rig.scene = rig.world->GetSubsystem<RenderSceneSubsystem>();
    REQUIRE(rig.scene != nullptr);
    RenderTerrainScene* terrain = rig.world->GetRenderTerrainScene();
    REQUIRE(terrain != nullptr);
    CHECK(terrain->ConnectionSerial() == 0);

    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    ObjectHandle actor;
    const ObjectHandle first = rig.AddMesh(actor);
    REQUIRE(!first.IsNull());
    for (usize index = 1; index < LateConnectionComponents; ++index) {
        auto added = rig.world->AddComponent<StaticMeshComponent>(actor);
        REQUIRE(added);
        auto applied = rig.world->With<StaticMeshComponent>(
            added.Value(), [&](StaticMeshComponent& component) noexcept {
                SoftObjectRef<StaticMesh> mesh(rig.allocator);
                mesh.asset = MeshAsset;
                StaticMeshLoadInfo info(rig.allocator);
                info.materialSlotCount = 1;
                return component.SetStaticMesh(mesh).IsOk() &&
                       info.renderSlotMaterials.TryPushBack(MaterialAsset).IsOk() &&
                       component.ApplyLoadedMeshInfo(MeshAsset, info).IsOk();
            });
        REQUIRE(applied && applied.Value());
    }

    REQUIRE(rig.scene->AttachConnection(rig.connection.Get()));
    const uint64 serial = terrain->ConnectionSerial();
    CHECK(serial != 0);
    REQUIRE(rig.world->BeginPlay());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(rig.scene->LivePrimitives() == LateConnectionComponents);
    rig.connection->Commit(true);

    REQUIRE(rig.scene->AttachConnection(nullptr));
    CHECK(terrain->ConnectionSerial() == 0);
    REQUIRE(rig.scene->AttachConnection(rig.connection.Get()));
    CHECK(terrain->ConnectionSerial() != 0 && terrain->ConnectionSerial() != serial);
}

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

    const SceneMaterialRef first[1] = {SceneMaterialRef(MaterialAsset)};
    auto component =
        terrain->AddComponent(ObjectHandle{}, TerrainValues(oldTexture.Value(), 0.0), first);
    REQUIRE(component.IsOk());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.terrainAdds.Size() == 1);
    rig.connection->Commit(true);

    // 새 heightmap·새 머티리얼(Loading)로 교체하고 옛 텍스처를 지운다: 교체가 아직 가지 않아
    // 회수하지 않는다.
    const SceneMaterialRef second[1] = {SceneMaterialRef(SecondTerrainMaterial)};
    REQUIRE(terrain->UpdateComponent(component.Value(), TerrainValues(newTexture.Value(), 0.0),
                                     second));
    terrain->RemoveTexture(oldTexture.Value());
    const uint64 retires = LaneRetires(rig);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.terrainUpdates.IsEmpty());
    rig.connection->Commit(true);
    CHECK(LaneRetires(rig) == retires);

    REQUIRE(terrain->UpdateComponent(component.Value(), TerrainValues(newTexture.Value(), 0.0),
                                     second));
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    const FakeResources::Entry* waiting = rig.resources.Find(SecondTerrainMaterial);
    REQUIRE(waiting != nullptr);
    CHECK((waiting->users == waiting->unmeasuredUsers + 1 && waiting->releases == 0));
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

// custom primitive data(Renderer 58.7절): 처음 값은 추가에 실리고, 바뀐 값은 값 교체 없이 따로
// 간다. 여러 번 바꿔도 갱신 하나이고 거부되면 다시 간다. 추가를 보내기 전에 바꾸면 추가에 실린다.
TEST(WorldIntegration_RenderSceneTerrainCustomPrimitiveData) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    RenderTerrainScene* terrain = rig.world->GetRenderTerrainScene();
    REQUIRE(terrain != nullptr);
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    const uint8 pixels[TextureBytes] = {};
    auto texture = terrain->AddTexture({TextureSize, TextureSize, TextureMips}, pixels);
    REQUIRE(texture);
    const SceneMaterialRef materials[1] = {SceneMaterialRef(MaterialAsset)};
    const float initial[] = {1.0f};
    const float beforeSend[] = {2.0f, 3.0f};
    render::TerrainRenderDesc values = TerrainValues(texture.Value(), 0.0);
    values.customPrimitiveData = initial;
    auto component = terrain->AddComponent(ObjectHandle{}, values, materials);
    REQUIRE(component);
    REQUIRE(terrain->SetCustomPrimitiveData(component.Value(), beforeSend));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.terrainAdds.Size() == 1);
    CHECK(frame.packets[0].changes.terrainCustomPrimitiveDataUpdates.IsEmpty());
    const render::RenderTerrainId id = frame.packets[0].changes.terrainAdds[0].id;
    const Span<const float> added =
        frame.packets[0].changes.terrainAdds[0].desc.customPrimitiveData;
    REQUIRE(added.Size() == 2);
    CHECK(added[0] == 2.0f && added[1] == 3.0f);
    rig.connection->Commit(true);

    const float last[] = {5.0f};
    REQUIRE(terrain->SetCustomPrimitiveData(component.Value(), initial) &&
            terrain->SetCustomPrimitiveData(component.Value(), last));
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(rig.Frame(frame));
        const render::SceneChangeList& changes = frame.packets[0].changes;
        CHECK(changes.terrainUpdates.IsEmpty() && changes.terrainAdds.IsEmpty());
        REQUIRE(changes.terrainCustomPrimitiveDataUpdates.Size() == 1);
        const render::RenderTerrainCustomPrimitiveDataUpdate& update =
            changes.terrainCustomPrimitiveDataUpdates[0];
        REQUIRE(update.id == id && update.values.Size() == 1);
        CHECK(update.values[0] == 5.0f);
        rig.connection->Commit(round == 1);
    }

    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.terrainCustomPrimitiveDataUpdates.IsEmpty());
    rig.connection->Commit(true);

    // 비운 값도 간다.
    REQUIRE(terrain->SetCustomPrimitiveData(component.Value(), {}));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.terrainCustomPrimitiveDataUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.terrainCustomPrimitiveDataUpdates[0].values.IsEmpty());
    rig.connection->Commit(true);

    // 보내지 못한 값은 뺀 component와 함께 사라진다.
    REQUIRE(terrain->SetCustomPrimitiveData(component.Value(), last));
    terrain->RemoveComponent(component.Value());
    const Result<void> gone = terrain->SetCustomPrimitiveData(component.Value(), last);
    CHECK(!gone && gone.Error() == ErrorCode::StaleHandle);
    terrain->RemoveTexture(texture.Value());
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.terrainCustomPrimitiveDataUpdates.IsEmpty());
    rig.connection->Commit(true);
}

// 선택 표시와 picking(Renderer 45.2.13절 TNR1e): 표시는 추가의 editorFlags에 실리고, 표시만 바뀌면
// terrainEditorFlagUpdates로 간다(값 교체 없음 — 거부되면 다시). 지형 id는 받아들여진 뒤에만 그
// component로 돌아가고, null로 넣은 지형은 표시도 찾기도 없다.
TEST(WorldIntegration_RenderSceneTerrainEditorSelection) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    RenderTerrainScene* terrain = rig.world->GetRenderTerrainScene();
    REQUIRE(terrain != nullptr);
    ObjectHandle actor;
    const ObjectHandle first = rig.AddMesh(actor);
    REQUIRE(!first.IsNull());
    auto added = rig.world->AddComponent<StaticMeshComponent>(actor);
    REQUIRE(added);
    const ObjectHandle second = added.Value();
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    const uint8 pixels[TextureBytes] = {};
    auto texture = terrain->AddTexture({TextureSize, TextureSize, TextureMips}, pixels);
    REQUIRE(texture);
    const SceneMaterialRef materials[1] = {SceneMaterialRef(MaterialAsset)};
    rig.scene->SetEditorSelection(first, EditorSelectionMark::Selected);
    render::TerrainRenderDesc values = TerrainValues(texture.Value(), 0.0);
    // 공급자가 넣은 표시는 무시한다.
    values.editorFlags = render::RenderInstanceEditorSubdued;
    auto a = terrain->AddComponent(first, values, materials);
    auto b = terrain->AddComponent(second, TerrainValues(texture.Value(), 300.0), materials);
    auto unowned =
        terrain->AddComponent(ObjectHandle{}, TerrainValues(texture.Value(), 600.0), materials);
    REQUIRE((a && b && unowned));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const Span<const render::RenderTerrainAdd> adds = frame.packets[0].changes.terrainAdds;
    REQUIRE(adds.Size() == 3);
    const render::RenderTerrainId ids[3] = {adds[0].id, adds[1].id, adds[2].id};
    CHECK((adds[0].desc.editorFlags & ~render::RenderInstanceEditorOutlineMask) ==
          render::RenderInstanceEditorSelected);
    CHECK(adds[1].desc.editorFlags == 0 && adds[2].desc.editorFlags == 0);
    const uint32 firstFlags = adds[0].desc.editorFlags;
    CHECK(!rig.scene->FindTerrainComponent(ids[0]).HasValue());
    rig.connection->Commit(true);
    REQUIRE((rig.scene->FindTerrainComponent(ids[0]).HasValue() &&
             rig.scene->FindTerrainComponent(ids[1]).HasValue()));
    CHECK(rig.scene->FindTerrainComponent(ids[0]).Value() == first);
    CHECK(rig.scene->FindTerrainComponent(ids[1]).Value() == second);
    CHECK(!rig.scene->FindTerrainComponent(ids[2]).HasValue());
    CHECK(!rig.scene->FindTerrainComponent(render::RenderTerrainId{}).HasValue());
    CHECK(!rig.scene
               ->FindTerrainComponent(render::RenderTerrainId{
                   SlotHandle{ids[0].slot.index, ids[0].slot.generation + 1}})
               .HasValue());

    // 같은 Actor의 두 component는 같은 묶음 번호다. 값 교체는 없다. 거부된 packet은 다시 싣는다.
    rig.scene->SetEditorSelection(second, EditorSelectionMark::Selected);
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(rig.Frame(frame));
        const render::SceneChangeList& changes = frame.packets[0].changes;
        CHECK(changes.terrainUpdates.IsEmpty() && changes.terrainAdds.IsEmpty());
        REQUIRE(changes.terrainEditorFlagUpdates.Size() == 1);
        CHECK(changes.terrainEditorFlagUpdates[0].id == ids[1]);
        CHECK(changes.terrainEditorFlagUpdates[0].editorFlags == firstFlags);
        rig.connection->Commit(round == 1);
    }

    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.terrainEditorFlagUpdates.IsEmpty());
    rig.connection->Commit(true);

    // 직접 고른 component는 자기 묶음이고 나머지는 하위 선택이다. 값 교체와 함께여도 표시를 싣는다.
    rig.scene->SetEditorSelection(first, EditorSelectionMark::Subdued);
    rig.scene->SetEditorSelection(second, EditorSelectionMark::SelectedComponent);
    REQUIRE(terrain->UpdateComponent(b.Value(), TerrainValues(texture.Value(), 310.0), materials));
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& mixed = frame.packets[0].changes;
    REQUIRE((mixed.terrainEditorFlagUpdates.Size() == 2 && mixed.terrainUpdates.Size() == 1));
    const uint32 subdued = mixed.terrainEditorFlagUpdates[0].editorFlags;
    const uint32 direct = mixed.terrainEditorFlagUpdates[1].editorFlags;
    CHECK((subdued & render::RenderInstanceEditorSubdued) != 0);
    CHECK((direct & render::RenderInstanceEditorSubdued) == 0 &&
          (direct & render::RenderInstanceEditorSelected) != 0);
    CHECK((subdued & render::RenderInstanceEditorOutlineMask) !=
          (direct & render::RenderInstanceEditorOutlineMask));
    CHECK(mixed.terrainUpdates[0].id == ids[1] &&
          mixed.terrainUpdates[0].desc.editorFlags == direct);
    rig.connection->Commit(true);

    // 표시를 끄면 0이고, 뺀 component의 id는 더 찾지 못한다.
    rig.scene->SetEditorSelection(first, EditorSelectionMark::None);
    terrain->RemoveComponent(b.Value());
    CHECK(!rig.scene->FindTerrainComponent(ids[1]).HasValue());
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.terrainEditorFlagUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.terrainEditorFlagUpdates[0].id == ids[0] &&
          frame.packets[0].changes.terrainEditorFlagUpdates[0].editorFlags == 0);
    rig.connection->Commit(true);
    terrain->RemoveComponent(a.Value());
    terrain->RemoveComponent(unowned.Value());
    terrain->RemoveTexture(texture.Value());
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
}

} // namespace rocks::test
