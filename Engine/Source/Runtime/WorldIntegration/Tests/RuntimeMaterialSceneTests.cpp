#include "RuntimeMaterialTestSupport.h"

#include <RenderData/RenderTerrainDesc.h>
#include <TestSupport/Test.h>
#include <World/Materials/RenderMaterialScene.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Terrain/RenderTerrainScene.h>

// World의 런타임 머티리얼 접점 시험이다(Docs/Design/Terrain 14.4.2절 TNR1c2): 값 쓰기·읽기, 없는
// 파라미터 처리, 삽입 텍스처의 수명, 지형 component.
using namespace rocks;
using namespace rocks::test::render_scene_test_support;
using namespace rocks::test::runtime_material_test_support;

namespace runtime_material_scene_tests_file {

constexpr uint32 MapSize = 4;
constexpr usize MapBytes = static_cast<usize>(MapSize) * MapSize * 4;

struct ScenePointers {
    explicit ScenePointers(SceneRig& rig) noexcept
        : materials(rig.world->GetRenderMaterialScene()),
          terrain(rig.world->GetRenderTerrainScene()) {
    }

    RenderMaterialScene* materials = nullptr;
    RenderTerrainScene* terrain = nullptr;
};

// 지형 component 하나의 값이다(LOD 0만).
render::TerrainRenderDesc OneLodTerrain(SlotHandle heightmap) noexcept {
    static constexpr uint8 lodToMaterial[1] = {0};
    render::TerrainRenderDesc desc;
    desc.componentSizeQuads = static_cast<int32>(MapSize) - 1;
    desc.subsectionSizeQuads = desc.componentSizeQuads;
    desc.lodToMaterial = lodToMaterial;
    desc.heightmap.slot = heightmap;
    return desc;
}

uint64 RetiredTextures(const SceneRig& rig) noexcept {
    const render::RenderLaneStats stats = rig.lane.Stats();
    return stats.retiresPending + stats.retiresCompleted;
}

// 읽기는 바꾼 값, 없으면 부모 값이고 부모를 모르면 NotReady다. 준비된 뒤에는 없는 이름과 다른
// 종류를 바로 거부하고(Ignore면 조용히 뺀다), 지우면 부모 값으로 돌아간다.
TEST(WorldIntegration_RuntimeMaterialSceneValues) {
    SceneRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    REQUIRE(rig.Begin());
    const ScenePointers scenes(rig);
    REQUIRE(scenes.materials != nullptr);
    RenderMaterialScene& materials = *scenes.materials;
    const Name wetness = parent.Named("Wetness").name;
    const Name tint = parent.Named("Tint").name;
    const Name missing = parent.Named("NoSuchParameter").name;
    auto made = materials.CreateRuntimeMaterial(ParentAsset);
    REQUIRE(made);
    const RuntimeMaterialId id = made.Value();
    CHECK(materials.CreateRuntimeMaterial(AssetId{}).Error() == ErrorCode::InvalidArgument);
    CHECK(materials.RuntimeMaterialParent(id) == ParentAsset);

    // 준비 전: 무엇이든 적어 두고, 적은 값은 읽힌다.
    CHECK(materials.GetScalar(id, wetness).Error() == ErrorCode::NotReady);
    CHECK(materials.FindParameter(id, wetness, RuntimeMaterialValueKind::Scalar) ==
          RuntimeMaterialParameterState::Unknown);
    CHECK(materials.SetScalar(id, missing, 1.0f, RuntimeMaterialMissing::Ignore).IsOk());
    CHECK(materials.SetScalar(id, wetness, 0.5f).IsOk());
    auto written = materials.GetScalar(id, wetness);
    REQUIRE(written);
    CHECK(written.Value() == 0.5f);

    // 부모가 준비됐으면 장면이 그리기 전이어도 안다. 버린 값은 읽히지 않는다.
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    CHECK(materials.FindParameter(id, wetness, RuntimeMaterialValueKind::Scalar) ==
          RuntimeMaterialParameterState::Found);
    CHECK(materials.SetScalar(id, missing, 1.0f).Error() == ErrorCode::NotFound);
    CHECK(materials.SetVector(id, wetness, LinearColor()).Error() == ErrorCode::TypeMismatch);
    CHECK(materials.GetScalar(id, missing).Error() == ErrorCode::NotFound);
    CHECK(materials.GetVector(id, tint).IsOk());
    CHECK(materials.GetTexture(id, parent.Named("Detail").name).IsOk());

    REQUIRE(rig.connection->UseMaterial(id));
    CHECK(materials.FindParameter(id, wetness, RuntimeMaterialValueKind::Scalar) ==
          RuntimeMaterialParameterState::Found);
    CHECK(materials.GetScalar(id, missing).Error() == ErrorCode::NotFound);
    CHECK(materials.FindParameter(id, wetness, RuntimeMaterialValueKind::Vector) ==
          RuntimeMaterialParameterState::Missing);
    CHECK(materials.FindParameter(id, missing, RuntimeMaterialValueKind::Scalar) ==
          RuntimeMaterialParameterState::Missing);

    CHECK(materials.SetScalar(id, parent.Named("Detail").name, 1.0f).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(materials.SetVector(id, missing, LinearColor()).Error() == ErrorCode::NotFound);
    CHECK(materials.SetScalar(id, tint, 1.0f, RuntimeMaterialMissing::Ignore).IsOk());
    CHECK(rig.scene->RuntimeMaterials().FindValue(id, RuntimeMaterialParameter(tint)) == nullptr);
    CHECK(materials.SetScalar(id, Name{}, 1.0f).Error() == ErrorCode::InvalidArgument);
    CHECK(materials.SetScalar(RuntimeMaterialId{}, wetness, 1.0f).Error() == ErrorCode::NotFound);
    CHECK(materials.GetScalar(RuntimeMaterialId{}, wetness).Error() == ErrorCode::NotFound);

    REQUIRE(materials.SetVector(id, tint, LinearColor(0.25f, 0.5f, 0.75f, 1.0f)));
    REQUIRE(materials.SetDoubleVector(id, parent.Named("Offset").name, Vec4d(1.0, 2.0, 3.0, 4.0)));
    REQUIRE(materials.SetBool(id, parent.Named("Snow").name, true));
    REQUIRE(materials.SetTexture(id, parent.Named("Weights").name, FirstTexture));
    auto color = materials.GetVector(id, tint);
    REQUIRE(color);
    CHECK(color.Value().g == 0.5f && color.Value().b == 0.75f);
    auto texture = materials.GetTexture(id, parent.Named("Weights").name);
    REQUIRE(texture);
    CHECK(texture.Value() == FirstTexture);
    CHECK(materials.GetScalar(id, tint).Error() == ErrorCode::TypeMismatch);

    auto copy = materials.CreateRuntimeMaterial(ParentAsset);
    REQUIRE(copy);
    REQUIRE(materials.CopyValues(id, copy.Value()));
    auto copied = materials.GetScalar(copy.Value(), wetness);
    REQUIRE(copied);
    CHECK(copied.Value() == 0.5f);

    REQUIRE(materials.ClearValue(id, wetness));
    auto original = materials.GetScalar(id, wetness);
    REQUIRE(original);
    CHECK(original.Value() == 0.25f);
    REQUIRE(materials.ClearValues(id));
    CHECK(rig.scene->RuntimeMaterials().Find(id)->values.IsEmpty());

    rig.connection->UnuseMaterial(id);
    materials.ReleaseRuntimeMaterial(id);
    materials.ReleaseRuntimeMaterial(copy.Value());
    materials.ReleaseRuntimeMaterial(id);
    CHECK(rig.scene->RuntimeMaterials().Count() == 0);
}

// 가상 텍스처 값은 바꾼 것, 없으면 부모의 것이 읽히고, 값만 보내는 갱신에 실린다.
TEST(WorldIntegration_RuntimeMaterialSceneVirtualTexture) {
    SceneRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE((parent.ready &&
             parent.Add(material::MaterialParameterType::RuntimeVirtualTexture, "Ground", 0)));
    const render::RenderVirtualTextureId base{AssetId{Guid{0x5254, 1}}};
    const AssetId chosen{Guid{0x5254, 2}};
    parent.Install(rig.resources);
    rig.resources.materialDesc.virtualTextures =
        Span<const render::RenderVirtualTextureId>(&base, 1);
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Begin());
    const ScenePointers scenes(rig);
    REQUIRE(scenes.materials != nullptr);
    RenderMaterialScene& materials = *scenes.materials;
    const Name ground = parent.Named("Ground").name;
    auto made = materials.CreateRuntimeMaterial(ParentAsset);
    REQUIRE(made);
    const RuntimeMaterialId id = made.Value();
    auto used = rig.connection->UseMaterial(id);
    REQUIRE(used);
    CHECK(materials.FindParameter(id, ground, RuntimeMaterialValueKind::VirtualTexture) ==
          RuntimeMaterialParameterState::Found);
    CHECK(materials.FindParameter(id, ground, RuntimeMaterialValueKind::Texture) ==
          RuntimeMaterialParameterState::Missing);
    auto value = materials.GetVirtualTexture(id, ground);
    REQUIRE(value);
    CHECK(value.Value() == base.asset);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::RenderMaterialAdd* add = FindAdd(frame, used.Value());
    REQUIRE(add != nullptr);
    CHECK((add->desc.virtualTextures.Size() == 2 && add->desc.virtualTextures[0] == base));
    rig.connection->Commit(true);

    CHECK(materials.SetVirtualTexture(id, parent.Named("Detail").name, chosen).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(materials.SetTexture(id, ground, chosen).Error() == ErrorCode::TypeMismatch);
    REQUIRE(materials.SetVirtualTexture(id, ground, chosen));
    value = materials.GetVirtualTexture(id, ground);
    REQUIRE(value);
    CHECK(value.Value() == chosen);
    REQUIRE(rig.Frame(frame));
    REQUIRE((frame.packets.Size() == 1 && frame.packets[0].changes.materialUpdates.Size() == 1));
    const render::RenderMaterialUpdate& update = frame.packets[0].changes.materialUpdates[0];
    REQUIRE(update.virtualTextures.Size() == 2);
    CHECK(update.virtualTextures[1].asset == chosen);
    CHECK(update.parameters[ParentParameterCount].texture == 1);
    rig.connection->Commit(true);

    REQUIRE(materials.ClearValue(id, ground));
    value = materials.GetVirtualTexture(id, ground);
    REQUIRE(value);
    CHECK(value.Value() == base.asset);
    rig.connection->UnuseMaterial(id);
    materials.ReleaseRuntimeMaterial(id);
}

// 이름과 키로 같은 파라미터에 적으면 마지막에 적은 값이 읽힌다. 종류가 달라 그리지 않는 값은 읽히지
// 않는다.
TEST(WorldIntegration_RuntimeMaterialSceneReadsAppliedValue) {
    SceneRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    REQUIRE(rig.Begin());
    const ScenePointers scenes(rig);
    REQUIRE(scenes.materials != nullptr);
    RenderMaterialScene& materials = *scenes.materials;
    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    const Name wetness = parent.Named("Wetness").name;
    const Name tint = parent.Named("Tint").name;
    const RuntimeMaterialParameter wetnessKey(parent.parameters[WetnessParameter].key);
    auto made = materials.CreateRuntimeMaterial(ParentAsset);
    REQUIRE(made);
    const RuntimeMaterialId id = made.Value();
    const auto wetnessIs = [&](float expected) noexcept {
        auto value = materials.GetScalar(id, wetness);
        return value && value.Value() == expected;
    };

    // 부모를 알기 전에 적은 다른 종류의 값이다.
    REQUIRE(materials.SetScalar(id, tint, 1.0f));
    CHECK(materials.GetScalar(id, tint).IsOk());
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    CHECK(materials.GetScalar(id, tint).Error() == ErrorCode::TypeMismatch);
    CHECK(materials.GetVector(id, tint).IsOk());

    CHECK(wetnessIs(0.25f));
    REQUIRE(materials.SetScalar(id, wetness, 0.5f));
    REQUIRE(store.SetScalar(id, wetnessKey, 0.75f));
    CHECK(wetnessIs(0.75f));
    REQUIRE(materials.SetScalar(id, wetness, 0.5f));
    CHECK(wetnessIs(0.5f));
    REQUIRE(store.SetVector(id, wetnessKey, LinearColor()));
    CHECK(wetnessIs(0.5f));
    REQUIRE(materials.ClearValue(id, wetness));
    CHECK(wetnessIs(0.25f));
    materials.ReleaseRuntimeMaterial(id);
}

// 삽입 텍스처: 모르는 handle은 StaleHandle이다. 텍스처를 지워도 값과 렌더러에 간 사본이 놓을 때까지
// 회수하지 않고, 연결이 떨어지면 그 값만 지워진다.
TEST(WorldIntegration_RuntimeMaterialSceneInsertedTexture) {
    SceneRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Begin());
    const ScenePointers scenes(rig);
    REQUIRE((scenes.materials != nullptr && scenes.terrain != nullptr));
    RenderMaterialScene& materials = *scenes.materials;
    const Name weights = parent.Named("Weights").name;
    const Name wetness = parent.Named("Wetness").name;
    auto made = materials.CreateRuntimeMaterial(ParentAsset);
    REQUIRE(made);
    const RuntimeMaterialId id = made.Value();
    CHECK(materials.SetInsertedTexture(id, weights, SlotHandle{77, 1}).Error() ==
          ErrorCode::StaleHandle);

    const uint8 pixels[MapBytes] = {};
    const render::TerrainTextureDesc desc{MapSize, MapSize, 1};
    auto first = scenes.terrain->AddTexture(desc, pixels);
    REQUIRE(first);
    REQUIRE(materials.SetInsertedTexture(id, weights, first.Value()));
    CHECK(materials.GetTexture(id, weights).Error() == ErrorCode::Unsupported);
    auto used = rig.connection->UseMaterial(id);
    REQUIRE(used);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::RenderMaterialAdd* add = FindAdd(frame, used.Value());
    REQUIRE(add != nullptr);
    const render::RenderMaterialDesc& sent = add->desc;
    CHECK(sent.textures[sent.parameters[WeightsParameter].texture].slot == first.Value());
    rig.connection->Commit(true);

    // 값이 남은 동안, 그리고 값을 지운 packet이 받아들여지기 전에는 회수하지 않는다.
    const uint64 retires = RetiredTextures(rig);
    scenes.terrain->RemoveTexture(first.Value());
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    CHECK(RetiredTextures(rig) == retires);
    REQUIRE(materials.ClearValue(id, weights));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.materialUpdates.Size() == 1);
    rig.connection->Commit(false);
    CHECK(RetiredTextures(rig) == retires);
    for (int32 round = 0; round < 3; ++round) {
        REQUIRE(rig.Frame(frame));
        rig.connection->Commit(true);
        REQUIRE(rig.Settle());
    }

    CHECK(RetiredTextures(rig) == retires + 1);

    auto second = scenes.terrain->AddTexture(desc, pixels);
    REQUIRE(second);
    REQUIRE(materials.SetInsertedTexture(id, weights, second.Value()));
    REQUIRE(materials.SetScalar(id, wetness, 0.5f));
    rig.connection->UnuseMaterial(id);
    REQUIRE(rig.scene->AttachConnection(nullptr));
    const RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    CHECK(store.FindValue(id, RuntimeMaterialParameter(weights)) == nullptr);
    CHECK(store.FindValue(id, RuntimeMaterialParameter(wetness)) != nullptr);
    REQUIRE(rig.scene->AttachConnection(rig.connection.Get()));
    materials.ReleaseRuntimeMaterial(id);
}

// 지형 component도 런타임 머티리얼로 그린다. 값만 바꾸면 지형을 다시 보내지 않고, 다른 World의
// 번호는 받지 않는다.
TEST(WorldIntegration_RuntimeMaterialSceneTerrain) {
    SceneRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Begin());
    REQUIRE(rig.AttachSecondWorld());
    const ScenePointers scenes(rig);
    REQUIRE((scenes.materials != nullptr && scenes.terrain != nullptr));
    RenderMaterialScene& materials = *scenes.materials;
    auto made = materials.CreateRuntimeMaterial(ParentAsset);
    auto foreign = rig.secondScene->RuntimeMaterials().Create(ParentAsset);
    REQUIRE((made && foreign));
    const uint8 pixels[MapBytes] = {};
    auto texture = scenes.terrain->AddTexture({MapSize, MapSize, 1}, pixels);
    REQUIRE(texture);

    const SceneMaterialRef wrong[1] = {SceneMaterialRef(foreign.Value())};
    const SceneMaterialRef own[1] = {SceneMaterialRef(made.Value())};
    const render::TerrainRenderDesc desc = OneLodTerrain(texture.Value());
    CHECK(scenes.terrain->AddComponent(ObjectHandle{}, desc, wrong).Error() == ErrorCode::NotFound);
    auto component = scenes.terrain->AddComponent(ObjectHandle{}, desc, own);
    REQUIRE(component);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& added = frame.packets[0].changes;
    REQUIRE(added.terrainAdds.Size() == 1);
    CHECK(FindAdd(frame, added.terrainAdds[0].desc.materials[0]) != nullptr);
    rig.connection->Commit(true);
    CHECK(scenes.terrain->UpdateComponent(component.Value(), desc, wrong).Error() ==
          ErrorCode::NotFound);

    REQUIRE(materials.SetScalar(made.Value(), parent.Named("Wetness").name, 0.5f));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.terrainUpdates.IsEmpty() &&
          frame.packets[0].changes.materialUpdates.Size() == 1);
    rig.connection->Commit(true);

    // 편집 표시(Renderer 45.2.14절)도 런타임 머티리얼을 쓴다. 표시를 없앤 뒤에는 부르는 쪽이 바로
    // 놓아도 되고, 렌더러가 새 표시를 받을 때까지 그 머티리얼을 빼지 않는다.
    auto brush = materials.CreateRuntimeMaterial(ParentAsset);
    REQUIRE(brush);
    const SceneTerrainOverlay overlay[] = {{SceneMaterialRef(brush.Value())}};
    const SceneTerrainOverlay wrongOverlay[] = {{wrong[0]}};
    CHECK(scenes.terrain->SetEditorDisplay(component.Value(), {}, wrongOverlay).Error() ==
          ErrorCode::NotFound);
    REQUIRE(scenes.terrain->SetEditorDisplay(component.Value(), {}, overlay));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.terrainEditorDisplayUpdates.Size() == 1);
    const render::RenderTerrainEditorDisplayUpdate& shown =
        frame.packets[0].changes.terrainEditorDisplayUpdates[0];
    REQUIRE(shown.overlays.Size() == 1);
    const render::RenderMaterialId brushId = shown.overlays[0].material;
    CHECK(FindAdd(frame, brushId) != nullptr);
    rig.connection->Commit(true);

    REQUIRE(scenes.terrain->SetEditorDisplay(component.Value(), {}, {}));
    materials.ReleaseRuntimeMaterial(brush.Value());
    const auto removesBrush = [&]() noexcept {
        bool removed = false;
        // 제거는 마지막 World의 packet에 실린다.
        for (const render::RendererFramePacket& packet : frame.packets) {
            for (const render::RenderMaterialId material : packet.changes.materialRemoves) {
                removed = removed || material == brushId;
            }
        }

        return removed;
    };
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.terrainEditorDisplayUpdates.Size() == 1 && !removesBrush());
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.terrainEditorDisplayUpdates.Size() == 1 && !removesBrush());
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(removesBrush());
    rig.connection->Commit(true);

    scenes.terrain->RemoveComponent(component.Value());
    scenes.terrain->RemoveTexture(texture.Value());
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    materials.ReleaseRuntimeMaterial(made.Value());
    REQUIRE(rig.secondScene->RuntimeMaterials().Release(foreign.Value()));
}

// 연결 없이도(전용 서버) 만들고 값을 바꾸고 읽는다. 부모 값은 모른다.
TEST(WorldIntegration_RuntimeMaterialSceneWithoutConnection) {
    SceneRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    REQUIRE(rig.world->Initialize());
    RenderMaterialScene* materials = rig.world->GetRenderMaterialScene();
    REQUIRE(materials != nullptr);
    auto made = materials->CreateRuntimeMaterial(ParentAsset);
    REQUIRE(made);
    const Name wetness = parent.Named("Wetness").name;
    CHECK(materials->GetScalar(made.Value(), wetness).Error() == ErrorCode::NotReady);
    CHECK(materials->SetScalar(made.Value(), wetness, 0.5f).IsOk());
    auto value = materials->GetScalar(made.Value(), wetness);
    REQUIRE(value);
    CHECK(value.Value() == 0.5f);
    CHECK(materials->FindParameter(made.Value(), wetness, RuntimeMaterialValueKind::Scalar) ==
          RuntimeMaterialParameterState::Unknown);
    materials->ReleaseRuntimeMaterial(made.Value());
}

} // namespace runtime_material_scene_tests_file
