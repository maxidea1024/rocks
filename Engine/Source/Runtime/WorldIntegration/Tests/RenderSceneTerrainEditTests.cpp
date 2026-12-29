#include "RenderSceneTestSupport.h"

#include <Base/InitializerList.h>
#include <RenderData/RenderTerrainDesc.h>
#include <TestSupport/Test.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Terrain/RenderTerrainScene.h>

// 고친 지형 텍스처가 렌더러에 가는 값의 시험이다(Docs/Design/VirtualTexture 8.3절,
// Docs/Design/Renderer 37.5s절): 가상 텍스처에 그리는 component에는 고친 정점 범위가, 구멍을 읽는
// component에는 구멍의 내용 번호가 함께 간다. 거부된 packet의 범위는 다음 packet에 다시 실린다.
namespace rocks::test::render_scene_terrain_edit_tests_file {

using namespace rocks::test::render_scene_test_support;

namespace {

constexpr uint32 EditSize = 4;
constexpr uint32 EditTexelBytes = 4;
// 4×4와 2×2와 1×1이다.
constexpr uint32 EditMips = 3;
constexpr usize EditBytes = (16 + 4 + 1) * EditTexelBytes;
constexpr render::RenderVirtualTextureId EditGround{AssetId{Guid{0x7674656469740000ull, 1}}};

// heightmap 둘, weightmap, 구멍 텍스처와 component 하나가 있는 장면이다.
struct EditScene {
    bool Begin() noexcept {
        if (!rig.Begin()) {
            return false;
        }

        terrain = rig.world->GetRenderTerrainScene();
        rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        SlotHandle* textures[] = {&heightmap, &otherHeightmap, &weightmap, &holes};
        const uint8 pixels[EditBytes] = {};
        for (SlotHandle* texture : textures) {
            auto added = terrain->AddTexture({EditSize, EditSize, EditMips}, pixels);
            if (!added) {
                return false;
            }

            *texture = added.Value();
        }

        return true;
    }

    // 렌더러에 들어간 물체와 텍스처를 모두 거둔다.
    void End() noexcept {
        for (const SlotHandle component : components) {
            if (!component.IsNull()) {
                terrain->RemoveComponent(component);
            }
        }

        const SlotHandle textures[] = {heightmap, otherHeightmap, weightmap, holes};
        for (const SlotHandle texture : textures) {
            if (!texture.IsNull()) {
                terrain->RemoveTexture(texture);
            }
        }

        CHECK(rig.Frame(frame));
        rig.connection->Commit(true);
    }

    // 구멍은 weightmap 가운데 하나다. drawsVirtualTexture가 거짓이면 가상 텍스처 목록이 빈다.
    render::TerrainRenderDesc Values(bool drawsVirtualTexture) noexcept {
        weightmaps[0] = render::RenderTextureRef{weightmap};
        weightmaps[1] = render::RenderTextureRef{holes};
        render::TerrainRenderDesc desc;
        desc.componentSizeQuads = 3;
        desc.subsectionSizeQuads = 3;
        desc.numSubsections = 1;
        desc.localBounds.extent = Vec3d(1.5, 1.5, 1.0);
        desc.localBounds.sphereRadius = 2.5;
        desc.bounds.boxExtent = Vec3d(1.5, 1.5, 1.0);
        desc.bounds.sphereRadius = 2.5;
        desc.heightmap = render::RenderTextureRef{heightmap};
        desc.heightmapScaleBias = Vec4(0.25f, 0.25f, 0.0f, 0.0f);
        // weightmap은 texel의 가운데에서 읽는다.
        desc.weightmapScaleBias = Vec4(0.25f, 0.25f, 0.125f, 0.125f);
        desc.lodToMaterial = lods;
        desc.lastLodIndex = 1;
        desc.weightmaps = weightmaps;
        desc.holeWeightmap = weightmaps[1];
        if (drawsVirtualTexture) {
            desc.virtualTexture.textures = Span<const render::RenderVirtualTextureId>(ground);
        }

        return desc;
    }

    // number번 component를 더하고 렌더러에 보낸다.
    bool Add(usize number, const render::TerrainRenderDesc& desc) noexcept {
        auto added = terrain->AddComponent(ObjectHandle{}, desc, materials);
        if (!added) {
            return false;
        }

        components[number] = added.Value();
        return true;
    }

    // 다음 packet을 만들어 받아들이거나 거부한다. 그 packet의 목록은 다음 부를 때까지 읽는다.
    const render::SceneChangeList& Next(bool accepted = true) noexcept {
        CHECK(rig.Frame(frame));
        rig.connection->Commit(accepted);
        return frame.packets[0].changes;
    }

    // 텍스처가 아직 렌더 lane에 있는지다.
    bool IsAlive(SlotHandle texture) noexcept {
        CHECK(rig.Settle());
        return rig.lane.Handles().Texture(render::RenderHandle{texture}).IsOk();
    }

    // mip의 texel 하나를 고친다.
    Result<void> Edit(SlotHandle texture, uint32 mip, uint32 x, uint32 y) noexcept {
        const uint8 texel[EditTexelBytes] = {};
        return terrain->UpdateTextureRegion(texture, mip, x, y, 1, 1, texel);
    }

    SceneRig rig;
    RenderTerrainScene* terrain = nullptr;
    RenderSceneFrame frame;
    SlotHandle heightmap{};
    SlotHandle otherHeightmap{};
    SlotHandle weightmap{};
    SlotHandle holes{};
    SlotHandle components[2]{};
    render::RenderTextureRef weightmaps[2]{};
    const render::RenderVirtualTextureId ground[1] = {EditGround};
    const uint8 lods[2] = {0, 0};
    const SceneMaterialRef materials[1] = {SceneMaterialRef(MaterialAsset)};
};

bool EditIs(const render::RenderTerrainVirtualTextureEdit& edit, IntVec2 min, IntVec2 max,
            bool movesSurface) noexcept {
    return edit.min == min && edit.max == max && edit.movesSurface == movesSurface;
}

} // namespace

// 추가는 전체를 그리므로 그 전의 편집을 싣지 않는다. 뒤의 높이 편집은 거부되면 남아 다음 편집과
// 합치고, 받아들여지면 비운다.
TEST(WorldIntegration_RenderSceneTerrainHeightEdits) {
    EditScene scene;
    REQUIRE(scene.Begin());
    REQUIRE(scene.Add(0, scene.Values(true)));
    REQUIRE(scene.Edit(scene.heightmap, 0, 3, 3));
    {
        const render::SceneChangeList& changes = scene.Next();
        REQUIRE(changes.terrainAdds.Size() == 1);
        const render::TerrainRenderDesc& desc = changes.terrainAdds[0].desc;
        CHECK(desc.virtualTextureEdit.IsEmpty() && desc.heightmapRevision == 1);
        REQUIRE(desc.virtualTexture.textures.Size() == 1);
        CHECK(desc.virtualTexture.textures[0] == EditGround);
        CHECK(desc.virtualTexture.textures.Data() != scene.ground);
    }

    REQUIRE(scene.Edit(scene.heightmap, 0, 1, 2));
    // mip 0에서 만든 낮은 mip은 범위를 넓히지 않는다.
    REQUIRE(scene.Edit(scene.heightmap, 1, 0, 1));
    REQUIRE(scene.Edit(scene.heightmap, 2, 0, 0));
    {
        const render::SceneChangeList& changes = scene.Next(false);
        REQUIRE(changes.terrainUpdates.Size() == 1);
        CHECK(EditIs(changes.terrainUpdates[0].desc.virtualTextureEdit, IntVec2(1, 2),
                     IntVec2(1, 2), true));
    }

    REQUIRE(scene.Edit(scene.heightmap, 0, 3, 0));
    {
        const render::SceneChangeList& changes = scene.Next();
        REQUIRE(changes.terrainUpdates.Size() == 1);
        CHECK(EditIs(changes.terrainUpdates[0].desc.virtualTextureEdit, IntVec2(1, 0),
                     IntVec2(3, 2), true));
    }

    REQUIRE(
        scene.terrain->UpdateComponent(scene.components[0], scene.Values(true), scene.materials));
    {
        const render::SceneChangeList& changes = scene.Next();
        REQUIRE(changes.terrainUpdates.Size() == 1);
        CHECK(changes.terrainUpdates[0].desc.virtualTextureEdit.IsEmpty());
    }

    scene.End();
}

// 값 교체는 아직 보내지 않은 편집을 지킨다. 다른 heightmap을 읽거나 가상 텍스처에서 빠지면 버린다.
TEST(WorldIntegration_RenderSceneTerrainEditsAcrossValues) {
    EditScene scene;
    REQUIRE(scene.Begin());
    REQUIRE(scene.Add(0, scene.Values(true)));
    (void)scene.Next();

    // 공급자가 넣은 편집은 읽지 않는다.
    render::TerrainRenderDesc same = scene.Values(true);
    same.virtualTextureEdit.max = IntVec2(3, 3);
    render::TerrainRenderDesc moved = scene.Values(true);
    moved.heightmap = render::RenderTextureRef{scene.otherHeightmap};
    const render::TerrainRenderDesc values[] = {same, moved, scene.Values(false)};
    const bool keeps[] = {true, false, false};
    for (usize index = 0; index < 3; ++index) {
        // 앞 단계가 바꾼 heightmap과 목록을 되돌린다.
        REQUIRE(scene.terrain->UpdateComponent(scene.components[0], scene.Values(true),
                                               scene.materials));
        (void)scene.Next();
        REQUIRE(scene.Edit(scene.heightmap, 0, 2, 1));
        REQUIRE(
            scene.terrain->UpdateComponent(scene.components[0], values[index], scene.materials));
        const render::SceneChangeList& changes = scene.Next();
        REQUIRE(changes.terrainUpdates.Size() == 1);
        const render::RenderTerrainVirtualTextureEdit& edit =
            changes.terrainUpdates[0].desc.virtualTextureEdit;
        CHECK(edit.IsEmpty() == !keeps[index]);
        CHECK(!keeps[index] || EditIs(edit, IntVec2(2, 1), IntVec2(2, 1), true));
    }

    scene.End();
}

// weight 편집은 가상 텍스처에 그리는 component만 다시 보내고 모양의 번호를 올리지 않는다. 구멍
// 편집은 구멍을 읽는 component를 모두 다시 보낸다.
TEST(WorldIntegration_RenderSceneTerrainWeightEdits) {
    EditScene scene;
    REQUIRE(scene.Begin());
    REQUIRE(scene.Add(0, scene.Values(true)));
    REQUIRE(scene.Add(1, scene.Values(false)));
    CHECK(scene.Next().terrainAdds.Size() == 2);

    REQUIRE(scene.Edit(scene.weightmap, 0, 0, 3));
    {
        const render::SceneChangeList& changes = scene.Next();
        REQUIRE(changes.terrainUpdates.Size() == 1);
        const render::TerrainRenderDesc& desc = changes.terrainUpdates[0].desc;
        CHECK(desc.virtualTexture.textures.Size() == 1);
        CHECK(EditIs(desc.virtualTextureEdit, IntVec2(0, 3), IntVec2(0, 3), false));
        CHECK(desc.heightmapRevision == 0 && desc.holeRevision == 0);
        CHECK(changes.terrainUpdates[0].onlyVirtualTextureEdit);
    }

    // 높이와 겹치면 순서와 상관없이 모양이 바뀐 교체다. 거부된 packet의 것도 그대로 남는다.
    const SlotHandle orders[2][2] = {{scene.weightmap, scene.heightmap},
                                     {scene.heightmap, scene.weightmap}};
    for (const SlotHandle(&order)[2] : orders) {
        REQUIRE(scene.Edit(order[0], 0, 1, 1));
        REQUIRE(scene.Edit(order[1], 0, 1, 1));
        for (const bool isAccepted : {false, true}) {
            const render::SceneChangeList& changes = scene.Next(isAccepted);
            REQUIRE(changes.terrainUpdates.Size() == 2);
            CHECK(!changes.terrainUpdates[0].onlyVirtualTextureEdit);
            CHECK(!changes.terrainUpdates[1].onlyVirtualTextureEdit);
        }
    }

    REQUIRE(scene.Edit(scene.holes, 0, 2, 2));
    {
        const render::SceneChangeList& changes = scene.Next();
        REQUIRE(changes.terrainUpdates.Size() == 2);
        for (const render::RenderTerrainUpdate& update : changes.terrainUpdates) {
            CHECK(update.desc.holeRevision == 1 && update.desc.heightmapRevision == 2);
            CHECK(!update.onlyVirtualTextureEdit);
            CHECK(update.desc.holeWeightmap.slot == scene.holes);
            CHECK(
                update.desc.virtualTexture.textures.IsEmpty()
                    ? update.desc.virtualTextureEdit.IsEmpty()
                    : EditIs(update.desc.virtualTextureEdit, IntVec2(2, 2), IntVec2(2, 2), false));
        }
    }

    // 값 교체는 구멍의 내용 번호를 지킨다.
    REQUIRE(
        scene.terrain->UpdateComponent(scene.components[1], scene.Values(false), scene.materials));
    {
        const render::SceneChangeList& changes = scene.Next();
        REQUIRE(changes.terrainUpdates.Size() == 1);
        CHECK(changes.terrainUpdates[0].desc.holeRevision == 1);
    }

    scene.End();
}

// 구멍 텍스처는 등록부의 것이어야 하고, 렌더러의 값이 가리키는 동안에는 지워도 회수하지 않는다.
TEST(WorldIntegration_RenderSceneTerrainHoleTexture) {
    EditScene scene;
    REQUIRE(scene.Begin());
    render::TerrainRenderDesc unknown = scene.Values(true);
    unknown.holeWeightmap = render::RenderTextureRef{SlotHandle{99, 1}};
    CHECK(scene.terrain->AddComponent(ObjectHandle{}, unknown, scene.materials).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.rig.scene->LiveTerrainComponents() == 0);
    REQUIRE(scene.Add(0, scene.Values(true)));
    (void)scene.Next();
    CHECK(scene.terrain->UpdateComponent(scene.components[0], unknown, scene.materials).Error() ==
          ErrorCode::InvalidArgument);

    // 거부된 교체는 앞 값을 남긴다.
    REQUIRE(scene.Edit(scene.holes, 0, 1, 1));
    const render::SceneChangeList& changes = scene.Next();
    REQUIRE(changes.terrainUpdates.Size() == 1);
    CHECK(changes.terrainUpdates[0].desc.holeWeightmap.slot == scene.holes);
    CHECK(changes.terrainUpdates[0].desc.holeRevision == 1);

    // 구멍을 뺀 값이 거부된 동안은 렌더러가 아직 옛 텍스처를 읽는다.
    render::TerrainRenderDesc plain = scene.Values(true);
    plain.holeWeightmap = {};
    plain.weightmaps = Span<const render::RenderTextureRef>(scene.weightmaps, 1);
    REQUIRE(scene.terrain->UpdateComponent(scene.components[0], plain, scene.materials));
    const SlotHandle removed = scene.holes;
    scene.terrain->RemoveTexture(removed);
    scene.holes = {};
    (void)scene.Next(false);
    CHECK(scene.IsAlive(removed));
    const render::SceneChangeList& accepted = scene.Next();
    REQUIRE(accepted.terrainUpdates.Size() == 1);
    CHECK(accepted.terrainUpdates[0].desc.holeWeightmap.IsNull() &&
          accepted.terrainUpdates[0].desc.holeRevision == 0);
    CHECK(!scene.IsAlive(removed));
    scene.End();
}

} // namespace rocks::test::render_scene_terrain_edit_tests_file
