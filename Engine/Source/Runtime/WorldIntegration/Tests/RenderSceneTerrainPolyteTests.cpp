#include "RenderSceneTestSupport.h"

#include <Base/InitializerList.h>
#include <RenderData/RenderTerrainDesc.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>

// 지형 component와 그 묶음의 Polyte 메시를 잇는 시험이다(Docs/Design/Terrain 16.7절). 메시의 장면
// 인스턴스가 렌더러에 있거나 이번 packet에 실릴 때만 그 id가 가고, 인스턴스가 바뀌면 추가와 제거가
// 든 packet에 새 id가 함께 간다.
namespace rocks::test {

namespace render_scene_terrain_polyte_tests_file {

using namespace rocks::test::render_scene_test_support;

constexpr AssetId LateMaterial{Guid{0x5254504C00000000ull, 1}};
constexpr uint32 PolyteTextureSize = 4;

// 메시 하나와 component 둘이다. first만 메시에 잇는다.
struct LinkRig : SceneRig {
    bool Start(MaterialRenderState meshMaterial) noexcept {
        if (!Begin() || !Prime(*this)) {
            return false;
        }

        terrain = world->GetRenderTerrainScene();
        resources.Ensure(MaterialAsset).state = meshMaterial;
        resources.Ensure(LateMaterial).state = MaterialRenderState::Loading;
        mesh = AddMesh(actor);
        return !mesh.IsNull() && AddTerrain() && terrain->SetPolyteMesh(first, mesh).IsOk();
    }

    // heightmap과 component 둘이다. 메시에는 잇지 않는다.
    bool AddTerrain() noexcept {
        const uint8 pixels[PolyteTextureSize * PolyteTextureSize * 4] = {};
        auto added = terrain->AddTexture({PolyteTextureSize, PolyteTextureSize, 1}, pixels);
        if (!added) {
            return false;
        }

        texture = added.Value();
        return Add(first) && Add(second);
    }

    render::TerrainRenderDesc Values() const noexcept {
        static const uint8 lods[1] = {0};
        render::TerrainRenderDesc desc;
        desc.componentSizeQuads = 3;
        desc.subsectionSizeQuads = 3;
        desc.numSubsections = 1;
        desc.heightmap = render::RenderTextureRef{texture};
        desc.lodToMaterial = lods;
        return desc;
    }

    bool Add(SlotHandle& out) noexcept {
        const SceneMaterialRef materials[] = {SceneMaterialRef{}};
        auto added = terrain->AddComponent(ObjectHandle{}, Values(), materials);
        if (!added) {
            return false;
        }

        out = added.Value();
        return true;
    }

    // 렌더 상태를 다시 만든다. 다음 packet이 인스턴스를 바꾼다.
    bool Reload() noexcept {
        return IsTrue(
            world->With<StaticMeshComponent>(mesh, [&](StaticMeshComponent& component) noexcept {
                StaticMeshLoadInfo info(allocator);
                info.materialSlotCount = 1;
                info.renderLodCount = MeshLodCount;
                return info.renderSlotMaterials.TryPushBack(MaterialAsset).IsOk() &&
                       component.ApplyLoadedMeshInfo(MeshAsset, info).IsOk();
            }));
    }

    const render::SceneChangeList& Changes() const noexcept {
        return frame.packets[0].changes;
    }

    // 이번 packet이 first의 메시만 instance로 바꾸는가다.
    bool Links(render::RenderInstanceId instance) const noexcept {
        const auto updates = Changes().terrainPolyteUpdates;
        return updates.Size() == 1 && updates[0].id == render::RenderTerrainId{first} &&
               updates[0].instance == instance;
    }

    // 다음 packet이 메시를 다시 보내지 않는가다.
    bool Settled() noexcept {
        if (!Frame(frame)) {
            return false;
        }

        const bool quiet = Changes().terrainPolyteUpdates.IsEmpty() &&
                           Changes().terrainUpdates.IsEmpty() && Changes().adds.IsEmpty();
        connection->Commit(true);
        return quiet;
    }

    RenderTerrainScene* terrain = nullptr;
    ObjectHandle actor;
    ObjectHandle mesh;
    SlotHandle texture;
    SlotHandle first;
    SlotHandle second;
    RenderSceneFrame frame;
};

} // namespace render_scene_terrain_polyte_tests_file

using namespace render_scene_terrain_polyte_tests_file;

// 메시와 지형이 한 packet에 추가되면 지형의 추가에 id가 있다. 거부된 packet은 그대로 다시 간다.
TEST(WorldIntegration_TerrainPolyteLinkInOneAdd) {
    LinkRig rig;
    REQUIRE(rig.Start(MaterialRenderState::Ready));
    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Frame(rig.frame));
        REQUIRE(rig.Changes().adds.Size() == 1 && rig.Changes().terrainAdds.Size() == 2);
        for (const render::RenderTerrainAdd& add : rig.Changes().terrainAdds) {
            const bool isLinked = add.id == render::RenderTerrainId{rig.first};
            CHECK(add.desc.polyteInstance ==
                  (isLinked ? rig.Changes().adds[0].id : render::RenderInstanceId{}));
        }

        CHECK(rig.Changes().terrainPolyteUpdates.IsEmpty());
        rig.connection->Commit(accepted);
    }

    CHECK(rig.Settled());
}

// 메시가 늦으면 null로 추가하고, 메시의 추가와 같은 packet에 그 component의 메시만 바꾼다.
TEST(WorldIntegration_TerrainPolyteLinkWaitsForTheMesh) {
    LinkRig rig;
    REQUIRE(rig.Start(MaterialRenderState::Loading));
    REQUIRE(rig.Frame(rig.frame));
    REQUIRE(rig.Changes().adds.IsEmpty() && rig.Changes().terrainAdds.Size() == 2);
    CHECK(rig.Changes().terrainAdds[0].desc.polyteInstance.IsNull() &&
          rig.Changes().terrainAdds[1].desc.polyteInstance.IsNull());
    rig.connection->Commit(true);
    CHECK(rig.Settled());

    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Frame(rig.frame));
        REQUIRE(rig.Changes().adds.Size() == 1);
        CHECK(rig.Links(rig.Changes().adds[0].id) && rig.Changes().terrainUpdates.IsEmpty());
        rig.connection->Commit(accepted);
    }

    CHECK(rig.Settled());
}

// 메시의 인스턴스가 바뀌는 packet에 새 id가 함께 간다. component가 새 머티리얼을 기다려도 그렇다.
TEST(WorldIntegration_TerrainPolyteLinkFollowsReplacedInstances) {
    LinkRig rig;
    REQUIRE(rig.Start(MaterialRenderState::Ready) && rig.Frame(rig.frame));
    REQUIRE(rig.Changes().adds.Size() == 1);
    const render::RenderInstanceId old = rig.Changes().adds[0].id;
    rig.connection->Commit(true);

    const SceneMaterialRef late[] = {SceneMaterialRef(LateMaterial)};
    REQUIRE(rig.terrain->UpdateComponent(rig.first, rig.Values(), late) && rig.Reload());
    render::RenderInstanceId next;
    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Frame(rig.frame));
        REQUIRE(rig.Changes().removes.Size() == 1 && rig.Changes().adds.Size() == 1);
        next = rig.Changes().adds[0].id;
        CHECK(rig.Changes().removes[0] == old && !(next == old));
        CHECK(rig.Links(next) && rig.Changes().terrainUpdates.IsEmpty());
        rig.connection->Commit(accepted);
    }

    CHECK(rig.Settled());
    // 늦게 온 머티리얼의 값 교체에도 지금 id가 있다.
    rig.resources.Ensure(LateMaterial).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(rig.frame));
    REQUIRE(rig.Changes().terrainUpdates.Size() == 1);
    CHECK(rig.Changes().terrainUpdates[0].desc.polyteInstance == next);
    CHECK(rig.Changes().terrainPolyteUpdates.IsEmpty());
    rig.connection->Commit(true);
}

// 새 인스턴스가 기다리는 동안에는 앞 인스턴스의 id가 남는다.
TEST(WorldIntegration_TerrainPolyteLinkKeepsTheDrawnInstance) {
    LinkRig rig;
    REQUIRE(rig.Start(MaterialRenderState::Ready) && rig.Frame(rig.frame));
    rig.connection->Commit(true);
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Loading;
    REQUIRE(rig.Reload());
    CHECK(rig.Settled() && rig.Settled());
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(rig.frame));
    REQUIRE(rig.Changes().adds.Size() == 1);
    CHECK(rig.Links(rig.Changes().adds[0].id));
    rig.connection->Commit(true);
}

// 끊거나 메시를 지우면 heightmap으로 돌아온다. 모르는 component는 거부하고, 지운 component는 메시를
// 놓는다.
TEST(WorldIntegration_TerrainPolyteLinkBreaks) {
    LinkRig rig;
    REQUIRE(rig.Start(MaterialRenderState::Ready) && rig.Frame(rig.frame));
    REQUIRE(rig.Changes().adds.Size() == 1);
    const render::RenderInstanceId instance = rig.Changes().adds[0].id;
    rig.connection->Commit(true);
    REQUIRE(rig.terrain->SetPolyteMesh(rig.first, ObjectHandle{}));
    REQUIRE(rig.Frame(rig.frame));
    CHECK(rig.Links(render::RenderInstanceId{}));
    rig.connection->Commit(true);
    REQUIRE(rig.terrain->SetPolyteMesh(rig.first, rig.mesh) && rig.Frame(rig.frame));
    CHECK(rig.Links(instance));
    rig.connection->Commit(true);

    const SlotHandle removed = rig.first;
    rig.terrain->RemoveComponent(removed);
    CHECK(rig.terrain->SetPolyteMesh(removed, rig.mesh).Error() == ErrorCode::StaleHandle);
    // 같은 자리의 새 component는 살아 있는 앞 메시를 물려받지 않는다.
    REQUIRE(rig.Add(rig.first) && rig.first.index == removed.index && rig.Frame(rig.frame));
    REQUIRE(rig.Changes().terrainAdds.Size() == 1);
    CHECK(rig.Changes().terrainAdds[0].desc.polyteInstance.IsNull());
    rig.connection->Commit(true);
    REQUIRE(rig.terrain->SetPolyteMesh(rig.first, rig.mesh) && rig.Frame(rig.frame));
    CHECK(rig.Links(instance));
    rig.connection->Commit(true);

    REQUIRE(rig.world->DestroyActor(rig.actor));
    REQUIRE(rig.Frame(rig.frame));
    CHECK(rig.Links(render::RenderInstanceId{}));
    rig.connection->Commit(true);
    CHECK(rig.Settled());
}

// 렌더 연결을 떼면 이은 것도 사라진다. 다시 붙인 뒤에 새로 넣은 component는 다시 이어야 한다.
TEST(WorldIntegration_TerrainPolyteLinkForgetsTheConnection) {
    LinkRig rig;
    REQUIRE(rig.Start(MaterialRenderState::Ready) && rig.Frame(rig.frame));
    rig.connection->Commit(true);
    REQUIRE(rig.scene->AttachConnection(nullptr));
    REQUIRE(rig.scene->AttachConnection(rig.connection.Get()));
    REQUIRE(rig.AddTerrain() && rig.Frame(rig.frame));
    REQUIRE(rig.Changes().adds.Size() == 1 && rig.Changes().terrainAdds.Size() == 2);
    const render::RenderInstanceId instance = rig.Changes().adds[0].id;
    for (const render::RenderTerrainAdd& add : rig.Changes().terrainAdds) {
        CHECK(add.desc.polyteInstance.IsNull());
    }

    rig.connection->Commit(true);
    REQUIRE(rig.terrain->SetPolyteMesh(rig.first, rig.mesh) && rig.Frame(rig.frame));
    CHECK(rig.Links(instance));
    rig.connection->Commit(true);
    CHECK(rig.Settled());
}

// 머티리얼을 준비하지 못한 메시는 잇지 않는다: 렌더러에는 머티리얼이 없는 섹션과 같아 보인다.
TEST(WorldIntegration_TerrainPolyteLinkRefusesFailedMaterials) {
    LinkRig rig;
    REQUIRE(rig.Start(MaterialRenderState::Failed) && rig.Frame(rig.frame));
    REQUIRE(rig.Changes().adds.Size() == 1 && rig.Changes().terrainAdds.Size() == 2);
    CHECK(rig.Changes().terrainAdds[0].desc.polyteInstance.IsNull() &&
          rig.Changes().terrainAdds[1].desc.polyteInstance.IsNull());
    rig.connection->Commit(true);

    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Reload() && rig.Frame(rig.frame));
    REQUIRE(rig.Changes().adds.Size() == 1);
    CHECK(rig.Links(rig.Changes().adds[0].id));
    rig.connection->Commit(true);
}

// 할당에 실패하면 앞 메시가 남는다. 쓰는 component가 없는 메시는 찾지 않는다.
TEST(WorldIntegration_TerrainPolyteLinksCountUsers) {
    SystemAllocator system;
    NFailAllocator allocator(system);
    TerrainPolyteLinks links(allocator);
    const ObjectHandle meshes[] = {ObjectHandle{1, 1, 1}, ObjectHandle{1, 2, 1}};
    TerrainPolyteLink first;
    TerrainPolyteLink second;
    allocator.FailOnAttempt(1);
    CHECK(links.Set(first, meshes[0]).Error() == ErrorCode::OutOfMemory);
    allocator.DisableFailure();
    CHECK(first.mesh.IsNull() && !links.HasChanges());
    REQUIRE(links.Set(first, meshes[0]) && links.Set(second, meshes[0]));

    uint32 lookups = 0;
    const auto resolve = [&]() noexcept {
        lookups = 0;
        links.Resolve([&](ObjectHandle) noexcept {
            ++lookups;
            return render::RenderInstanceId{SlotHandle{7, 1}};
        });
    };
    resolve();
    CHECK(lookups == 1 && links.HasChanges());
    CHECK(links.InstanceOf(first).slot.index == 7 && links.InstanceOf(second).slot.index == 7);
    links.Commit(false);
    CHECK(links.HasChanges());
    // packet을 만들지 않은 프레임의 Commit은 변경을 지우지 않는다.
    links.Commit(true);
    CHECK(links.HasChanges());
    resolve();
    links.Commit(true);
    CHECK(!links.HasChanges());
    resolve();
    CHECK(!links.HasChanges());

    links.Remove(first);
    CHECK(links.InstanceOf(first).IsNull() && !links.InstanceOf(second).IsNull());
    REQUIRE(links.Set(second, meshes[1]));
    resolve();
    CHECK(lookups == 1 && links.HasChanges());
    links.Remove(second);
    resolve();
    CHECK(lookups == 0);
}

} // namespace rocks::test
