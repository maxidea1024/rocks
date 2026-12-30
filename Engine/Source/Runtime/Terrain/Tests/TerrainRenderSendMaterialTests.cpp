// 지형 component의 조합 머티리얼 instance와 weightmap 송신 시험이다(Docs/Design/Terrain 14.7.2절
// TN5e2): 부모와 값, 다시 쓰기, 바꾸는 순서, 실패 되돌리기, 수명, LOD별 머티리얼, 얻지 못한 조합.
#include <AssetRuntime/DerivedAsset.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Terrain/Render/TerrainMaterialCombinationText.h>
#include <Terrain/Render/TerrainPerLodMaterial.h>
#include <Terrain/Render/TerrainWeightmaps.h>
#include <Terrain/Render/TerrainWeightmapsAssignment.h>
#include <Terrain/TerrainEngineAssetIds.h>

#include "TerrainRenderSendTestSupport.h"

namespace rocks::test::terrain_render_send_material_tests_file {

using namespace rocks::test::terrain_render_send;

namespace {

constexpr uint64 PaintGuidHigh = 0x73656e647061696eull;
constexpr AssetId PaintGround{Guid{PaintGuidHigh, 1}};
constexpr AssetId PaintFar{Guid{PaintGuidHigh, 2}};
constexpr AssetId PaintGrass{Guid{PaintGuidHigh, 10}};
constexpr AssetId PaintRock{Guid{PaintGuidHigh, 11}};
constexpr float PaintTolerance = 1e-6f;
constexpr IntVec2 PaintBase{0, 0};
constexpr IntVec2 PaintNeighbor{SendQuads, 0};

struct PaintLayer {
    AssetId info;
    const char* name;
    int32 texture;
    int32 channel;
};

// 배치 목록을 만든다(이름은 fixture의 pool).
Array<TerrainWeightmapAllocation> PaintAllocations(TerrainTestWorld& fixture,
                                                   Span<const PaintLayer> layers) noexcept {
    Array<TerrainWeightmapAllocation> allocations(TerrainAllocator());
    for (const PaintLayer& layer : layers) {
        TerrainWeightmapAllocation allocation(TerrainAllocator());
        allocation.layerInfo.asset = layer.info;
        allocation.layerName = fixture.Intern(layer.name);
        allocation.textureIndex = layer.texture;
        allocation.channel = layer.channel;
        SendMust(allocations.TryPushBack(Move(allocation)));
    }

    return allocations;
}

// 새 텍스처 textureCount장을 쓰는 묶음이다.
SharedPtr<const TerrainWeightmaps> PaintWeightmaps(TerrainTestWorld& fixture,
                                                   Span<const PaintLayer> layers,
                                                   usize textureCount) noexcept {
    Array<SharedPtr<TerrainRenderTexture>> textures(TerrainAllocator());
    for (usize index = 0; index < textureCount; ++index) {
        SendMust(textures.TryPushBack(SendHeightmap(1)));
    }

    auto made = TerrainWeightmaps::Create(PaintAllocations(fixture, layers).View(), Move(textures));
    SendMust(made);
    return Move(made.Value());
}

AssetId PaintCombination(AssetId source, StringView layers) noexcept {
    auto id = DerivedAssetId(DerivedAssetRecipeView{TerrainMaterialGeneratorName, source, layers});
    SendMust(id);
    return id.Value();
}

bool PaintNear(float left, float right) noexcept {
    const float difference = left - right;
    return difference <= PaintTolerance && -difference <= PaintTolerance;
}

// 머티리얼에 name 벡터 값이 value로 하나 들어 있는지다.
bool PaintHasMask(TerrainTestWorld& fixture, const SendFakeMaterials::Material& material,
                  const char* name, const LinearColor& value) noexcept {
    usize found = 0;
    for (usize index = 0; index < material.vectorCount; ++index) {
        const SendFakeMaterials::VectorValue& item = material.vectors[index];
        found += item.parameter == fixture.Intern(name) && item.value.r == value.r &&
                         item.value.g == value.g && item.value.b == value.b &&
                         item.value.a == value.a
                     ? 1
                     : 0;
    }

    return found == 1;
}

bool PaintHasTexture(TerrainTestWorld& fixture, const SendFakeMaterials::Material& material,
                     const char* name, SlotHandle texture) noexcept {
    usize found = 0;
    for (usize index = 0; index < material.textureCount; ++index) {
        found += material.textures[index].parameter == fixture.Intern(name) &&
                         material.textures[index].texture == texture
                     ? 1
                     : 0;
    }

    return found == 1;
}

constexpr PaintLayer PaintTwoLayers[] = {{PaintGrass, "Grass", 0, 1}, {PaintRock, "Rock", 1, 3}};
constexpr PaintLayer PaintGrassOnly[] = {{PaintGrass, "Grass", 0, 1}};

// PaintGround를 쓰는 component 하나에 heightmap과 두 layer의 weightmap을 넣고 그린 상태다.
struct PaintScene {
    explicit PaintScene(const WorldSubsystemType* firstSubsystem = nullptr) noexcept
        : rig(firstSubsystem), components(TerrainAllocator()) {
        SendMust(rig.Ready());
        rig.scene.Connect();
        SendTerrain desc;
        desc.material = PaintGround;
        const IntVec2 bases[] = {PaintBase};
        terrain = rig.Spawn(desc, bases, components);
        heightmap = SendHeightmap(1);
        weightmaps = PaintWeightmaps(rig.fixture, PaintTwoLayers, 2);
    }

    Result<void> Assign() noexcept {
        TerrainRenderDataAssignment assignment[1];
        assignment[0].component = components[0];
        assignment[0].slot = SendSlot(heightmap, 0);
        assignment[0].weightmaps = weightmaps;
        return rig.GetWorld().With<TerrainProxy>(terrain, [&](TerrainProxy& proxy) noexcept {
            return proxy.SetRenderData(Span<TerrainRenderDataAssignment>(assignment));
        });
    }

    bool Draw() noexcept {
        return Assign().IsOk() && rig.Tick();
    }

    Result<void> SetWeightmaps(const SharedPtr<const TerrainWeightmaps>& value) noexcept {
        return rig.On(components[0], [&](TerrainComponent& component) noexcept {
            return component.SetWeightmaps(value);
        });
    }

    Result<void> Resend() noexcept {
        return rig.On(components[0],
                      [](TerrainComponent& component) noexcept { component.ResendRenderValues(); });
    }

    // 첫 component가 그리는 index번 런타임 머티리얼이다(없으면 null).
    const SendFakeMaterials::Material* Drawn(usize index = 0) const noexcept {
        const SendFakeScene::Item* item = rig.scene.Find(PaintBase);
        return item != nullptr && index < item->materialCount
                   ? rig.materials.Find(item->materials[index].runtime)
                   : nullptr;
    }

    SendRig rig;
    Array<ObjectHandle> components;
    ObjectHandle terrain{};
    SharedPtr<TerrainRenderTexture> heightmap;
    SharedPtr<const TerrainWeightmaps> weightmaps;
};

} // namespace

// 부모는 원본 머티리얼의 지형 조합이고, layer마다 채널 mask와 텍스처마다 weightmap을 넣는다.
TEST(Terrain_RenderSendMaterialValues) {
    PaintScene paint;
    REQUIRE(paint.Draw());
    SendRig& rig = paint.rig;
    const SendFakeScene::Item* item = rig.scene.Find(PaintBase);
    REQUIRE(item != nullptr && item->materialCount == 1);
    const SendFakeMaterials::Material* material = paint.Drawn();
    REQUIRE(material != nullptr);
    CHECK(rig.materials.createdCount == 1 && material->users == 1);
    CHECK(material->parent == PaintCombination(PaintGround, "0:grass,1:rock"));

    // layer 이름은 소문자로 접는다(StaticLayerWeightParameters.h).
    CHECK(material->vectorCount == 2);
    CHECK(PaintHasMask(rig.fixture, *material, "LayerMask_grass",
                       LinearColor(0.0f, 1.0f, 0.0f, 0.0f)));
    CHECK(PaintHasMask(rig.fixture, *material, "LayerMask_rock",
                       LinearColor(0.0f, 0.0f, 0.0f, 1.0f)));
    CHECK(material->textureCount == 3 && rig.scene.textureCount == 3);
    CHECK(PaintHasTexture(rig.fixture, *material, "Heightmap", paint.heightmap->RenderTexture()));
    CHECK(PaintHasTexture(rig.fixture, *material, "Weightmap0",
                          paint.weightmaps->textures[0]->RenderTexture()));
    CHECK(PaintHasTexture(rig.fixture, *material, "Weightmap1",
                          paint.weightmaps->textures[1]->RenderTexture()));

    // weightmap 한 장은 8 × 8 texel이고 texel 중심에서 읽는다.
    const float texel = 1.0f / static_cast<float>(SendTexels);
    CHECK(PaintNear(item->desc.weightmapScaleBias.x, texel));
    CHECK(PaintNear(item->desc.weightmapScaleBias.y, texel));
    CHECK(PaintNear(item->desc.weightmapScaleBias.z, texel * 0.5f));
    CHECK(PaintNear(item->desc.weightmapScaleBias.w, texel * 0.5f));
    CHECK(PaintNear(item->desc.weightmapSubsectionOffset.x, 1.0f));
    CHECK(rig.logs.Errors() == 0);
    REQUIRE(rig.GetWorld().Shutdown());
    CHECK(rig.materials.LiveCount() == 0);
}

// 구멍을 칠한 component는 구멍이 뚫리는 조합으로 그린다. 구멍 머티리얼이 있으면 그것의 조합이다.
TEST(Terrain_RenderSendMaterialHoles) {
    PaintScene paint;
    const PaintLayer layers[] = {{PaintGrass, "Grass", 0, 0},
                                 {EngineTerrainHoleLayerId, "Hole", 0, 2}};
    paint.weightmaps = PaintWeightmaps(paint.rig.fixture, layers, 1);
    REQUIRE(paint.Draw());
    REQUIRE(paint.Drawn() != nullptr);
    CHECK(paint.Drawn()->parent == PaintCombination(PaintGround, "holes,0:grass,0:hole"));
    CHECK(PaintHasMask(paint.rig.fixture, *paint.Drawn(), "LayerMask_hole",
                       LinearColor(0.0f, 0.0f, 1.0f, 0.0f)));

    REQUIRE(
        paint.rig.GetWorld().With<TerrainProxy>(paint.terrain, [](TerrainProxy& proxy) noexcept {
            proxy.terrainHoleMaterial.asset = PaintFar;
            return proxy.ResendRenderValues();
        }));
    REQUIRE(paint.Drawn() != nullptr);
    CHECK(paint.Drawn()->parent == PaintCombination(PaintFar, "0:grass,0:hole"));
    CHECK(paint.rig.materials.LiveCount() == 1);
    REQUIRE(paint.rig.GetWorld().Shutdown());
}

// 조합과 텍스처가 같으면 instance를 다시 만들지 않는다. 필드의 배치만 바뀌면 옛 묶음의 조합을 계속
// 그린다(텍스처가 아직 옛 배치이므로).
TEST(Terrain_RenderSendMaterialReuse) {
    PaintScene paint;
    REQUIRE(paint.Draw());
    SendRig& rig = paint.rig;
    REQUIRE(paint.Drawn() != nullptr);
    const RuntimeMaterialId drawn = paint.Drawn()->id;
    const usize updates = rig.scene.Count(SendCall::UpdateComponent);
    REQUIRE(paint.Resend());
    REQUIRE(rig.On(paint.components[0],
                   [](TerrainComponent& value) noexcept { value.SetCastShadow(false); }));
    REQUIRE(rig.Tick());
    REQUIRE(rig.On(paint.components[0], [&](TerrainComponent& value) noexcept {
        value.weightmapLayerAllocations = PaintAllocations(rig.fixture, PaintGrassOnly);
        value.ResendRenderValues();
    }));
    CHECK(rig.scene.Count(SendCall::UpdateComponent) > updates);
    CHECK(rig.materials.createdCount == 1);
    REQUIRE(paint.Drawn() != nullptr);
    CHECK(paint.Drawn()->id == drawn);

    // 원본 머티리얼이 바뀌면 새로 만들고 옛것을 놓는다. 텍스처는 그대로다.
    const usize textures = rig.scene.Count(SendCall::AddTexture);
    REQUIRE(rig.GetWorld().With<TerrainProxy>(paint.terrain, [](TerrainProxy& proxy) noexcept {
        proxy.terrainMaterial.asset = PaintFar;
        return proxy.ResendRenderValues();
    }));
    REQUIRE(paint.Drawn() != nullptr);
    CHECK(paint.Drawn()->parent == PaintCombination(PaintFar, "0:grass,1:rock"));
    CHECK(rig.materials.createdCount == 2 && rig.materials.LiveCount() == 1);
    CHECK(rig.scene.Count(SendCall::AddTexture) == textures);

    // 머티리얼을 비우면 instance 없이 엔진 기본 머티리얼이다.
    REQUIRE(rig.GetWorld().With<TerrainProxy>(paint.terrain, [](TerrainProxy& proxy) noexcept {
        proxy.terrainMaterial.asset = AssetId{};
        return proxy.ResendRenderValues();
    }));
    CHECK(rig.scene.Find(PaintBase)->materials[0].IsNull() && rig.materials.LiveCount() == 0);
    CHECK(rig.logs.Errors() == 0);
    REQUIRE(rig.GetWorld().Shutdown());
}

// weightmap을 바꾸면 새 텍스처, 새 머티리얼, 새 값, 옛 머티리얼, 옛 텍스처 순서다. component를 빼지
// 않으므로 그 사이 다른 모습이 보이지 않는다.
TEST(Terrain_RenderSendWeightmapSwapOrder) {
    PaintScene paint;
    REQUIRE(paint.Draw());
    SendRig& rig = paint.rig;
    const SharedPtr<const TerrainWeightmaps> next = PaintWeightmaps(rig.fixture, PaintGrassOnly, 1);
    const usize from = rig.scene.callCount;
    REQUIRE(paint.SetWeightmaps(next));
    const SendCall expected[] = {SendCall::AddTexture,      SendCall::CreateMaterial,
                                 SendCall::UpdateComponent, SendCall::ReleaseMaterial,
                                 SendCall::RemoveTexture,   SendCall::RemoveTexture};
    constexpr usize expectedCount = sizeof(expected) / sizeof(expected[0]);
    REQUIRE(rig.scene.callCount == from + expectedCount);
    for (usize index = 0; index < expectedCount; ++index) {
        CHECK(rig.scene.calls[from + index] == expected[index]);
    }

    REQUIRE(paint.Drawn() != nullptr);
    CHECK(paint.Drawn()->parent == PaintCombination(PaintGround, "0:grass"));
    CHECK(rig.scene.textureCount == 2 && next->textures[0]->UserCount() == 1);
    CHECK(paint.weightmaps->textures[0]->UserCount() == 0);

    // 묶음이 없으면 칠 layer 없는 조합이다.
    REQUIRE(paint.SetWeightmaps(SharedPtr<const TerrainWeightmaps>()));
    REQUIRE(paint.Drawn() != nullptr);
    CHECK(paint.Drawn()->parent == PaintCombination(PaintGround, ""));
    CHECK(paint.Drawn()->vectorCount == 0 && paint.Drawn()->textureCount == 1);
    CHECK(rig.scene.textureCount == 1 && rig.materials.LiveCount() == 1);
    REQUIRE(rig.GetWorld().Shutdown());
    CHECK(rig.scene.unknownHandles == 0 && rig.logs.Errors() == 0);
}

// 어느 단계에서 실패해도 Error 하나이고 새것과 옛것이 하나도 남지 않는다. 다음 변경이 다시 보낸다.
TEST(Terrain_RenderSendMaterialFailures) {
    PaintScene paint;
    REQUIRE(paint.Draw());
    SendRig& rig = paint.rig;
    bool* const failures[] = {&rig.scene.failAddTexture, &rig.materials.failCreate,
                              &rig.materials.failSetVector, &rig.materials.failSetTexture,
                              &rig.scene.failUpdateComponent};
    uint32 errors = 0;
    for (bool* const failure : failures) {
        const SharedPtr<const TerrainWeightmaps> next =
            PaintWeightmaps(rig.fixture, PaintTwoLayers, 2);
        *failure = true;
        REQUIRE(paint.SetWeightmaps(next));
        CHECK(rig.logs.Errors() == ++errors);
        CHECK(!rig.IsSent(paint.components[0]) && rig.scene.componentCount == 0);
        CHECK(rig.scene.textureCount == 0 && rig.materials.LiveCount() == 0);
        CHECK(paint.heightmap->UserCount() == 0 && next->textures[0]->UserCount() == 0);

        *failure = false;
        REQUIRE(paint.Resend());
        REQUIRE(rig.Tick());
        CHECK(rig.IsSent(paint.components[0]) && rig.materials.LiveCount() == 1);
        CHECK(rig.scene.textureCount == 3);
    }

    CHECK(rig.scene.unknownHandles == 0 && rig.logs.Errors() == errors);
    REQUIRE(rig.GetWorld().Shutdown());
}

// 숨기기, 연결 끊김과 다시 연결, 파괴 뒤에 런타임 머티리얼과 텍스처가 남지 않는다.
TEST(Terrain_RenderSendMaterialLifetime) {
    PaintScene paint;
    REQUIRE(paint.Draw());
    SendRig& rig = paint.rig;
    const auto show = [&](bool visible) noexcept {
        return rig.On(paint.components[0], [visible](TerrainComponent& value) noexcept {
            value.SetVisibility(visible);
        });
    };
    REQUIRE(show(false));
    REQUIRE(rig.Tick());
    CHECK(rig.materials.LiveCount() == 0 && rig.scene.textureCount == 0);
    REQUIRE(show(true));
    REQUIRE(rig.Tick());
    CHECK(rig.materials.LiveCount() == 1 && rig.scene.textureCount == 3);

    // 새 연결에서는 텍스처도 머티리얼도 새로 만든다.
    rig.scene.Connect();
    REQUIRE(rig.On(paint.components[0], [](TerrainComponent& value) noexcept {
        return value.MarkSystemStateDirty(SystemStateKind::Render);
    }));
    REQUIRE(rig.Tick());
    CHECK(rig.materials.LiveCount() == 1 && rig.scene.textureCount == 3);
    REQUIRE(paint.Drawn() != nullptr);
    CHECK(PaintHasTexture(rig.fixture, *paint.Drawn(), "Heightmap",
                          paint.heightmap->RenderTexture()));

    // 연결이 떨어진 채 사라져도 머티리얼은 World의 것이라 놓는다.
    rig.scene.Disconnect();
    REQUIRE(rig.GetWorld().DestroyActor(paint.terrain));
    REQUIRE(rig.Tick());
    CHECK(rig.materials.LiveCount() == 0 && paint.heightmap->UserCount() == 0);
    CHECK(paint.weightmaps->textures[1]->UserCount() == 0);
    CHECK(rig.scene.unknownHandles == 0 && rig.logs.Errors() == 0);
    REQUIRE(rig.GetWorld().Shutdown());
}

// LOD마다 원본이 다르면 instance도 여럿이다. 그리지 않는 LOD의 머티리얼은 만들지 않는다.
TEST(Terrain_RenderSendMaterialPerLod) {
    PaintScene paint;
    REQUIRE(
        paint.rig.GetWorld().With<TerrainProxy>(paint.terrain, [](TerrainProxy& proxy) noexcept {
            TerrainPerLodMaterial entry(TerrainAllocator());
            entry.lodIndex = 1;
            entry.material.asset = PaintFar;
            return proxy.perLodOverrideMaterials.TryPushBack(Move(entry));
        }));
    REQUIRE(paint.Draw());
    SendRig& rig = paint.rig;
    const SendFakeScene::Item* item = rig.scene.Find(PaintBase);
    REQUIRE(item != nullptr && item->materialCount == 2 && item->lodCount == 3);
    CHECK(item->lodToMaterial[0] == 0 && item->lodToMaterial[1] == 1 &&
          item->lodToMaterial[2] == 1);
    REQUIRE(paint.Drawn(0) != nullptr && paint.Drawn(1) != nullptr);
    CHECK(paint.Drawn(0)->parent == PaintCombination(PaintGround, "0:grass,1:rock"));
    CHECK(paint.Drawn(1)->parent == PaintCombination(PaintFar, "0:grass,1:rock"));
    CHECK(paint.Drawn(1)->vectorCount == 2 && paint.Drawn(1)->textureCount == 3);

    REQUIRE(rig.GetWorld().With<TerrainProxy>(paint.terrain, [](TerrainProxy& proxy) noexcept {
        proxy.maxLodLevel = 0;
        return proxy.ResendRenderValues();
    }));
    CHECK(rig.scene.Find(PaintBase)->materialCount == 1);
    CHECK(rig.scene.Find(PaintBase)->lodCount == 1 && rig.materials.LiveCount() == 1);
    CHECK(rig.logs.Errors() == 0);
    REQUIRE(rig.GetWorld().Shutdown());
}

// 묶음을 넣는 함수는 모두 검사한 뒤 바꾼다.
TEST(Terrain_RenderSendWeightmapsAreValidated) {
    PaintScene paint;
    REQUIRE(paint.Draw());
    SendRig& rig = paint.rig;
    Array<ObjectHandle> others(TerrainAllocator());
    SendTerrain foreign;
    foreign.guidLow = 2;
    const IntVec2 bases[] = {PaintNeighbor};
    REQUIRE(!rig.Spawn(foreign, bases, others).IsNull());

    // 두 component 너비의 텍스처는 weightmap이 아니다.
    Array<SharedPtr<TerrainRenderTexture>> wide(TerrainAllocator());
    REQUIRE(wide.TryPushBack(SendHeightmap(2)));
    auto wrongSize =
        TerrainWeightmaps::Create(PaintAllocations(rig.fixture, PaintGrassOnly).View(), Move(wide));
    REQUIRE(wrongSize);
    const SharedPtr<const TerrainWeightmaps> good = PaintWeightmaps(rig.fixture, PaintGrassOnly, 1);

    const usize from = rig.scene.callCount;
    CHECK(paint.SetWeightmaps(wrongSize.Value()).Error() == ErrorCode::InvalidArgument);
    REQUIRE(rig.GetWorld().With<TerrainProxy>(paint.terrain, [&](TerrainProxy& proxy) noexcept {
        TerrainWeightmapsAssignment mixed[2];
        mixed[0].component = paint.components[0];
        mixed[0].weightmaps = good;
        mixed[1].component = others[0];
        mixed[1].weightmaps = good;
        CHECK(proxy.SetWeightmaps(Span<TerrainWeightmapsAssignment>(mixed)).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(mixed[0].weightmaps == good);

        TerrainRenderDataAssignment slot[1];
        slot[0].component = paint.components[0];
        slot[0].slot = SendSlot(paint.heightmap, 0);
        slot[0].weightmaps = wrongSize.Value();
        CHECK(proxy.SetRenderData(Span<TerrainRenderDataAssignment>(slot)).Error() ==
              ErrorCode::InvalidArgument);
    }));
    REQUIRE(rig.On(paint.components[0], [&](TerrainComponent& value) noexcept {
        CHECK(value.Weightmaps() == paint.weightmaps);
    }));
    CHECK(rig.scene.callCount == from);

    REQUIRE(rig.GetWorld().With<TerrainProxy>(paint.terrain, [&](TerrainProxy& proxy) noexcept {
        TerrainWeightmapsAssignment only[1];
        only[0].component = paint.components[0];
        only[0].weightmaps = good;
        return proxy.SetWeightmaps(Span<TerrainWeightmapsAssignment>(only));
    }));
    REQUIRE(paint.Drawn() != nullptr);
    CHECK(paint.Drawn()->parent == PaintCombination(PaintGround, "0:grass"));
    REQUIRE(rig.GetWorld().Shutdown());
}

// 묶음은 배치가 텍스처 목록과 맞을 때만 만들어지고, 배치 비교는 순서까지 본다.
TEST(Terrain_WeightmapsCreate) {
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    const auto create = [&](const PaintLayer& layer, bool nullTexture) noexcept {
        Array<SharedPtr<TerrainRenderTexture>> textures(TerrainAllocator());
        SendMust(textures.TryPushBack(nullTexture ? SharedPtr<TerrainRenderTexture>()
                                                  : SendHeightmap(1)));
        const PaintLayer layers[] = {layer};
        return TerrainWeightmaps::Create(PaintAllocations(fixture, layers).View(), Move(textures));
    };
    CHECK(create({PaintGrass, "Grass", 0, 3}, false).IsOk());
    CHECK(create({PaintGrass, "Grass", 0, 3}, true).Error() == ErrorCode::InvalidArgument);
    CHECK(create({PaintGrass, "Grass", 1, 0}, false).Error() == ErrorCode::InvalidArgument);
    CHECK(create({PaintGrass, "Grass", -1, 0}, false).Error() == ErrorCode::InvalidArgument);
    CHECK(create({PaintGrass, "Grass", 0, 4}, false).Error() == ErrorCode::InvalidArgument);
    CHECK(create({PaintGrass, "Grass", 0, -1}, false).Error() == ErrorCode::InvalidArgument);

    const SharedPtr<const TerrainWeightmaps> pair = PaintWeightmaps(fixture, PaintTwoLayers, 2);
    CHECK(pair->HasAllocations(PaintAllocations(fixture, PaintTwoLayers).View()));
    CHECK(!pair->HasAllocations(PaintAllocations(fixture, PaintGrassOnly).View()));
    const PaintLayer swapped[] = {PaintTwoLayers[1], PaintTwoLayers[0]};
    CHECK(!pair->HasAllocations(PaintAllocations(fixture, swapped).View()));
    PaintLayer moved[] = {PaintTwoLayers[0], PaintTwoLayers[1]};
    moved[1].channel = 2;
    CHECK(!pair->HasAllocations(PaintAllocations(fixture, moved).View()));
    PaintLayer renamed[] = {PaintTwoLayers[0], PaintTwoLayers[1]};
    renamed[1].name = "Stone";
    CHECK(!pair->HasAllocations(PaintAllocations(fixture, renamed).View()));
    REQUIRE(fixture.world->Shutdown());
}

// 머티리얼 접점이 없는 World에서 머티리얼이 있는 지형은 그리지 못한다(조용히 기본으로 바꾸지 않음).
TEST(Terrain_RenderSendWithoutMaterialScene) {
    PaintScene paint;
    REQUIRE(paint.rig.GetWorld().SetRenderMaterialScene(nullptr));
    REQUIRE(paint.Draw());
    CHECK(paint.rig.logs.Errors() == 1 && !paint.rig.IsSent(paint.components[0]));
    CHECK(paint.rig.scene.textureCount == 0);
    REQUIRE(
        paint.rig.GetWorld().With<TerrainProxy>(paint.terrain, [](TerrainProxy& proxy) noexcept {
            proxy.terrainMaterial.asset = AssetId{};
            return proxy.ResendRenderValues();
        }));
    REQUIRE(paint.rig.Tick());
    CHECK(paint.rig.IsSent(paint.components[0]) && paint.rig.logs.Errors() == 1);
    REQUIRE(paint.rig.GetWorld().Shutdown());
}

} // namespace rocks::test::terrain_render_send_material_tests_file
