#include "RuntimeMaterialTestSupport.h"
#include "TextureUseTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

// 인스턴스 묶음의 LOD 목록이 쓰는 텍스처를 적는 규칙의 시험이다(Docs/Design/Renderer 55.6절).
namespace rocks::test {

namespace render_scene_instance_lod_texture_tests_file {

using namespace rocks::test::texture_use_test_support;
using rocks::test::runtime_material_test_support::FirstTexture;
using rocks::test::runtime_material_test_support::ParentAsset;
using rocks::test::runtime_material_test_support::ParentMaterial;
using rocks::test::runtime_material_test_support::SecondTexture;

constexpr AssetId FarMaterial{Guid{0x494c545500000000ull, 1}};
constexpr AssetId NearTexture{Guid{0x494c545500000000ull, 2}};
constexpr AssetId FarTexture{Guid{0x494c545500000000ull, 3}};
constexpr AssetId CommonTexture{Guid{0x494c545500000000ull, 4}};
constexpr AssetId EditedTexture{Guid{0x494c545500000000ull, 5}};
constexpr float LodSizes[] = {1.0f, 0.5f, 0.25f};

// 인스턴스 하나인 묶음이다. LOD 2만 섹션이 둘이고, 둘째 섹션(슬롯 1)은 FarMaterial이다. 첫 섹션의
// 밀도는 10, 둘째는 40이다.
struct LodTextureRig : TextureUseRig {
    bool Open() noexcept {
        densities[0] = DensityOf(10.0f);
        densities[1] = DensityOf(40.0f);
        resources.sectionUvDensities = Span<const MeshUvDensity>(densities, 2);
        resources.twoSectionLod = 2;
        SetTextures(MaterialAsset, nearTextures);
        SetTextures(FarMaterial, farTextures);
        if (!Begin()) {
            return false;
        }

        ObjectHandle actor;
        component = AddMeshTo<InstancedStaticMeshComponent>(*world, actor, MaterialAsset);
        return !component.IsNull() && ApplyMesh() &&
               Edit([](InstancedStaticMeshComponent& group) noexcept {
                   return group.AddInstance(Transform::Identity()).IsOk();
               });
    }

    bool ApplyMesh() noexcept {
        return Edit([this](InstancedStaticMeshComponent& group) noexcept {
            StaticMeshLoadInfo info(allocator);
            info.materialSlotCount = 2;
            info.renderLodCount = MeshLodCount;
            info.bounds.boxExtent = Vec3d(100.0, 100.0, 100.0);
            info.bounds.sphereRadius = 100.0;
            return info.renderSlotMaterials.TryPushBack(MaterialAsset).IsOk() &&
                   info.renderSlotMaterials.TryPushBack(FarMaterial).IsOk() &&
                   info.lodScreenSizes.TryAppend(Span<const float>(LodSizes, MeshLodCount))
                       .IsOk() &&
                   group.ApplyLoadedMeshInfo(MeshAsset, info).IsOk();
        });
    }

    void SetTextures(AssetId material, Span<const AssetId> textures) noexcept {
        FakeResources::Entry& entry = resources.Ensure(material);
        entry.state = MaterialRenderState::Ready;
        entry.textures = textures;
    }

    template <class Function>
    bool Edit(Function&& function) noexcept {
        return IsTrue(world->With<InstancedStaticMeshComponent>(component, function));
    }

    bool Steps(int32 count) noexcept {
        for (int32 round = 0; round < count; ++round) {
            if (!Step()) {
                return false;
            }
        }

        return true;
    }

    // 한 프레임을 보내고, 쓰는 텍스처를 다시 적지 않았는가다.
    bool StaysQuiet() noexcept {
        recorded.ClearCounts();
        return Steps(2) && recorded.adds + recorded.sets + recorded.moves + recorded.removes == 0;
    }

    MeshUvDensity densities[2];
    AssetId nearTextures[2] = {NearTexture, CommonTexture};
    AssetId farTextures[2] = {FarTexture, CommonTexture};
    ObjectHandle component{};
};

} // namespace render_scene_instance_lod_texture_tests_file

using namespace render_scene_instance_lod_texture_tests_file;

// 먼 LOD만 쓰는 머티리얼의 텍스처도 묶음의 기록에 든다. 나눠 쓰는 텍스처는 가장 큰 계수다. 목록의
// 머티리얼은 재는 사용자다. 재지 않는 사용자가 있으면 텍스처가 모두 전체 상주가 된다.
TEST(WorldIntegration_InstanceLodTexturesAreMeasured) {
    LodTextureRig rig;
    REQUIRE(rig.Open() && rig.Steps(3));
    REQUIRE(rig.recorded.LiveCount() == 1);
    CHECK(rig.recorded.Live()->uses.Size() == 3);
    CHECK(rig.recorded.Measures(NearTexture, 10.0f));
    CHECK(rig.recorded.Measures(FarTexture, 40.0f));
    CHECK(rig.recorded.Measures(CommonTexture, 40.0f));
    for (const AssetId material : {MaterialAsset, FarMaterial}) {
        CHECK(rig.resources.Ensure(material).users > 0);
        CHECK(rig.resources.Ensure(material).unmeasuredUsers == 0);
    }

    CHECK(rig.StaysQuiet());
    REQUIRE(rig.world->DestroyComponent(rig.component));
    REQUIRE(rig.Steps(3));
    CHECK(rig.recorded.LiveCount() == 0);
    CHECK(rig.resources.Ensure(FarMaterial).users == 0);
}

// 늦게 온 LOD와 늦게 준비된 머티리얼의 텍스처는 온 뒤에 더한다.
TEST(WorldIntegration_InstanceLodTexturesFollowArrival) {
    LodTextureRig rig;
    rig.resources.waitingLod = 2;
    REQUIRE(rig.Open() && rig.Steps(3));
    REQUIRE(rig.recorded.LiveCount() == 1);
    CHECK(rig.recorded.Measures(CommonTexture, 10.0f));
    CHECK(rig.recorded.UseOf(FarTexture) == nullptr);
    CHECK(rig.StaysQuiet());

    rig.resources.Ensure(FarMaterial).state = MaterialRenderState::Loading;
    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    REQUIRE(rig.Steps(2));
    rig.resources.Ensure(FarMaterial).state = MaterialRenderState::Ready;
    REQUIRE(rig.Steps(2));
    CHECK(rig.recorded.Measures(FarTexture, 40.0f));
    CHECK(rig.recorded.Measures(CommonTexture, 40.0f));
    CHECK(rig.recorded.LiveCount() == 1 && rig.recorded.removes == 0);
    CHECK(rig.StaysQuiet());
}

// 먼 LOD만 쓰는 머티리얼을 고쳐 저장하면 목록을 다시 적는다.
TEST(WorldIntegration_InstanceLodTexturesFollowMaterialVersion) {
    LodTextureRig rig;
    REQUIRE(rig.Open() && rig.Steps(3));
    const AssetId edited[] = {EditedTexture};
    rig.SetTextures(FarMaterial, edited);
    rig.resources.listedMaterials[0] = FarMaterial;
    REQUIRE(rig.Steps(2));
    CHECK(rig.recorded.Measures(EditedTexture, 40.0f));
    CHECK(rig.recorded.UseOf(FarTexture) == nullptr);
    CHECK(rig.recorded.Measures(CommonTexture, 10.0f));
}

// 먼 LOD만 쓰는 런타임 머티리얼의 텍스처를 바꿔도 다시 적는다. 섹션의 머티리얼을 바꾸면 옛 것은
// 남지 않는다.
TEST(WorldIntegration_InstanceLodTexturesFollowRuntimeMaterial) {
    LodTextureRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    REQUIRE(rig.Open());
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    for (const AssetId texture : {FirstTexture, SecondTexture}) {
        FakeResources::Entry& entry = rig.resources.Ensure(texture);
        entry.textureState = TextureRenderState::Ready;
        entry.dimension = graphics::TextureDimension::Texture2D;
        entry.textureWidth = entry.textureHeight = 64;
    }

    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    auto made = store.Create(ParentAsset);
    REQUIRE(made);
    const RuntimeMaterialId id = made.Value();
    REQUIRE(store.SetTexture(id, parent.Named("Weights"), RuntimeMaterialTexture(FirstTexture)));
    REQUIRE(rig.Steps(3));
    CHECK(rig.recorded.Measures(FarTexture, 40.0f));
    REQUIRE(rig.Edit([id](InstancedStaticMeshComponent& group) noexcept {
        return group.SetRuntimeMaterial(1, id).IsOk();
    }));
    REQUIRE(rig.Steps(4));
    REQUIRE(rig.recorded.LiveCount() == 1);
    CHECK(rig.recorded.Measures(FirstTexture, 40.0f));
    CHECK(rig.recorded.UseOf(FarTexture) == nullptr);

    REQUIRE(store.SetTexture(id, parent.Named("Weights"), RuntimeMaterialTexture(SecondTexture)));
    REQUIRE(rig.Steps(3));
    CHECK(rig.recorded.Measures(SecondTexture, 40.0f));
    CHECK(rig.recorded.UseOf(FirstTexture) == nullptr);
    CHECK(rig.StaysQuiet());
}

} // namespace rocks::test
