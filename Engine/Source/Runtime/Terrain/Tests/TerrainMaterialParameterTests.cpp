// 지형 머티리얼의 실행 중 값 시험이다(Docs/Design/Terrain 14.7.4절 TN5f1): 모든 component와 LOD
// 머티리얼, 새 component와 새 조합, 바꾸기와 지우기, 마커, 넣기 실패.
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Move.h>
#include <Terrain/Render/TerrainPerLodMaterial.h>

#include "TerrainRenderSendTestSupport.h"

namespace rocks::test::terrain_material_parameter_tests_file {

using namespace rocks::test::terrain_render_send;

namespace {

constexpr uint64 ParameterGuidHigh = 0x7465727261706172ull;
constexpr AssetId ParameterGround{Guid{ParameterGuidHigh, 1}};
constexpr AssetId ParameterFar{Guid{ParameterGuidHigh, 2}};
constexpr AssetId ParameterDetail{Guid{ParameterGuidHigh, 3}};
constexpr float ParameterWet = 0.25f;
constexpr float ParameterWetter = 0.75f;
constexpr IntVec2 ParameterBases[] = {{0, 0}, {SendQuads, 0}};
constexpr usize ParameterComponents = 2;
// LOD 0–1은 ParameterGround, 그 뒤는 ParameterFar다.
constexpr usize ParameterMaterials = 2;
constexpr int32 ParameterFarLod = 2;

// 머티리얼 둘(LOD별)을 쓰는 component 둘을 그린 지형이다. 마커는 켜져 있다.
struct ParameterScene {
    // 반환형을 추론하므로 생성자보다 앞에 둔다.
    template <class Function>
    auto OnProxy(Function&& function) noexcept {
        return rig.GetWorld().With<TerrainProxy>(terrain, Forward<Function>(function));
    }

    ParameterScene() noexcept : components(TerrainAllocator()) {
        SendMust(rig.Ready());
        rig.scene.Connect();
        SendTerrain desc;
        desc.material = ParameterGround;
        terrain = rig.Spawn(desc, ParameterBases, components);
        SendMust(OnProxy([](TerrainProxy& proxy) noexcept {
            proxy.useDynamicMaterialInstance = true;
            TerrainPerLodMaterial far(TerrainAllocator());
            far.lodIndex = ParameterFarLod;
            far.material.asset = ParameterFar;
            return proxy.perLodOverrideMaterials.TryPushBack(Move(far));
        }));
        heightmap = SendHeightmap(static_cast<int32>(ParameterComponents));
        wetness = rig.fixture.Intern("Wetness");
        tint = rig.fixture.Intern("Tint");
        detail = rig.fixture.Intern("Detail");
    }

    bool Draw() noexcept {
        return SendAssignPair(rig.GetWorld(), terrain, components.View(), heightmap).IsOk() &&
               rig.Tick();
    }

    Result<void> SetWetness(float value) noexcept {
        return OnProxy([&](TerrainProxy& proxy) noexcept {
            return proxy.SetTerrainMaterialScalarParameterValue(wetness, value);
        });
    }

    const SendFakeMaterials::Material* Drawn(usize component, usize material) const noexcept {
        const SendFakeScene::Item* item = rig.scene.Find(ParameterBases[component]);
        return item != nullptr && material < item->materialCount
                   ? rig.materials.Find(item->materials[material].runtime)
                   : nullptr;
    }

    // 그리는 모든 머티리얼의 Wetness가 value 하나인지다.
    bool AllWet(float value) const noexcept {
        for (usize component = 0; component < ParameterComponents; ++component) {
            for (usize index = 0; index < ParameterMaterials; ++index) {
                const SendFakeMaterials::Material* material = Drawn(component, index);
                if (material == nullptr || material->scalarCount != 1 ||
                    !(material->scalars[0].parameter == wetness) ||
                    material->scalars[0].value != value) {
                    return false;
                }
            }
        }

        return true;
    }

    // 그리는 모든 머티리얼에 준 값이 없는지다.
    bool AllPlain() const noexcept {
        for (usize component = 0; component < ParameterComponents; ++component) {
            for (usize index = 0; index < ParameterMaterials; ++index) {
                const SendFakeMaterials::Material* material = Drawn(component, index);
                if (material == nullptr || material->scalarCount != 0 ||
                    material->vectorCount != 0 || material->assetCount != 0) {
                    return false;
                }
            }
        }

        return true;
    }

    SendRig rig;
    Array<ObjectHandle> components;
    ObjectHandle terrain{};
    SharedPtr<TerrainRenderTexture> heightmap;
    Name wetness;
    Name tint;
    Name detail;
};

} // namespace

// 값은 모든 component의 모든 LOD 머티리얼에 들어가고, component를 다시 보내거나 머티리얼을 새로
// 만들지 않는다. 같은 이름은 새 값으로 바뀐다.
TEST(Terrain_MaterialParametersReachEveryInstance) {
    ParameterScene scene;
    REQUIRE(scene.Draw());
    CHECK(scene.AllPlain());
    const usize created = scene.rig.materials.createdCount;
    const usize updates = scene.rig.scene.Count(SendCall::UpdateComponent);
    CHECK(created == ParameterComponents * ParameterMaterials);
    REQUIRE(scene.SetWetness(ParameterWet));
    CHECK(scene.AllWet(ParameterWet));
    REQUIRE(scene.SetWetness(ParameterWetter));
    CHECK(scene.AllWet(ParameterWetter));

    // 같은 값은 아무것도 하지 않는다.
    const usize calls = scene.rig.materials.scalarCalls;
    REQUIRE(scene.SetWetness(ParameterWetter));
    CHECK(scene.rig.materials.scalarCalls == calls);

    const LinearColor color(0.5f, 0.25f, 0.125f, 1.0f);
    REQUIRE(scene.OnProxy([&](TerrainProxy& proxy) noexcept {
        return proxy.SetTerrainMaterialVectorParameterValue(scene.tint, color);
    }));
    REQUIRE(scene.OnProxy([&](TerrainProxy& proxy) noexcept {
        return proxy.SetTerrainMaterialTextureParameterValue(scene.detail, ParameterDetail);
    }));
    for (usize component = 0; component < ParameterComponents; ++component) {
        for (usize index = 0; index < ParameterMaterials; ++index) {
            const SendFakeMaterials::Material* material = scene.Drawn(component, index);
            REQUIRE(material != nullptr);
            REQUIRE(material->vectorCount == 1 && material->assetCount == 1);
            CHECK(material->vectors[0].parameter == scene.tint &&
                  material->vectors[0].value.g == color.g);
            CHECK(material->assets[0].parameter == scene.detail &&
                  material->assets[0].texture == ParameterDetail);
        }
    }

    CHECK(scene.rig.materials.createdCount == created);
    CHECK(scene.rig.scene.Count(SendCall::UpdateComponent) == updates);
    CHECK(scene.rig.logs.Errors() == 0);
    REQUIRE(scene.rig.GetWorld().Shutdown());
}

// 받아 둔 값은 나중에 그린 component와 새로 만든 머티리얼에도 들어간다. 지우면 모두 사라진다.
TEST(Terrain_MaterialParametersOutliveInstances) {
    ParameterScene scene;
    REQUIRE(scene.SetWetness(ParameterWet));
    REQUIRE(scene.Draw());
    CHECK(scene.AllWet(ParameterWet));

    // 숨겼다가 보이면 instance를 새로 만든다.
    for (const bool visible : {false, true}) {
        REQUIRE(scene.rig.On(scene.components[0], [&](TerrainComponent& value) noexcept {
            value.SetVisibility(visible);
        }));
        REQUIRE(scene.rig.Tick());
    }

    CHECK(scene.AllWet(ParameterWet));

    // 원본 머티리얼이 바뀌어 조합이 달라져도 값이 남는다.
    REQUIRE(scene.OnProxy([](TerrainProxy& proxy) noexcept {
        proxy.terrainMaterial.asset = ParameterDetail;
        return proxy.ResendRenderValues();
    }));
    CHECK(scene.AllWet(ParameterWet));

    REQUIRE(scene.OnProxy(
        [](TerrainProxy& proxy) noexcept { return proxy.ClearTerrainMaterialParameterValues(); }));
    CHECK(scene.AllPlain());
    CHECK(scene.rig.materials.LiveCount() == ParameterComponents * ParameterMaterials);
    CHECK(scene.rig.scene.Count(SendCall::RemoveComponent) == 1);
    REQUIRE(scene.rig.GetWorld().Shutdown());
    CHECK(scene.rig.materials.LiveCount() == 0 && scene.rig.logs.Errors() == 0);
}

// 마커가 꺼져 있으면 값을 받지 않는다. 끄면 준 값이 빠지고 다시 켜면 돌아온다. component의 번호도
// 켜져 있을 때만 준다.
TEST(Terrain_MaterialParametersFollowTheFlag) {
    ParameterScene scene;
    REQUIRE(scene.Draw());
    REQUIRE(scene.SetWetness(ParameterWet));
    const auto drawnId = [&](int32 index) noexcept {
        auto id = scene.rig.On(scene.components[0], [&](TerrainComponent& value) noexcept {
            return value.RuntimeMaterial(index);
        });
        return id ? id.Value() : RuntimeMaterialId{};
    };
    REQUIRE(scene.Drawn(0, 1) != nullptr);
    CHECK(drawnId(1) == scene.Drawn(0, 1)->id);
    CHECK(drawnId(-1).IsNull() && drawnId(static_cast<int32>(ParameterMaterials)).IsNull());

    const auto setFlag = [&](bool value) noexcept {
        return scene.OnProxy([&](TerrainProxy& proxy) noexcept {
            proxy.useDynamicMaterialInstance = value;
            return proxy.ResendRenderValues();
        });
    };
    REQUIRE(setFlag(false));
    CHECK(scene.AllPlain() && drawnId(1).IsNull());
    CHECK(scene.SetWetness(ParameterWetter).Error() == ErrorCode::Unsupported);
    CHECK(scene.AllPlain());

    REQUIRE(setFlag(true));
    CHECK(scene.AllWet(ParameterWet));

    // 다시 보내지 않고 마커만 바꾼 뒤 준 값도 앞 값과 함께 맞는다.
    REQUIRE(setFlag(false));
    REQUIRE(scene.OnProxy([&](TerrainProxy& proxy) noexcept {
        proxy.useDynamicMaterialInstance = true;
        return proxy.SetTerrainMaterialVectorParameterValue(scene.tint, LinearColor());
    }));
    CHECK(scene.AllWet(ParameterWet));
    REQUIRE(scene.Drawn(1, 1) != nullptr);
    CHECK(scene.Drawn(1, 1)->vectorCount == 1);

    // 가지고 있던 값을 그대로 다시 주어도 빠져 있던 component에 들어간다.
    REQUIRE(setFlag(false));
    CHECK(scene.AllPlain());
    REQUIRE(scene.OnProxy([&](TerrainProxy& proxy) noexcept {
        proxy.useDynamicMaterialInstance = true;
        return proxy.SetTerrainMaterialScalarParameterValue(scene.wetness, ParameterWet);
    }));
    CHECK(scene.AllWet(ParameterWet));

    CHECK(scene
              .OnProxy([](TerrainProxy& proxy) noexcept {
                  return proxy.SetTerrainMaterialScalarParameterValue(Name{}, ParameterWet);
              })
              .Error() == ErrorCode::InvalidArgument);
    CHECK(scene.rig.logs.Errors() == 0);
    REQUIRE(scene.rig.GetWorld().Shutdown());
}

// 한 머티리얼에 넣지 못하면 그 component의 머티리얼을 새로 만들어 모든 값을 맞춘다. 같은 이름에
// 다른 종류를 주면 바로 새 종류만 남는다. 다시 보내기까지 실패해 빠진 component는 같은 값을 다시
// 주어도 돌아온다.
TEST(Terrain_MaterialParametersRecoverFromFailures) {
    ParameterScene scene;
    REQUIRE(scene.Draw());
    REQUIRE(scene.SetWetness(ParameterWet));
    const usize created = scene.rig.materials.createdCount;
    // 첫 component의 두 번째 머티리얼에서 실패한다.
    scene.rig.materials.failScalarCall = scene.rig.materials.scalarCalls + 2;
    REQUIRE(scene.SetWetness(ParameterWetter));
    CHECK(scene.AllWet(ParameterWetter));
    CHECK(scene.rig.materials.createdCount == created + ParameterMaterials);
    CHECK(scene.rig.materials.LiveCount() == ParameterComponents * ParameterMaterials);

    REQUIRE(scene.OnProxy([&](TerrainProxy& proxy) noexcept {
        return proxy.SetTerrainMaterialVectorParameterValue(scene.wetness, LinearColor());
    }));
    for (usize component = 0; component < ParameterComponents; ++component) {
        for (usize index = 0; index < ParameterMaterials; ++index) {
            const SendFakeMaterials::Material* material = scene.Drawn(component, index);
            REQUIRE(material != nullptr);
            CHECK(material->scalarCount == 0 && material->vectorCount == 1);
        }
    }

    REQUIRE(scene.SetWetness(ParameterWet));
    CHECK(scene.AllWet(ParameterWet));
    CHECK(scene.rig.logs.Errors() == 0);

    // 첫 component에 넣지 못하고 다시 보내기도 실패하면 그 component가 빠진다.
    scene.rig.materials.failScalarCall = scene.rig.materials.scalarCalls + 1;
    scene.rig.materials.failCreate = true;
    REQUIRE(scene.SetWetness(ParameterWetter));
    CHECK(scene.Drawn(0, 0) == nullptr && scene.Drawn(1, 0) != nullptr);
    CHECK(scene.rig.logs.Errors() == 1);
    // 계속 실패하는 동안 값을 되풀이해 주어도 같은 Error를 다시 남기지 않는다.
    REQUIRE(scene.SetWetness(ParameterWet) && scene.rig.Tick());
    REQUIRE(scene.SetWetness(ParameterWetter) && scene.rig.Tick());
    CHECK(scene.Drawn(0, 0) == nullptr && scene.rig.logs.Errors() == 1);

    // 다른 까닭으로 다시 보내거나, 숨겼다 다시 보이면 같은 오류라도 또 알린다.
    REQUIRE(scene.rig.On(scene.components[0],
                         [](TerrainComponent& value) noexcept { value.ResendRenderValues(); }));
    REQUIRE(scene.rig.Tick());
    CHECK(scene.rig.logs.Errors() == 2);
    for (const bool visible : {false, true}) {
        REQUIRE(scene.rig.On(scene.components[0], [visible](TerrainComponent& value) noexcept {
            value.SetVisibility(visible);
        }));
        REQUIRE(scene.rig.Tick());
    }

    CHECK(scene.rig.logs.Errors() == 3);
    scene.rig.materials.failCreate = false;
    REQUIRE(scene.SetWetness(ParameterWetter));
    REQUIRE(scene.rig.Tick());
    CHECK(scene.AllWet(ParameterWetter));
    CHECK(scene.rig.materials.LiveCount() == ParameterComponents * ParameterMaterials);
    CHECK(scene.rig.logs.Errors() == 3);
    REQUIRE(scene.rig.GetWorld().Shutdown());
}

} // namespace rocks::test::terrain_material_parameter_tests_file
