#include "RenderSceneTestSupport.h"

#include <RenderData/RenderTerrainDesc.h>
#include <RenderData/TerrainEditorDisplay.h>
#include <TestSupport/Test.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/Terrain/SceneTerrainOverlay.h>

// 지형 편집 표시의 송신 시험이다(Docs/Design/Renderer 45.2.14절 TNR5): 표시는 머티리얼이 모두
// 준비되고 지형 추가가 렌더러에 간(또는 같은 packet인) 뒤에 실린다. 그때까지 앞 표시가 남고, 거부된
// packet의 표시는 다시 실리며, 준비하지 못한 머티리얼은 빠진다. 머티리얼은 표시가 바뀌면 놓는다.
namespace rocks::test {

namespace render_scene_terrain_display_tests_file {

using namespace rocks::test::render_scene_test_support;

constexpr AssetId BaseAsset{Guid{0x7465646973706c61ull, 1}};
constexpr AssetId BrushAsset{Guid{0x7465646973706c61ull, 2}};
constexpr AssetId WireAsset{Guid{0x7465646973706c61ull, 3}};
constexpr int32 HeldUsers = 2;
constexpr uint32 DisplayTextureSize = 4;
constexpr usize DisplayTextureBytes = usize{DisplayTextureSize} * DisplayTextureSize * 4;

// 그린 지형 하나다. 표시 머티리얼 셋은 시험이 상태를 정한다.
struct DisplayRig {
    bool Begin(bool terrainReady) noexcept {
        if (!rig.Begin()) {
            return false;
        }

        terrain = rig.world->GetRenderTerrainScene();
        const uint8 pixels[DisplayTextureBytes] = {};
        auto added = terrain->AddTexture({DisplayTextureSize, DisplayTextureSize, 1}, pixels);
        if (!added) {
            return false;
        }

        texture = added.Value();
        if (terrainReady) {
            rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        }

        const uint8 lods[1] = {0};
        render::TerrainRenderDesc desc;
        desc.componentSizeQuads = 3;
        desc.subsectionSizeQuads = 3;
        desc.numSubsections = 1;
        desc.localToWorld = Mat4d::Identity();
        desc.heightmap = render::RenderTextureRef{texture};
        desc.lodToMaterial = lods;
        const SceneMaterialRef materials[1] = {SceneMaterialRef(MaterialAsset)};
        auto made = terrain->AddComponent(ObjectHandle{}, desc, materials);
        if (!made) {
            return false;
        }

        component = made.Value();
        return true;
    }

    // 프레임 하나를 만들고 결과를 정한다. 실린 표시를 updates에 센다.
    bool Step(bool accepted = true) noexcept {
        RenderSceneFrame frame;
        if (!rig.Frame(frame)) {
            return false;
        }

        const render::SceneChangeList& changes = frame.packets[0].changes;
        updates = changes.terrainEditorDisplayUpdates.Size();
        adds = changes.terrainAdds.Size();
        pendingLoads = changes.pendingLoads;
        baseCount = 0;
        overlayCount = 0;
        wireframe = false;
        if (updates == 1) {
            const render::RenderTerrainEditorDisplayUpdate& update =
                changes.terrainEditorDisplayUpdates[0];
            id = update.id;
            baseCount = update.baseMaterials.Size();
            overlayCount = update.overlays.Size();
            wireframe = overlayCount != 0 && update.overlays[overlayCount - 1].wireframe;
        }

        rig.connection->Commit(accepted);
        return true;
    }

    void SetReady(AssetId asset) noexcept {
        rig.resources.Ensure(asset).state = MaterialRenderState::Ready;
    }

    // 표시가 쥔 머티리얼은 사용자가 둘이다. 텍스처 크기를 재지 않는 쓰임이라 연결이
    // MaterialUserKind::Unmeasured로 하나 더 잡는다. 놓으면 0이다.
    int32 Users(AssetId asset) const noexcept {
        const FakeResources::Entry* entry = rig.resources.Find(asset);
        return entry != nullptr ? entry->users : 0;
    }

    // 놓은 머티리얼의 제거를 싣고, 렌더 lane이 그 packet을 지난 뒤 자원을 놓게 한다. 보낼 표시가
    // 없을 때 부른다.
    bool ReleaseUnused() noexcept {
        return Step() && updates == 0 && rig.Settle() && Step();
    }

    void End() noexcept {
        terrain->RemoveComponent(component);
        terrain->RemoveTexture(texture);
        CHECK(ReleaseUnused());
        CHECK(Users(BaseAsset) == 0 && Users(BrushAsset) == 0 && Users(WireAsset) == 0);
        CHECK(rig.Settle());
    }

    SceneRig rig;
    RenderTerrainScene* terrain = nullptr;
    SlotHandle texture{};
    SlotHandle component{};
    usize updates = 0;
    usize adds = 0;
    usize baseCount = 0;
    usize overlayCount = 0;
    uint32 pendingLoads = 0;
    bool wireframe = false;
    render::RenderTerrainId id{};
};

} // namespace render_scene_terrain_display_tests_file

using namespace render_scene_terrain_display_tests_file;

// 머티리얼이 준비되면 한 번 싣고, 거부되면 다시 싣는다. 새 표시의 머티리얼을 기다리는 동안에는
// 아무것도 싣지 않아 앞 표시가 남는다. 비우면 비운 표시를 한 번 싣고 머티리얼을 놓는다.
TEST(WorldIntegration_RenderSceneTerrainEditorDisplay) {
    DisplayRig display;
    REQUIRE(display.Begin(true));
    REQUIRE(display.Step());
    REQUIRE((display.adds == 1 && display.updates == 0));

    const SceneMaterialRef base[] = {SceneMaterialRef(BaseAsset)};
    const SceneTerrainOverlay brush[] = {{SceneMaterialRef(BrushAsset)}};
    REQUIRE(display.terrain->SetEditorDisplay(display.component, base, brush));
    REQUIRE(display.Step());
    CHECK(display.updates == 0 && display.pendingLoads >= 1);
    display.SetReady(BaseAsset);
    REQUIRE(display.Step());
    CHECK(display.updates == 0);
    display.SetReady(BrushAsset);
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(display.Step(round == 1));
        CHECK(display.updates == 1 && display.baseCount == 1 && display.overlayCount == 1);
        CHECK(display.id.slot == display.component && !display.wireframe);
    }

    REQUIRE(display.Step());
    CHECK(display.updates == 0 && display.pendingLoads == 0);

    // 바꾼 표시가 갈 때까지 앞 머티리얼을 잡고 있는다.
    const SceneTerrainOverlay wire[] = {{SceneMaterialRef(WireAsset), true}};
    REQUIRE(display.terrain->SetEditorDisplay(display.component, {}, wire));
    REQUIRE(display.Step());
    CHECK(display.updates == 0 && display.Users(BaseAsset) == HeldUsers);
    display.SetReady(WireAsset);
    REQUIRE(display.Step());
    CHECK(display.updates == 1 && display.baseCount == 0 && display.wireframe);
    REQUIRE(display.ReleaseUnused());
    CHECK(display.Users(BaseAsset) == 0 && display.Users(BrushAsset) == 0 &&
          display.Users(WireAsset) == HeldUsers);

    REQUIRE(display.terrain->SetEditorDisplay(display.component, {}, {}));
    REQUIRE(display.Step());
    CHECK(display.updates == 1 && display.baseCount == 0 && display.overlayCount == 0);
    REQUIRE(display.ReleaseUnused());
    CHECK(display.updates == 0 && display.Users(WireAsset) == 0);

    // 잘못된 인자는 앞 표시를 바꾸지 않는다.
    const SceneTerrainOverlay null[] = {{}};
    CHECK(display.terrain->SetEditorDisplay(display.component, {}, null).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(display.terrain->SetEditorDisplay(SlotHandle{77, 1}, base, {}).Error() ==
          ErrorCode::StaleHandle);
    REQUIRE(display.Step());
    CHECK(display.updates == 0);
    display.End();
}

// 지형이 아직 머티리얼을 기다릴 때 준 표시는 추가와 같은 packet에 실린다.
TEST(WorldIntegration_RenderSceneTerrainEditorDisplayBeforeAdd) {
    DisplayRig display;
    REQUIRE(display.Begin(false));
    display.SetReady(BrushAsset);
    const SceneTerrainOverlay brush[] = {{SceneMaterialRef(BrushAsset)}};
    REQUIRE(display.terrain->SetEditorDisplay(display.component, {}, brush));
    REQUIRE(display.Step());
    CHECK(display.adds == 0 && display.updates == 0);
    display.SetReady(MaterialAsset);
    REQUIRE(display.Step(false));
    CHECK(display.adds == 1 && display.updates == 1);
    REQUIRE(display.Step());
    CHECK(display.adds == 1 && display.updates == 1 && display.overlayCount == 1);
    // 표시를 가진 채 빼면 End가 머티리얼을 놓았는지 본다.
    display.End();
}

// 준비하지 못한 머티리얼은 표시에서 빠지고 나머지는 보인다. 모두 실패하면 앞 표시를 지운다.
TEST(WorldIntegration_RenderSceneTerrainEditorDisplayFailedMaterials) {
    DisplayRig display;
    REQUIRE(display.Begin(true));
    display.SetReady(WireAsset);
    display.rig.resources.Ensure(BaseAsset).state = MaterialRenderState::Failed;
    display.rig.resources.Ensure(BrushAsset).state = MaterialRenderState::Failed;
    REQUIRE(display.Step());
    const SceneMaterialRef base[] = {SceneMaterialRef(BaseAsset)};
    const SceneTerrainOverlay mixed[] = {{SceneMaterialRef(BrushAsset)},
                                         {SceneMaterialRef(WireAsset), true}};
    REQUIRE(display.terrain->SetEditorDisplay(display.component, base, mixed));
    REQUIRE(display.Step());
    CHECK(display.updates == 1 && display.baseCount == 0 && display.overlayCount == 1 &&
          display.wireframe);

    const SceneTerrainOverlay failed[] = {{SceneMaterialRef(BrushAsset)}};
    REQUIRE(display.terrain->SetEditorDisplay(display.component, {}, failed));
    REQUIRE(display.Step());
    CHECK(display.updates == 1 && display.overlayCount == 0);

    // LOD별 바탕은 하나만 실패해도 모두 뺀다. 남기면 뒤의 LOD 번호가 밀린다.
    const SceneMaterialRef perLod[] = {SceneMaterialRef(WireAsset), SceneMaterialRef(BaseAsset),
                                       SceneMaterialRef(WireAsset)};
    const SceneTerrainOverlay wire[] = {{SceneMaterialRef(WireAsset), true}};
    REQUIRE(display.terrain->SetEditorDisplay(display.component, perLod, wire));
    REQUIRE(display.Step());
    CHECK(display.updates == 1 && display.baseCount == 0 && display.overlayCount == 1);
    REQUIRE(display.ReleaseUnused());
    CHECK(display.Users(BaseAsset) == 0 && display.Users(WireAsset) == HeldUsers);
    display.End();
}

} // namespace rocks::test
