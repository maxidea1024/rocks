#include "RuntimeMaterialTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Optional.h>
#include <RenderData/RenderTerrainDesc.h>
#include <TestSupport/Test.h>
#include <World/Terrain/RenderTerrainScene.h>

// 장면 연결의 런타임 머티리얼 시험이다(Docs/Design/Terrain 14.4.1절 TNR1c1): 추가, 값 교체 packet,
// 거부, 늦게 붙은 연결과 다시 붙이기.
using namespace rocks;
using namespace rocks::test::render_scene_test_support;
using namespace rocks::test::runtime_material_test_support;

// 추가 뒤 값이 바뀌면 다시 추가하지 않고 값 교체만 싣는다. 거부되면 다음 packet에 다시 싣고, 제거가
// 끝나면 자원을 모두 돌려준다.
TEST(WorldIntegration_RenderSceneRuntimeMaterialUpdates) {
    SceneRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Begin());
    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    auto made = store.Create(ParentAsset);
    auto twin = store.Create(ParentAsset);
    REQUIRE((made && twin));
    REQUIRE(store.SetScalar(made.Value(), parent.Named("Wetness"), 0.5f));
    auto used = rig.connection->UseMaterial(made.Value());
    auto usedTwin = rig.connection->UseMaterial(twin.Value());
    auto usedParent = rig.connection->UseMaterial(ParentAsset);
    REQUIRE((used && usedTwin && usedParent));
    // 부모와 두 런타임 머티리얼은 서로 다른 렌더 머티리얼이다.
    CHECK(!(used.Value() == usedTwin.Value()) && !(used.Value() == usedParent.Value()));

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::RenderMaterialAdd* add = FindAdd(frame, used.Value());
    REQUIRE((add != nullptr && FindAdd(frame, usedTwin.Value()) != nullptr));
    CHECK(add->desc.parameters[WetnessParameter].defaults[0] == 0.5);
    CHECK(frame.packets[0].changes.materialUpdates.IsEmpty());
    rig.connection->Commit(true);

    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialUpdates.IsEmpty() &&
          frame.packets[0].changes.materialAdds.IsEmpty());
    rig.connection->Commit(true);

    REQUIRE(store.SetScalar(made.Value(), parent.Named("Wetness"), 0.75f));
    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Frame(frame));
        const auto updates = frame.packets[0].changes.materialUpdates;
        REQUIRE(updates.Size() == 1);
        CHECK(updates[0].id == used.Value());
        CHECK(updates[0].parameters[WetnessParameter].defaults[0] == 0.75);
        CHECK(updates[0].textures.Size() == ParentTextureCount + 2);
        CHECK(frame.packets[0].changes.materialAdds.IsEmpty());
        rig.connection->Commit(accepted);
    }

    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialUpdates.IsEmpty());
    rig.connection->Commit(true);

    rig.connection->UnuseMaterial(made.Value());
    rig.connection->UnuseMaterial(twin.Value());
    rig.connection->UnuseMaterial(ParentAsset);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialRemoves.Size() == 3);
    CHECK(rig.resources.Find(ParentAsset)->users == 3);
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
    rig.connection->Update();
    CHECK(rig.resources.Find(ParentAsset)->users == 0);
    CHECK(rig.connection->RuntimeMaterials().Count() == 0);
}

// 삽입 텍스처의 사각형을 올리면 그 텍스처를 보이는 런타임 머티리얼만 값 교체로 다시 실린다. 값은
// 그대로이고 내용의 번호만 오른다.
TEST(WorldIntegration_RenderSceneRuntimeMaterialTextureContent) {
    SceneRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Begin());
    RenderTerrainScene* terrain = rig.world->GetRenderTerrainScene();
    REQUIRE(terrain != nullptr);
    constexpr uint32 side = 2;
    constexpr usize texelBytes = 4;
    uint8 pixels[side * side * texelBytes] = {};
    auto weights = terrain->AddTexture(render::TerrainTextureDesc{side, side, 1}, pixels);
    REQUIRE((weights && !weights.Value().IsNull()));

    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    auto reader = store.Create(ParentAsset);
    auto other = store.Create(ParentAsset);
    REQUIRE((reader && other));
    const Optional<render::RenderHandle> handle = rig.scene->FindTerrainTexture(weights.Value());
    REQUIRE(handle.HasValue());
    REQUIRE(store.SetTexture(
        reader.Value(), parent.Named("Weights"),
        RuntimeMaterialTexture(*handle, rig.scene->TerrainTextureExtent(weights.Value()))));
    auto usedReader = rig.connection->UseMaterial(reader.Value());
    auto usedOther = rig.connection->UseMaterial(other.Value());
    REQUIRE((usedReader && usedOther));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::RenderMaterialAdd* add = FindAdd(frame, usedReader.Value());
    REQUIRE(add != nullptr);
    const uint64 content = add->desc.textureContentRevision;
    rig.connection->Commit(true);

    REQUIRE(terrain->UpdateTextureRegion(weights.Value(), 0, 0, 0, 1, 1,
                                         Span<const uint8>(pixels, texelBytes)));
    REQUIRE(rig.Frame(frame));
    const auto updates = frame.packets[0].changes.materialUpdates;
    REQUIRE(updates.Size() == 1);
    CHECK(updates[0].id == usedReader.Value());
    CHECK(updates[0].textureContentRevision == content + 1);
    rig.connection->Commit(true);

    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialUpdates.IsEmpty());
    rig.connection->Commit(true);
}

// 값은 연결보다 먼저 정할 수 있고, 연결을 떼었다 다시 붙여도 남는다. 다른 World의 번호는 받지
// 않는다.
TEST(WorldIntegration_RenderSceneRuntimeMaterialReattach) {
    SceneRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Begin());
    REQUIRE(rig.scene->AttachConnection(nullptr));
    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    auto made = store.Create(ParentAsset);
    REQUIRE(made);
    REQUIRE(store.SetScalar(made.Value(), parent.Named("Wetness"), 0.5f));
    auto detached = rig.connection->UseMaterial(made.Value());
    REQUIRE(!detached);
    CHECK(detached.Error() == ErrorCode::NotFound);

    REQUIRE(rig.scene->AttachConnection(rig.connection.Get()));
    RuntimeMaterialStore foreign(rig.allocator);
    auto other = foreign.Create(ParentAsset);
    REQUIRE(other);
    CHECK(!rig.connection->UseMaterial(other.Value()));

    render::RenderMaterialId previous;
    for (int32 round = 0; round < 2; ++round) {
        auto used = rig.connection->UseMaterial(made.Value());
        REQUIRE(used);
        // 앞 사용이 아직 놓이는 중이어도 새 렌더 머티리얼로 다시 추가한다.
        CHECK(!(used.Value() == previous));
        previous = used.Value();
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        const render::RenderMaterialAdd* add = FindAdd(frame, used.Value());
        REQUIRE(add != nullptr);
        CHECK(add->desc.parameters[WetnessParameter].defaults[0] == 0.5);
        rig.connection->Commit(true);
        rig.connection->UnuseMaterial(made.Value());
        REQUIRE(rig.scene->AttachConnection(nullptr));
        REQUIRE(rig.scene->AttachConnection(rig.connection.Get()));
    }

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
    rig.connection->Update();
    CHECK(rig.resources.Find(ParentAsset)->users == 0);
}

// 제거는 받아들여졌는데 lane 마커를 걸지 못하면(할당 실패) 자원과 옛 값 사본을 놓지 않는다. 다음
// Commit이 마커를 다시 걸고, 제거는 다시 싣지 않는다.
TEST(WorldIntegration_RenderSceneRuntimeMaterialMarkerRetry) {
    SceneRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Begin());
    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    const RuntimeMaterialRenderCache& cache = rig.connection->RuntimeMaterials();
    auto made = store.Create(ParentAsset);
    REQUIRE(made);
    auto used = rig.connection->UseMaterial(made.Value());
    REQUIRE(used);
    const auto commitWithoutMarker = [&]() noexcept {
        rig.laneGate.FailFromAttempt(1);
        rig.connection->Commit(true);
        CHECK(rig.laneGate.Attempts() != 0);
        rig.laneGate.DisableFailure();
    };

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(FindAdd(frame, used.Value()) != nullptr);
    rig.connection->Commit(true);

    // 옛 값 사본이다.
    REQUIRE(store.SetScalar(made.Value(), parent.Named("Wetness"), 0.5f));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.materialUpdates.Size() == 1);
    commitWithoutMarker();
    CHECK(cache.HasUnmarkedRetired());
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    CHECK(!cache.HasUnmarkedRetired());

    // 지운 머티리얼의 자원이다.
    rig.connection->UnuseMaterial(made.Value());
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.materialRemoves.Size() == 1);
    commitWithoutMarker();
    REQUIRE(rig.Settle());
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.Find(ParentAsset)->users == 1);
    CHECK(frame.packets[0].changes.materialRemoves.IsEmpty());
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.Find(ParentAsset)->users == 0);
    rig.connection->Commit(true);
    REQUIRE(store.Release(made.Value()));
}

// 부모를 고쳐 저장하면 런타임 머티리얼도 같은 id로 통째 교체된다. 거부되면 다시 싣고, 받아들여질
// 때까지 옛 판을 놓지 않는다. 그동안 바뀐 값은 교체가 싣는다.
TEST(WorldIntegration_RenderSceneRuntimeMaterialParentRefreshed) {
    SceneRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Begin());
    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    auto made = store.Create(ParentAsset);
    REQUIRE(made);
    auto used = rig.connection->UseMaterial(made.Value());
    REQUIRE(used);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);

    rig.resources.listedMaterials[0] = ParentAsset;
    REQUIRE(store.SetScalar(made.Value(), parent.Named("Wetness"), 0.75f));
    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Frame(frame));
        const auto& changes = frame.packets[0].changes;
        REQUIRE(changes.materialReplaces.Size() == 1);
        CHECK(changes.materialReplaces[0].id == used.Value());
        CHECK(changes.materialReplaces[0].desc.parameters[WetnessParameter].defaults[0] == 0.75);
        CHECK(changes.materialUpdates.IsEmpty() && changes.materialAdds.IsEmpty());
        CHECK(rig.resources.released.materials == 0);
        rig.connection->Commit(accepted);
        REQUIRE(rig.Settle());
        rig.connection->Update();
        CHECK(rig.resources.released.materials == (accepted ? 1u : 0u));
    }

    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialReplaces.IsEmpty() &&
          frame.packets[0].changes.materialUpdates.IsEmpty());
    rig.connection->Commit(true);
}
