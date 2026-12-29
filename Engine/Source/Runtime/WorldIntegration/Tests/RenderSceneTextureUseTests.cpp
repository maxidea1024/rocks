#include "RuntimeMaterialTestSupport.h"
#include "SkinnedMeshTestSupport.h"
#include "TextureUseTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstances.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>

// 장면이 텍스처를 쓰는 크기를 적는 규칙의 시험이다(Docs/Design/TextureStreaming 5.7.4절): 섹션이
// 나눠 쓰는 텍스처, 이동과 배율, 머티리얼 교체와 새 판, 런타임 머티리얼, 인스턴스, 스플라인, 스킨
// 메시, 관찰 지점, 할당 실패.
namespace rocks::test {

namespace render_scene_texture_use_tests_file {

using namespace rocks::test::texture_use_test_support;
using rocks::test::runtime_material_test_support::FirstTexture;
using rocks::test::runtime_material_test_support::ParentAsset;
using rocks::test::runtime_material_test_support::ParentMaterial;
using rocks::test::runtime_material_test_support::SecondTexture;
using rocks::test::skinned_mesh_component_tests_file::HeroAsset;
using rocks::test::skinned_mesh_component_tests_file::SettingsFixture;
using rocks::test::skinned_mesh_component_tests_file::SkinnedAssets;

constexpr AssetId OtherMaterial{Guid{0x5254555300000000ull, 1}};
constexpr AssetId SharedTexture{Guid{0x5254555300000000ull, 2}};
constexpr AssetId OwnTexture{Guid{0x5254555300000000ull, 3}};
constexpr AssetId NextTexture{Guid{0x5254555300000000ull, 4}};
constexpr AssetId DefaultTexture{Guid{0x5254555300000000ull, 5}};

// 정적 메시 하나를 그리는 장면이다. MaterialAsset은 firstTextures를, OtherMaterial은
// otherTextures를 쓴다.
struct StaticUseRig : TextureUseRig {
    bool Open(float density = 10.0f) noexcept {
        densities[0] = DensityOf(density);
        densities[1] = DensityOf(density * 4.0f);
        resources.sectionUvDensities = Span<const MeshUvDensity>(densities, 2);
        SetTextures(MaterialAsset, Span<const AssetId>(firstTextures, 2));
        SetTextures(OtherMaterial, Span<const AssetId>(otherTextures, 2));
        if (!Begin()) {
            return false;
        }

        ObjectHandle actor;
        component = AddMesh(actor);
        return !component.IsNull() && Edit([](StaticMeshComponent& mesh) noexcept {
            mesh.SetMobility(ComponentMobility::Movable);
            return true;
        });
    }

    void SetTextures(AssetId material, Span<const AssetId> textures) noexcept {
        FakeResources::Entry& entry = resources.Ensure(material);
        entry.state = MaterialRenderState::Ready;
        entry.textures = textures;
    }

    template <class Function>
    bool Edit(Function&& function) noexcept {
        return IsTrue(world->With<StaticMeshComponent>(component, function));
    }

    // 메시를 다시 읽은 것처럼 렌더 상태를 다시 만든다. second가 있으면 slot 1의 머티리얼이다.
    bool Reload(AssetId first, AssetId second = {}) noexcept {
        return Edit([&](StaticMeshComponent& mesh) noexcept {
            StaticMeshLoadInfo info(allocator);
            info.materialSlotCount = second.IsNull() ? 1 : 2;
            info.renderLodCount = MeshLodCount;
            return info.renderSlotMaterials.TryPushBack(first).IsOk() &&
                   (second.IsNull() || info.renderSlotMaterials.TryPushBack(second).IsOk()) &&
                   mesh.ApplyLoadedMeshInfo(MeshAsset, info).IsOk();
        });
    }

    bool SetScale(const Vec3d& scale) noexcept {
        return Edit([&scale](StaticMeshComponent& mesh) noexcept {
            return mesh.SetRelativeScale(scale).IsOk();
        });
    }

    bool MoveTo(const Vec3d& location) noexcept {
        return Edit([&location](StaticMeshComponent& mesh) noexcept {
            return mesh.SetRelativeLocation(location).IsOk();
        });
    }

    // 한 프레임을 보내고, 기록자를 한 번도 부르지 않았는가다.
    bool StaysQuiet() noexcept {
        recorded.ClearCounts();
        return Step() && recorded.adds + recorded.sets + recorded.moves + recorded.removes == 0;
    }

    MeshUvDensity densities[2];
    AssetId firstTextures[2] = {SharedTexture, OwnTexture};
    // 비어 있는 칸은 세지 않는다.
    AssetId otherTextures[2] = {SharedTexture, AssetId{}};
    ObjectHandle component{};
};

} // namespace render_scene_texture_use_tests_file

using namespace render_scene_texture_use_tests_file;

// 컴포넌트 하나가 사용자 하나다. 섹션이 나눠 쓰는 텍스처는 가장 큰 계수로 합친다. 배율은 뒤집은
// 축도 절댓값으로 센다. 머티리얼은 크기를 잰다고 알리고 잡는다. 바뀐 것이 없으면 아무것도 부르지
// 않는다.
TEST(WorldIntegration_TextureUsesMergeSections) {
    StaticUseRig rig;
    rig.resources.sectionCount = 2;
    REQUIRE(rig.Open() && rig.Reload(MaterialAsset, OtherMaterial));
    REQUIRE(rig.SetScale(Vec3d(-2.0, 1.0, 0.5)));
    REQUIRE(rig.Step());
    REQUIRE(rig.recorded.LiveCount() == 1);
    CHECK(rig.recorded.Live()->uses.Size() == 2);
    CHECK(rig.recorded.Live()->world == rig.scene->TextureWorld());
    CHECK(rig.recorded.Live()->place.margin == 0.0f);
    CHECK(rig.recorded.Measures(SharedTexture, 80.0f) && rig.recorded.Measures(OwnTexture, 20.0f));
    CHECK(rig.BoundsMatch<StaticMeshComponent>(rig.component));
    CHECK(rig.resources.Find(MaterialAsset)->unmeasuredUsers == 0 &&
          rig.resources.Find(OtherMaterial)->unmeasuredUsers == 0);
    CHECK(rig.StaysQuiet() && rig.StaysQuiet());

    // 큰 계수가 앞 섹션의 것이어도 같다.
    rig.densities[0] = DensityOf(40.0f);
    rig.densities[1] = DensityOf(10.0f);
    REQUIRE(rig.Reload(MaterialAsset, OtherMaterial) && rig.Step() && rig.Step());
    REQUIRE(rig.recorded.LiveCount() == 1);
    CHECK(rig.recorded.Measures(SharedTexture, 80.0f) && rig.recorded.Measures(OwnTexture, 80.0f));
}

// 움직이면 bounds만 바꾸고, 배율이 바뀌면 목록도 다시 적는다. 배율이 0이면 가장 작은 계수다. 부모가
// 움직여도 같다.
TEST(WorldIntegration_TextureUsesFollowTransform) {
    StaticUseRig rig;
    REQUIRE(rig.Open() && rig.Step());
    rig.recorded.ClearCounts();
    REQUIRE(rig.MoveTo(Vec3d(500.0, 0.0, 0.0)) && rig.Step());
    CHECK(rig.recorded.moves == 1 && rig.recorded.sets == 0 && rig.recorded.adds == 0);
    CHECK(rig.BoundsMatch<StaticMeshComponent>(rig.component));

    rig.recorded.ClearCounts();
    REQUIRE(rig.SetScale(Vec3d(3.0, 3.0, 3.0)) && rig.Step());
    CHECK(rig.recorded.sets == 1 && rig.recorded.adds == 0);
    CHECK(rig.recorded.Measures(SharedTexture, 30.0f));
    CHECK(rig.BoundsMatch<StaticMeshComponent>(rig.component));

    REQUIRE(rig.SetScale(Vec3d(0.0, 0.0, 0.0)) && rig.Step());
    const TextureUse* use = rig.recorded.UseOf(SharedTexture);
    REQUIRE(use != nullptr);
    CHECK(use->kind == TextureUseKind::Measured && use->texelFactor > 0.0f &&
          use->texelFactor < 0.001f);
    CHECK(rig.StaysQuiet());
}

// 밀도를 모르는 섹션은 크기를 재지 않은 것이다. 다른 섹션이 같은 텍스처를 재도 그렇다. 머티리얼이
// 없거나 실패한 섹션은 엔진 기본 머티리얼의 텍스처를 쓴다.
TEST(WorldIntegration_TextureUsesWithoutDensity) {
    StaticUseRig rig;
    rig.resources.sectionCount = 2;
    const AssetId defaults[] = {DefaultTexture};
    REQUIRE(rig.Open());
    rig.densities[1] = MeshUvDensity{};
    REQUIRE(rig.Reload(MaterialAsset, OtherMaterial) && rig.Step());
    const TextureUse* shared = rig.recorded.UseOf(SharedTexture);
    REQUIRE(shared != nullptr);
    CHECK(shared->kind == TextureUseKind::FullMips && rig.recorded.Measures(OwnTexture, 10.0f));

    rig.resources.Ensure(EngineDefaultSurfaceMaterialId).textures = defaults;
    rig.resources.Ensure(OtherMaterial).state = MaterialRenderState::Failed;
    REQUIRE(rig.Reload(AssetId{}, OtherMaterial) && rig.Step() && rig.Step());
    REQUIRE(rig.recorded.LiveCount() == 1);
    CHECK(rig.recorded.Live()->uses.Size() == 1 && rig.recorded.UseOf(DefaultTexture) != nullptr);
}

// 머티리얼이 읽는 UV 채널의 밀도를 배율로 나눈다: UV를 넷으로 늘여 읽으면 텍스처의 1/4만 있어도
// 같은 선명도다. 읽지 않는 텍스처는 적지 않는다.
TEST(WorldIntegration_TextureUsesMaterialScales) {
    StaticUseRig rig;
    const MaterialTextureScale scales[] = {{0, 0, 4.0}, {1, 2, 0.5}};
    FakeResources::Entry& entry = rig.resources.Ensure(MaterialAsset);
    entry.textureScales = Span<const MaterialTextureScale>(scales, 2);
    REQUIRE(rig.Open());
    rig.densities[0].localUvDensities[2] = 7.0f;
    REQUIRE(rig.Reload(MaterialAsset) && rig.Step() && rig.Step());
    CHECK(rig.recorded.Measures(SharedTexture, 2.5f) && rig.recorded.Measures(OwnTexture, 14.0f));

    // 한 텍스처를 두 채널로 읽으면 큰 계수다. 나머지 텍스처는 읽지 않는다.
    const MaterialTextureScale twice[] = {{0, 2, 1.0}, {0, 0, 1.0}};
    rig.resources.Ensure(MaterialAsset).textureScales = Span<const MaterialTextureScale>(twice, 2);
    REQUIRE(rig.Reload(MaterialAsset) && rig.Step() && rig.Step());
    CHECK(rig.recorded.Measures(SharedTexture, 10.0f) && rig.recorded.UseOf(OwnTexture) == nullptr);

    // 배율을 모르거나, 메시가 재지 않은 채널이나 없는 채널로 읽으면 모든 mip이 필요하다.
    for (const MaterialTextureScale& unknown :
         {MaterialTextureScale{0, 0, 0.0}, MaterialTextureScale{0, 1, 1.0},
          MaterialTextureScale{0, MeshUvDensityChannels, 1.0}, MaterialTextureScale{0, 7, 1.0}}) {
        const MaterialTextureScale both[] = {{0, 0, 1.0}, unknown};
        rig.resources.Ensure(MaterialAsset).textureScales =
            Span<const MaterialTextureScale>(both, 2);
        REQUIRE(rig.Reload(MaterialAsset) && rig.Step() && rig.Step());
        const TextureUse* use = rig.recorded.UseOf(SharedTexture);
        REQUIRE(use != nullptr);
        CHECK(use->kind == TextureUseKind::FullMips);
    }
}

// 머티리얼이 표면을 bounds 밖으로 밀 수 있는 만큼을 자리에 적는다. 섹션마다의 최댓값이고, 변위만
// 물체의 배율을 따른다. 스트리밍 거리 배율은 표면을 밀지 않으므로 넣지 않는다.
TEST(WorldIntegration_TextureUsesMarginFollowsMaterials) {
    StaticUseRig rig;
    rig.resources.sectionCount = 2;
    REQUIRE(rig.Open());
    rig.resources.Ensure(MaterialAsset).worldOffsetReach = 10.0f;
    rig.resources.Ensure(MaterialAsset).displacementReach = 3.0f;
    rig.resources.Ensure(OtherMaterial).worldOffsetReach = 4.0f;
    rig.resources.Ensure(OtherMaterial).displacementReach = 5.0f;
    REQUIRE(rig.Edit([](StaticMeshComponent& mesh) noexcept {
        return mesh.SetStreamingDistanceMultiplier(7.0f).IsOk();
    }));
    REQUIRE(rig.Reload(MaterialAsset, OtherMaterial) && rig.SetScale(Vec3d(1.0, -2.0, 0.5)));
    REQUIRE(rig.Step() && rig.Step());
    REQUIRE(rig.recorded.LiveCount() == 1);
    const auto margin = [&rig]() noexcept { return rig.recorded.Live()->place.margin; };
    CHECK(margin() == 10.0f + 5.0f * 2.0f);
    CHECK(rig.StaysQuiet());

    REQUIRE(rig.SetScale(Vec3d(3.0, 3.0, 3.0)) && rig.Step());
    CHECK(margin() == 10.0f + 5.0f * 3.0f);
    CHECK(rig.BoundsMatch<StaticMeshComponent>(rig.component));

    // 머티리얼을 고쳐 저장하면 물체가 그대로여도 자리를 다시 적는다.
    rig.resources.Ensure(MaterialAsset).worldOffsetReach = 0.0f;
    rig.resources.listedMaterials[0] = MaterialAsset;
    rig.recorded.ClearCounts();
    REQUIRE(rig.Step());
    CHECK(rig.recorded.moves == 1 && margin() == 4.0f + 5.0f * 3.0f);

    // 적지 못하면 다음 프레임에 다시 적는다.
    rig.resources.Ensure(OtherMaterial).displacementReach = 0.0f;
    rig.resources.listedMaterials[0] = OtherMaterial;
    rig.recorded.failure = ErrorCode::OutOfMemory;
    REQUIRE(rig.Step());
    rig.recorded.failure = ErrorCode::None;
    REQUIRE(rig.Step());
    CHECK(margin() == 4.0f + 3.0f * 3.0f);
    CHECK(rig.StaysQuiet());

    // 아주 커도 기록할 수 있는 값이다.
    rig.resources.Ensure(OtherMaterial).displacementReach = NumericLimits<float>::Max();
    rig.resources.listedMaterials[0] = OtherMaterial;
    REQUIRE(rig.Step());
    CHECK(margin() == NumericLimits<float>::Max());
}

// 스트리밍 거리 배율을 곱한다. 크기를 정하는 데서 빼 둔 컴포넌트도 쓴다는 것은 적는다: 적지 않으면
// 아무도 쓰지 않는 텍스처로 보여 가장 작은 mip으로 내려간다. 컴포넌트를 부수거나 연결을 떼면
// 사용자도 사라진다.
TEST(WorldIntegration_TextureUsesComponentSettings) {
    StaticUseRig rig;
    REQUIRE(rig.Open());
    // 이미 적은 뒤에 바꾼 배율도 다시 적는다.
    for (const float multiplier : {4.0f, 2.5f}) {
        REQUIRE(rig.Edit([multiplier](StaticMeshComponent& mesh) noexcept {
            return mesh.SetStreamingDistanceMultiplier(multiplier).IsOk();
        }));
        REQUIRE(rig.Step() && rig.Step());
        CHECK(rig.recorded.Measures(SharedTexture, 10.0f * multiplier));
    }

    REQUIRE(rig.Edit([](StaticMeshComponent& mesh) noexcept {
        mesh.SetIgnoreInstanceForTextureStreaming(true);
        return true;
    }));
    REQUIRE(rig.Step() && rig.Step());
    REQUIRE(rig.recorded.LiveCount() == 1 && rig.recorded.Live()->uses.Size() == 2);
    for (const TextureUse& use : rig.recorded.Live()->uses) {
        CHECK(use.kind == TextureUseKind::Ignored);
    }

    REQUIRE(rig.Edit([](StaticMeshComponent& mesh) noexcept {
        mesh.SetIgnoreInstanceForTextureStreaming(false);
        return true;
    }));
    REQUIRE(rig.Step() && rig.Step());
    CHECK(rig.recorded.LiveCount() == 1 && rig.recorded.Measures(SharedTexture, 25.0f));

    REQUIRE(rig.world->DestroyComponent(rig.component));
    REQUIRE(rig.Step() && rig.Step());
    CHECK(rig.recorded.LiveCount() == 0);

    ObjectHandle actor;
    rig.component = rig.AddMesh(actor);
    REQUIRE(!rig.component.IsNull() && rig.Step());
    CHECK(rig.recorded.LiveCount() == 1);
    REQUIRE(rig.scene->AttachConnection(nullptr));
    CHECK(rig.recorded.LiveCount() == 0);
}

// 새 머티리얼을 기다리는 동안 화면에 있는 옛 모습의 기록이 남고 움직임도 따라간다. 새것을 보내면 새
// 기록만 남는다.
TEST(WorldIntegration_TextureUsesReplaceMaterial) {
    StaticUseRig rig;
    REQUIRE(rig.Open() && rig.Step());
    rig.resources.Ensure(OtherMaterial).state = MaterialRenderState::Loading;
    rig.otherTextures[0] = NextTexture;
    REQUIRE(rig.Reload(OtherMaterial) && rig.Step());
    REQUIRE(rig.recorded.LiveCount() == 1);
    CHECK(rig.recorded.UseOf(SharedTexture) != nullptr);
    REQUIRE(rig.MoveTo(Vec3d(0.0, 70.0, 0.0)) && rig.Step());
    CHECK(rig.BoundsMatch<StaticMeshComponent>(rig.component));

    rig.resources.Ensure(OtherMaterial).state = MaterialRenderState::Ready;
    REQUIRE(rig.Step() && rig.Step());
    REQUIRE(rig.recorded.LiveCount() == 1);
    CHECK(rig.recorded.UseOf(SharedTexture) == nullptr &&
          rig.recorded.Measures(NextTexture, 10.0f));
    CHECK(rig.StaysQuiet());
}

// LOD를 바꾸려다 되돌아오면 앞 모습의 기록이 그대로다.
TEST(WorldIntegration_TextureUsesRestoreLod) {
    StaticUseRig rig;
    REQUIRE(rig.Open() && rig.Step());
    rig.resources.waitingLod = 1;
    const auto force = [&rig](int32 lod) noexcept {
        return rig.Edit([lod](StaticMeshComponent& mesh) noexcept {
            return mesh.SetForcedLodModel(lod + 1).IsOk();
        });
    };
    rig.recorded.ClearCounts();
    REQUIRE(force(1) && rig.Step() && rig.Step());
    CHECK(rig.recorded.LiveCount() == 1 && rig.recorded.removes == 0);
    REQUIRE(force(0) && rig.Step());
    CHECK(rig.recorded.LiveCount() == 1 && rig.recorded.removes == 0 && rig.recorded.adds == 0);
    // 되살린 뒤에도 움직임을 따라간다.
    REQUIRE(rig.MoveTo(Vec3d(0.0, 0.0, 90.0)) && rig.Step());
    CHECK(rig.BoundsMatch<StaticMeshComponent>(rig.component));
}

// 머티리얼을 고쳐 저장해 텍스처가 바뀌면 목록을 다시 적는다. 텍스처 칸만 다시 채운 것도 같다. 쓰지
// 않는 머티리얼의 새 판에는 아무것도 하지 않는다.
TEST(WorldIntegration_TextureUsesFollowMaterialVersion) {
    StaticUseRig rig;
    REQUIRE(rig.Open() && rig.Step());
    const AssetId edited[] = {NextTexture};
    rig.SetTextures(MaterialAsset, edited);
    rig.resources.listedMaterials[0] = MaterialAsset;
    REQUIRE(rig.Step());
    CHECK(rig.recorded.Measures(NextTexture, 10.0f) && rig.recorded.Live()->uses.Size() == 1);

    const AssetId refilled[] = {OwnTexture, NextTexture};
    rig.SetTextures(MaterialAsset, refilled);
    rig.resources.refilledMaterials[0] = MaterialAsset;
    REQUIRE(rig.Step());
    CHECK(rig.recorded.Measures(OwnTexture, 10.0f) && rig.recorded.Live()->uses.Size() == 2);

    rig.recorded.ClearCounts();
    rig.resources.refilledMaterials[0] = OtherMaterial;
    REQUIRE(rig.Step());
    CHECK(rig.recorded.sets == 0);
}

// 런타임 머티리얼의 텍스처를 바꾸면 프리미티브를 다시 보내지 않고 목록만 다시 적는다. 읽는 중인
// 텍스처는 보일 때 든다. 텍스처의 배율과 무관한 숫자 값은 목록을 바꾸지 않는다.
TEST(WorldIntegration_TextureUsesFollowRuntimeMaterial) {
    StaticUseRig rig;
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
    REQUIRE(rig.Edit([id](StaticMeshComponent& mesh) noexcept {
        return mesh.SetRuntimeMaterial(0, id).IsOk();
    }));
    REQUIRE(rig.Step() && rig.Step());
    REQUIRE(rig.recorded.LiveCount() == 1);
    CHECK(rig.recorded.Measures(FirstTexture, 10.0f));

    rig.recorded.ClearCounts();
    REQUIRE(store.SetScalar(id, parent.Named("Wetness"), 0.75f) && rig.Step());
    CHECK(rig.recorded.sets == 0);

    // 좌표에 곱하는 값은 배율이다. 프리미티브를 다시 보내지 않고 목록만 다시 적는다.
    REQUIRE(parent.TileWeightsByWetness());
    REQUIRE(store.SetScalar(id, parent.Named("Wetness"), 2.0f) && rig.Step() && rig.Step());
    CHECK(rig.recorded.sets == 1 && rig.recorded.Measures(FirstTexture, 5.0f));
    REQUIRE(store.SetScalar(id, parent.Named("Wetness"), 1.0f) && rig.Step() && rig.Step());
    CHECK(rig.recorded.Measures(FirstTexture, 10.0f));
    rig.recorded.ClearCounts();

    rig.resources.Ensure(SecondTexture).textureState = TextureRenderState::Loading;
    REQUIRE(store.SetTexture(id, parent.Named("Weights"), RuntimeMaterialTexture(SecondTexture)));
    REQUIRE(rig.Step());
    CHECK(rig.recorded.UseOf(SecondTexture) == nullptr);
    rig.resources.Ensure(SecondTexture).textureState = TextureRenderState::Ready;
    REQUIRE(rig.Step() && rig.Step());
    CHECK(rig.recorded.Measures(SecondTexture, 10.0f) &&
          rig.recorded.UseOf(FirstTexture) == nullptr);
    CHECK(rig.recorded.adds == 0 && rig.recorded.removes == 0);

    // 부모가 표면을 미는 거리가 바뀌면 자리의 여유를 다시 적는다.
    CHECK(rig.recorded.Live()->place.margin == 0.0f);
    rig.resources.Ensure(ParentAsset).worldOffsetReach = 6.0f;
    rig.resources.listedMaterials[0] = ParentAsset;
    REQUIRE(rig.Step() && rig.Step());
    CHECK(rig.recorded.Live()->place.margin == 6.0f);
}

// 인스턴스는 가장 큰 배율을 곱하고, 알리지 않아도 바뀐 bounds와 배율을 같은 프레임에 적는다.
// 묶음으로 넣은 것도 같다.
TEST(WorldIntegration_TextureUsesInstanced) {
    StaticUseRig rig;
    REQUIRE(rig.Open());
    REQUIRE(rig.world->DestroyComponent(rig.component));
    ObjectHandle actor;
    const ObjectHandle component =
        rig.AddMeshTo<InstancedStaticMeshComponent>(*rig.world, actor, MaterialAsset);
    REQUIRE(!component.IsNull());
    const auto edit = [&](auto&& function) noexcept {
        return IsTrue(rig.world->With<InstancedStaticMeshComponent>(component, function));
    };
    const auto placed = [](double x, const Vec3d& scale) noexcept {
        return Transform(Quatd::Identity(), Vec3d(x, 0.0, 0.0), scale);
    };
    REQUIRE(edit([&](InstancedStaticMeshComponent& ism) noexcept {
        ism.SetMobility(ComponentMobility::Movable);
        return ism.AddInstance(placed(0.0, Vec3d::One())).IsOk() &&
               ism.AddInstance(placed(100.0, Vec3d(1.0, -3.0, 1.0))).IsOk() &&
               ism.SetRelativeScale(Vec3d(2.0, 2.0, 2.0)).IsOk();
    }));
    REQUIRE(rig.Step() && rig.Step());
    REQUIRE(rig.recorded.LiveCount() == 1);
    CHECK(rig.recorded.Measures(SharedTexture, 60.0f));
    CHECK(rig.BoundsMatch<InstancedStaticMeshComponent>(component));
    CHECK(rig.StaysQuiet());

    REQUIRE(edit([&](InstancedStaticMeshComponent& ism) noexcept {
        return ism.AddInstance(placed(5000.0, Vec3d::One())).IsOk() && ism.RemoveInstance(1).IsOk();
    }));
    REQUIRE(rig.Step());
    CHECK(rig.recorded.Measures(SharedTexture, 20.0f));
    CHECK(rig.BoundsMatch<InstancedStaticMeshComponent>(component));

    Array<InstancedStaticMeshInstanceData> many(rig.allocator);
    for (int32 index = 0; index < 4; ++index) {
        InstancedStaticMeshInstanceData data;
        data.transform = placed(index * 10.0, Vec3d(1.0, 1.0, 1.0 + index));
        REQUIRE(many.TryPushBack(data));
    }

    InstancedStaticMeshInstances batch(rig.allocator);
    REQUIRE(batch.Assign(Move(many), Array<float>(rig.allocator), 0));
    CHECK(batch.LargestScale() == 4.0f);
    REQUIRE(edit([&](InstancedStaticMeshComponent& ism) noexcept {
        return ism.SetInstances(Move(batch)).IsOk() && ism.LargestInstanceScale() == 4.0f;
    }));
    REQUIRE(rig.Step());
    CHECK(rig.recorded.Measures(SharedTexture, 80.0f));
    CHECK(rig.BoundsMatch<InstancedStaticMeshComponent>(component));
    REQUIRE(edit([](InstancedStaticMeshComponent& ism) noexcept {
        return ism.ClearInstances().IsOk() && ism.LargestInstanceScale() == 0.0f;
    }));
    REQUIRE(rig.Step());
}

// 스플라인 메시는 늘어난 만큼 곱하고, 곡선만 바꿔도 다시 적는다.
TEST(WorldIntegration_TextureUsesSpline) {
    StaticUseRig rig;
    REQUIRE(rig.Open());
    REQUIRE(rig.world->DestroyComponent(rig.component));
    auto spawned = rig.world->SpawnActor<SceneActor>();
    REQUIRE(spawned);
    auto added = rig.world->AddComponent<SplineMeshComponent>(spawned.Value());
    REQUIRE(added);
    const ObjectHandle component = added.Value();
    const auto edit = [&](auto&& function) noexcept {
        return IsTrue(rig.world->With<SplineMeshComponent>(component, function));
    };
    // Static(기본값)은 게임이 시작된 뒤 메시를 바꾸지 못한다.
    REQUIRE(edit([](SplineMeshComponent& mesh) noexcept {
        mesh.SetMobility(ComponentMobility::Movable);
        return true;
    }));
    REQUIRE(SetTestMesh(*rig.world, rig.allocator, component, MaterialAsset));
    REQUIRE(edit([&](SplineMeshComponent& mesh) noexcept {
        StaticMeshLoadInfo info(rig.allocator);
        info.materialSlotCount = 1;
        info.renderLodCount = MeshLodCount;
        info.bounds.origin = Vec3d(50.0, 0.0, 0.0);
        info.bounds.boxExtent = Vec3d(50.0, 20.0, 5.0);
        info.bounds.sphereRadius = info.bounds.boxExtent.Length();
        info.sourceBounds = info.bounds;
        return info.renderSlotMaterials.TryPushBack(MaterialAsset).IsOk() &&
               mesh.ApplyLoadedMeshInfo(MeshAsset, info).IsOk() &&
               mesh.SetStartTangent(Vec3d(400.0, 0.0, 0.0)).IsOk() &&
               mesh.SetEndTangent(Vec3d(400.0, 0.0, 0.0)).IsOk() &&
               mesh.SetEndPosition(Vec3d(400.0, 0.0, 0.0)).IsOk();
    }));
    REQUIRE(rig.Step() && rig.Step());
    REQUIRE(rig.recorded.LiveCount() == 1);
    CHECK(rig.recorded.Measures(SharedTexture, 40.0f));
    CHECK(rig.BoundsMatch<SplineMeshComponent>(component));
    CHECK(rig.StaysQuiet());

    REQUIRE(edit([](SplineMeshComponent& mesh) noexcept {
        return mesh.SetEndScale(Vec2d(1.0, -7.0)).IsOk();
    }));
    REQUIRE(rig.Step());
    CHECK(rig.recorded.Measures(SharedTexture, 70.0f));
    CHECK(rig.BoundsMatch<SplineMeshComponent>(component));
}

// 스킨 메시도 컴포넌트 하나가 사용자 하나이고 자세가 바꾼 bounds를 따라간다.
TEST(WorldIntegration_TextureUsesSkinned) {
    StaticUseRig rig;
    REQUIRE(rig.Open());
    REQUIRE(rig.world->DestroyComponent(rig.component));
    SettingsFixture settings(rig.allocator, rig.types);
    SkinnedAssets assets(rig);
    REQUIRE(settings.ready && assets.ready);
    auto lods = assets.ReadWithLods(rig.allocator, 1);
    auto spawned = rig.world->SpawnActor<SceneActor>();
    REQUIRE(lods && spawned);
    auto added = rig.world->AddComponent<SkeletalMeshComponent>(spawned.Value());
    REQUIRE(added);
    const ObjectHandle mesh = added.Value();
    const auto edit = [&](auto&& function) noexcept {
        return IsTrue(rig.world->With<SkeletalMeshComponent>(mesh, function));
    };
    REQUIRE(edit([&](SkeletalMeshComponent& component) noexcept {
        SoftObjectRef<SkinnedAsset> hero(rig.allocator);
        SoftObjectRef<MaterialBase> material(rig.allocator);
        material.asset = MaterialAsset;
        return hero.TryAssign(HeroAsset, {}).IsOk() && component.SetSkinnedAsset(hero).IsOk() &&
               component.ApplyLoadedSkinnedMesh(HeroAsset, lods).IsOk() &&
               component.SetMaterial(0, material).IsOk() &&
               component.SetStreamingDistanceMultiplier(3.0f).IsOk();
    }));
    REQUIRE(rig.Step() && rig.Step());
    REQUIRE(rig.recorded.LiveCount() == 1);
    CHECK(rig.recorded.Measures(SharedTexture, 30.0f));
    CHECK(rig.BoundsMatch<SkeletalMeshComponent>(mesh));
    REQUIRE(edit([](SkeletalMeshComponent& component) noexcept {
        return component.SetStreamingDistanceMultiplier(5.0f).IsOk();
    }));
    REQUIRE(rig.Step() && rig.Step());
    CHECK(rig.recorded.Measures(SharedTexture, 50.0f));
    REQUIRE(edit([](SkeletalMeshComponent& component) noexcept {
        return component.SetRelativeLocation(Vec3d(0.0, 300.0, 0.0)).IsOk();
    }));
    REQUIRE(rig.Step());
    CHECK(rig.BoundsMatch<SkeletalMeshComponent>(mesh));

    // leader의 bounds를 쓰는 follower는 움직였다고 알리지 않고 bounds만 바뀐다.
    auto second = rig.world->AddComponent<SkeletalMeshComponent>(spawned.Value());
    REQUIRE(second);
    const ObjectHandle follower = second.Value();
    REQUIRE(IsTrue(rig.world->With<SkeletalMeshComponent>(
        follower, [&](SkeletalMeshComponent& component) noexcept {
            SoftObjectRef<SkinnedAsset> hero(rig.allocator);
            SoftObjectRef<MaterialBase> material(rig.allocator);
            material.asset = MaterialAsset;
            component.SetUseBoundsFromLeaderPoseComponent(true);
            return hero.TryAssign(HeroAsset, {}).IsOk() && component.SetSkinnedAsset(hero).IsOk() &&
                   component.ApplyLoadedSkinnedMesh(HeroAsset, lods).IsOk() &&
                   component.SetMaterial(0, material).IsOk() &&
                   component.SetRelativeLocation(Vec3d(900.0, 0.0, 0.0)).IsOk() &&
                   component.SetLeaderPoseComponent(mesh).IsOk();
        })));
    REQUIRE(rig.Step() && rig.Step());
    REQUIRE(rig.recorded.LiveCount() == 2);
    // follower의 사용자 번호다(leader를 다시 만들면 순서가 바뀔 수 있어 bounds로 찾는다).
    const auto followed = [&]() noexcept {
        return rig.BoundsMatch<SkeletalMeshComponent>(follower, 0) ||
               rig.BoundsMatch<SkeletalMeshComponent>(follower, 1);
    };
    CHECK(followed());
    Box<double> before[2] = {rig.recorded.Live(0)->place.bounds,
                             rig.recorded.Live(1)->place.bounds};
    REQUIRE(edit([](SkeletalMeshComponent& component) noexcept {
        return component.SetBoundsScale(3.0f).IsOk();
    }));
    REQUIRE(rig.Step() && rig.Step());
    REQUIRE(rig.recorded.LiveCount() == 2);
    CHECK(followed() && !rig.BoundsMatch<SkeletalMeshComponent>(follower, 0) ==
                            rig.BoundsMatch<SkeletalMeshComponent>(follower, 1));
    for (const Box<double>& bounds : before) {
        CHECK(rig.recorded.Live(0)->place.bounds.max != bounds.max &&
              rig.recorded.Live(1)->place.bounds.max != bounds.max);
    }
}

// 기록하지 못하면 앞의 기록이 남고 다음 프레임에 다시 한다. 그리는 것은 그대로다. 끝낸 기록자는
// 조용히 넘어간다. 계속 실패해도 로그는 다시 성공할 때까지 한 번이다.
TEST(WorldIntegration_TextureUsesRetryAfterFailure) {
    // sink는 LogSystem보다 먼저 선언한다(LogSystem이 먼저 소멸해야 한다).
    RenderSceneWarnings warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    StaticUseRig rig;
    REQUIRE(rig.Open());
    rig.recorded.failure = ErrorCode::OutOfMemory;
    REQUIRE(rig.Step() && rig.Step());
    CHECK(rig.recorded.LiveCount() == 0 && rig.recorded.adds == 2);
    (void)logs.Pump();
    CHECK(warnings.textureUseErrors == 1);
    CHECK(rig.scene->LivePrimitives() == 1);
    rig.recorded.failure = ErrorCode::None;
    REQUIRE(rig.Step());
    CHECK(rig.recorded.Measures(SharedTexture, 10.0f));

    rig.recorded.failure = ErrorCode::OutOfMemory;
    REQUIRE(rig.SetScale(Vec3d(2.0, 2.0, 2.0)) && rig.Step());
    CHECK(rig.recorded.Measures(SharedTexture, 10.0f));
    rig.recorded.failure = ErrorCode::None;
    REQUIRE(rig.Step());
    CHECK(rig.recorded.Measures(SharedTexture, 20.0f));
    CHECK(rig.StaysQuiet());

    // 자리만 바꾸다 실패해도 다음 프레임에 다시 적는다.
    rig.recorded.failure = ErrorCode::OutOfMemory;
    REQUIRE(rig.MoveTo(Vec3d(500.0, 0.0, 0.0)) && rig.Step());
    CHECK(!rig.BoundsMatch<StaticMeshComponent>(rig.component));
    rig.recorded.failure = ErrorCode::None;
    REQUIRE(rig.Step());
    CHECK(rig.BoundsMatch<StaticMeshComponent>(rig.component));
    CHECK(rig.StaysQuiet());

    rig.recorded.failure = ErrorCode::ShuttingDown;
    REQUIRE(rig.SetScale(Vec3d(4.0, 4.0, 4.0)) && rig.Step());
    CHECK(rig.recorded.Measures(SharedTexture, 20.0f));
    (void)logs.Pump();
    CHECK(warnings.textureUseErrors == 3);
}

// 크기를 재지 않는 쓰임(데칼, 후처리 등)이 있는 동안에만 머티리얼을 그 종류로 하나 더 잡는다.
// 상주 목표만 바꾸므로 렌더러의 제거를 기다리지 않고 바로 놓는다. 남은 채 연결을 닫아도 돌려준다.
TEST(WorldIntegration_TextureUsesUnmeasuredMaterialUser) {
    StaticUseRig rig;
    REQUIRE(rig.Open() && rig.Step());
    const FakeResources::Entry& material = *rig.resources.Find(MaterialAsset);
    REQUIRE(material.users == 1 && material.unmeasuredUsers == 0);
    for (uint32 user = 0; user < 2; ++user) {
        REQUIRE(rig.connection->UseMaterial(MaterialAsset));
        CHECK(material.users == 2 && material.unmeasuredUsers == 1);
    }

    rig.connection->UnuseMaterial(MaterialAsset);
    CHECK(material.users == 2 && material.unmeasuredUsers == 1);
    rig.connection->UnuseMaterial(MaterialAsset);
    CHECK(material.users == 1 && material.unmeasuredUsers == 0);

    REQUIRE(rig.connection->UseMaterial(MaterialAsset));
    REQUIRE(rig.scene->AttachConnection(nullptr));
    rig.world.Reset();
    rig.connection.Reset();
    CHECK(material.users == 0 && material.unmeasuredUsers == 0);
}

// 관찰 지점은 붙은 모든 World의 view에서 모은다. 다시 그리지 않은 view는 앞 값이 남고, 떼어진
// World의 것과 그릴 것이 없는 view는 빠진다.
TEST(WorldIntegration_TextureViewpointsCollectWorlds) {
    TextureUseRig rig;
    REQUIRE(rig.Begin() && rig.AttachSecondWorld());
    CHECK(rig.connection->TextureViewpoints().IsEmpty());
    render::ViewDesc views[3];
    for (uint32 index = 0; index < 3; ++index) {
        views[index].id = render::ViewId{SlotHandle{index, 1}};
        views[index].cameraLocation = Vec3d(index * 100.0, 0.0, 0.0);
        views[index].renderSize = IntVec2(800 + static_cast<int32>(index), 600);
    }

    REQUIRE(rig.scene->SetStreamingViews(Span<const render::ViewDesc>(views, 2)));
    REQUIRE(rig.secondScene->SetStreamingViews(Span<const render::ViewDesc>(views + 2, 1)));
    REQUIRE(rig.connection->TextureViewpoints().Size() == 3);
    CHECK(rig.connection->TextureViewpoints()[2].sampleWidth == 802.0f);
    // 관찰 지점과 사용자는 같은 번호로 자기 World를 말한다.
    const uint32 firstWorld = rig.scene->TextureWorld();
    const uint32 secondWorld = rig.secondScene->TextureWorld();
    CHECK(firstWorld != secondWorld);
    CHECK(rig.connection->TextureViewpoints()[0].world == firstWorld &&
          rig.connection->TextureViewpoints()[1].world == firstWorld &&
          rig.connection->TextureViewpoints()[2].world == secondWorld);

    // 첫 view만 남기고 둘째만 다시 그린다.
    rig.scene->KeepLodView(views[0].id);
    views[1].cameraLocation = Vec3d(0.0, 7.0, 0.0);
    REQUIRE(rig.scene->SetStreamingViews(Span<const render::ViewDesc>(views + 1, 1)));
    REQUIRE(rig.scene->TextureViewpoints().Size() == rig.scene->LodViews().Size());
    REQUIRE(rig.connection->TextureViewpoints().Size() == 3);
    CHECK(rig.connection->TextureViewpoints()[0].position == views[0].cameraLocation &&
          rig.connection->TextureViewpoints()[1].position == views[1].cameraLocation);

    // 남기지 않은 view는 사라진다. 그릴 것이 없는 view는 자리만 있고 모으지 않는다.
    views[1].renderSize = IntVec2(0, 0);
    REQUIRE(rig.scene->SetStreamingViews(Span<const render::ViewDesc>(views + 1, 1)));
    CHECK(rig.scene->TextureViewpoints().Size() == 1);
    CHECK(rig.connection->TextureViewpoints().Size() == 1);
    REQUIRE(rig.secondScene->AttachConnection(nullptr));
    CHECK(rig.connection->TextureViewpoints().IsEmpty());
}

} // namespace rocks::test
