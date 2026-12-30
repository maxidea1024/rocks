#include "RuntimeMaterialTestSupport.h"
#include "TextureUseTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <RenderData/RenderVirtualTextureTileSettings.h>
#include <TestSupport/Test.h>

// 가상 텍스처의 페이지에 그리는 메시가 텍스처를 쓰는 크기를 적고, 텍스처가 선명해지면 다시 그리게
// 하는 시험이다(Docs/Design/TextureStreaming 5.10.6절 TS3f2): 볼륨과 타일 설정, 컴포넌트의 값, LOD
// 목록, 머티리얼의 출력, 다시 그리는 횟수, 놓기와 기록 실패.
namespace rocks::test {

namespace render_scene_page_texture_tests_file {

using namespace rocks::test::texture_use_test_support;
using rocks::test::runtime_material_test_support::FirstTexture;
using rocks::test::runtime_material_test_support::ParentAsset;
using rocks::test::runtime_material_test_support::ParentMaterial;
using rocks::test::runtime_material_test_support::SecondTexture;

constexpr AssetId Ground{Guid{0x5250415400000000ull, 1}};
constexpr AssetId OtherGround{Guid{0x5250415400000000ull, 2}};
constexpr AssetId BaseTexture{Guid{0x5250415400000000ull, 3}};
constexpr AssetId DetailTexture{Guid{0x5250415400000000ull, 4}};
constexpr AssetId CoarseMaterial{Guid{0x5250415400000000ull, 5}};
constexpr AssetId CoarseTexture{Guid{0x5250415400000000ull, 6}};
// 200 m 볼륨을 256 × 256 타일로 나눈 texel의 길이(cm)다.
constexpr double PlainTexel = 20000.0 / 65536.0;
// 밀도 10으로 그 texel에 그리는 크기다.
constexpr double PlainSize = 10.0 / PlainTexel;

// 가상 텍스처 Ground에 그리는 정적 메시 하나가 있는 장면이다.
struct PageUseRig : TextureUseRig {
    bool Open(float density = 10.0f) noexcept {
        densities[0] = DensityOf(density);
        densities[1] = DensityOf(density);
        resources.sectionUvDensities = Span<const MeshUvDensity>(densities, 2);
        SetTextures(MaterialAsset, Span<const AssetId>(baseTextures, 2));
        SetTextures(CoarseMaterial, Span<const AssetId>(coarseTextures, 1));
        if (!Begin()) {
            return false;
        }

        ObjectHandle actor;
        component = AddMesh(actor);
        return !component.IsNull() && Edit([](StaticMeshComponent& mesh) noexcept {
            mesh.SetMobility(ComponentMobility::Movable);
            return true;
        }) && Paint(Ground);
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

    // 컴포넌트가 texture에 그리게 한다. null이면 어디에도 그리지 않는다.
    bool Paint(AssetId texture) noexcept {
        return Edit([&](StaticMeshComponent& mesh) noexcept {
            SoftObjectRef<Object> reference(allocator);
            reference.asset = texture;
            return mesh
                .SetVirtualTextures(
                    Span<const SoftObjectRef<Object>>(&reference, texture.IsNull() ? 0 : 1))
                .IsOk();
        });
    }

    // slot 1의 머티리얼이 CoarseMaterial인 메시로 바꾼다. LOD 2만 section이 둘이다.
    bool UseCoarseLod() noexcept {
        resources.twoSectionLod = 2;
        return Edit([&](StaticMeshComponent& mesh) noexcept {
            StaticMeshLoadInfo info(allocator);
            info.materialSlotCount = 2;
            info.renderLodCount = MeshLodCount;
            return info.renderSlotMaterials.TryPushBack(MaterialAsset).IsOk() &&
                   info.renderSlotMaterials.TryPushBack(CoarseMaterial).IsOk() &&
                   mesh.ApplyLoadedMeshInfo(MeshAsset, info).IsOk();
        });
    }

    // 크기가 x × y cm이고 texture를 담는 볼륨의 값이다.
    render::RenderVirtualTextureVolumeDesc Volume(double x, double y,
                                                  AssetId texture = Ground) const noexcept {
        render::RenderVirtualTextureVolumeDesc desc;
        desc.texture = render::RenderVirtualTextureId{texture};
        desc.localToWorld.translation = Vec3d(-10000.0, -10000.0, -10000.0);
        desc.localToWorld.scale = Vec3d(x, y, 20000.0);
        desc.order = 1;
        return desc;
    }

    render::RenderVirtualTextureVolumeId
    Add(const render::RenderVirtualTextureVolumeDesc& desc) noexcept {
        render::RenderVirtualTextureVolumeDesc made = desc;
        made.order = scene->NextVirtualTextureVolumeOrder();
        auto added = scene->AddVirtualTextureVolume(made);
        return added ? added.Value() : render::RenderVirtualTextureVolumeId{};
    }

    // 한 프레임을 보내고 실린 다시 그리기를 센다.
    bool Next(bool accepted = true) noexcept {
        RenderSceneFrame frame;
        if (!Frame(frame)) {
            return false;
        }

        invalidates = 0;
        for (const render::RendererFramePacket& packet : frame.packets) {
            meshSwaps += packet.changes.meshUpdates.Size();
            for (const render::RenderVirtualTextureInvalidate& sent :
                 packet.changes.virtualTextureInvalidates) {
                ++invalidates;
                CHECK(!sent.everything);
                redrawn = sent;
            }
        }

        connection->Commit(accepted);
        return Settle();
    }

    bool Show() noexcept {
        volume = Add(Volume(20000.0, 20000.0));
        return !volume.IsNull() && Next() && Next() && recorded.LiveCount() == 2;
    }

    // 한 프레임을 보내고, 기록자를 한 번도 부르지 않고 다시 그리지도 않았는가다.
    bool StaysQuiet() noexcept {
        recorded.ClearCounts();
        return Next() && invalidates == 0 &&
               recorded.adds + recorded.sets + recorded.moves + recorded.removes == 0;
    }

    MeshUvDensity densities[2];
    AssetId baseTextures[2] = {BaseTexture, DetailTexture};
    AssetId coarseTextures[1] = {CoarseTexture};
    ObjectHandle component{};
    render::RenderVirtualTextureVolumeId volume;
    usize invalidates = 0;
    // 지금까지 행을 둔 채 바꾼 메시의 수다.
    usize meshSwaps = 0;
    render::RenderVirtualTextureInvalidate redrawn;
};

} // namespace render_scene_page_texture_tests_file

using namespace render_scene_page_texture_tests_file;

// 볼륨이 장면에 있는 동안만 페이지의 사용자가 하나 더 있다. 크기는 그 가상 텍스처를 담는 볼륨
// 가운데 가장 짧은 texel로 정한다.
TEST(WorldIntegration_PageTexturesFollowVolumes) {
    PageUseRig rig;
    REQUIRE(rig.Open() && rig.Next() && rig.Next());
    CHECK(rig.recorded.LiveCount() == 1 && rig.recorded.Measures(BaseTexture, 10.0f));

    // 다른 가상 텍스처의 볼륨이다.
    const render::RenderVirtualTextureVolumeId other =
        rig.Add(rig.Volume(2000.0, 2000.0, OtherGround));
    REQUIRE(!other.IsNull() && rig.Next());
    CHECK(rig.recorded.LiveCount() == 1);

    REQUIRE(rig.Show());
    CHECK(rig.recorded.Measures(BaseTexture, 10.0f));
    CHECK(rig.recorded.Fixes(BaseTexture, PlainSize) &&
          rig.recorded.Fixes(DetailTexture, PlainSize));
    CHECK(rig.StaysQuiet());

    // 다른 가상 텍스처만 바뀌면 값이 그대로라 적지 않는다.
    rig.recorded.ClearCounts();
    rig.scene->RemoveVirtualTextureVolume(other);
    REQUIRE(rig.Next());
    CHECK(rig.recorded.adds + rig.recorded.removes == 0);

    // 볼륨의 짧은 축이 정한다. 화면의 사용자는 그대로다.
    rig.scene->UpdateVirtualTextureVolume(rig.volume, rig.Volume(20000.0, 4000.0));
    REQUIRE(rig.Next());
    CHECK(rig.recorded.Fixes(BaseTexture, 10.0 / (4000.0 / 16384.0)) &&
          rig.recorded.Measures(BaseTexture, 10.0f));

    // 같은 가상 텍스처를 담는 볼륨이 둘이면 짧은 쪽이고, 그것이 빠지면 남은 쪽이다.
    const render::RenderVirtualTextureVolumeId fine = rig.Add(rig.Volume(5000.0, 5000.0));
    REQUIRE(!fine.IsNull() && rig.Next());
    CHECK(rig.recorded.Fixes(BaseTexture, PlainSize * 4.0));
    rig.scene->RemoveVirtualTextureVolume(fine);
    REQUIRE(rig.Next());
    CHECK(rig.recorded.Fixes(BaseTexture, 10.0 / (4000.0 / 16384.0)));

    // 만들 수 없는 볼륨은 없는 것과 같다.
    rig.scene->UpdateVirtualTextureVolume(rig.volume, rig.Volume(20000.0, 0.0));
    REQUIRE(rig.Next());
    CHECK(rig.recorded.LiveCount() == 1);
    rig.scene->UpdateVirtualTextureVolume(rig.volume, rig.Volume(20000.0, 20000.0));
    REQUIRE(rig.Next());
    CHECK(rig.recorded.Fixes(BaseTexture, PlainSize));
    rig.scene->RemoveVirtualTextureVolume(rig.volume);
    REQUIRE(rig.Next());
    CHECK(rig.recorded.LiveCount() == 1 && rig.StaysQuiet());
}

// 타일 수를 바꾸는 설정은 볼륨의 그룹에 맞는 것만 쓴다. 가상 텍스처를 끄면 요구하지 않는다.
TEST(WorldIntegration_PageTexturesFollowTileSettings) {
    PageUseRig rig;
    REQUIRE(rig.Open() && rig.Show());
    render::RenderVirtualTextureVolumeDesc grouped = rig.Volume(20000.0, 20000.0);
    grouped.scalabilityGroup = 1;
    rig.scene->UpdateVirtualTextureVolume(rig.volume, grouped);
    render::RenderVirtualTextureTileSettings settings;
    settings.tileCountBias[0] = 3;
    settings.tileCountBias[1] = 1;
    rig.connection->SetVirtualTextureTileSettings(settings);
    REQUIRE(rig.Next());
    CHECK(rig.recorded.Fixes(BaseTexture, PlainSize * 2.0));
    rig.connection->SetVirtualTextureTileSettings(settings);
    CHECK(rig.StaysQuiet());

    settings.tileCountBias[1] = -1;
    rig.connection->SetVirtualTextureTileSettings(settings);
    REQUIRE(rig.Next());
    CHECK(rig.recorded.Fixes(BaseTexture, PlainSize / 2.0));

    settings.enabled = false;
    rig.connection->SetVirtualTextureTileSettings(settings);
    REQUIRE(rig.Next());
    CHECK(rig.recorded.LiveCount() == 1);
    settings.enabled = true;
    rig.connection->SetVirtualTextureTileSettings(settings);
    REQUIRE(rig.Next());
    CHECK(rig.recorded.Fixes(BaseTexture, PlainSize / 2.0));
}

// 배율은 따르고 스트리밍 거리 배수는 따르지 않는다. 화면의 크기에서 빼는 컴포넌트도 페이지에는
// 그리므로 센다. 밀도를 모르면 모든 mip이다.
TEST(WorldIntegration_PageTexturesFollowComponent) {
    PageUseRig rig;
    REQUIRE(rig.Open() && rig.Show());
    REQUIRE(rig.Edit([](StaticMeshComponent& mesh) noexcept {
        return mesh.SetRelativeScale(Vec3d(1.0, -2.0, 0.5)).IsOk();
    }));
    REQUIRE(rig.Next());
    CHECK(rig.recorded.Fixes(BaseTexture, PlainSize * 2.0) &&
          rig.recorded.Measures(BaseTexture, 20.0f));

    // 자리만 바뀌면 두 사용자의 자리만 옮긴다.
    rig.recorded.ClearCounts();
    REQUIRE(rig.Edit([](StaticMeshComponent& mesh) noexcept {
        return mesh.SetRelativeLocation(Vec3d(500.0, 0.0, 0.0)).IsOk();
    }));
    REQUIRE(rig.Next());
    CHECK(rig.recorded.moves == 2 && rig.recorded.sets == 0);
    CHECK(rig.BoundsMatch<StaticMeshComponent>(rig.component, 0) &&
          rig.BoundsMatch<StaticMeshComponent>(rig.component, 1));

    REQUIRE(rig.Edit([](StaticMeshComponent& mesh) noexcept {
        return mesh.SetStreamingDistanceMultiplier(4.0f).IsOk();
    }));
    REQUIRE(rig.Next() && rig.Next());
    CHECK(rig.recorded.Fixes(BaseTexture, PlainSize * 2.0));
    REQUIRE(rig.recorded.LiveCount() == 2);
    REQUIRE(rig.Edit([](StaticMeshComponent& mesh) noexcept {
        mesh.SetIgnoreInstanceForTextureStreaming(true);
        return true;
    }));
    REQUIRE(rig.Next() && rig.Next());
    CHECK(rig.recorded.LiveCount() == 2 && rig.recorded.Fixes(BaseTexture, PlainSize * 2.0));

    PageUseRig unknown;
    REQUIRE(unknown.Open(0.0f) && unknown.Show());
    const TextureUse* const use = unknown.recorded.UseOf(BaseTexture, unknown.recorded.PageUser());
    REQUIRE(use != nullptr);
    CHECK(use->texelFactor > 1.0e9f);

    // 그리지 않게 하면 페이지의 사용자가 없어진다.
    REQUIRE(unknown.Paint(AssetId{}) && unknown.Next() && unknown.Next());
    CHECK(unknown.recorded.LiveCount() == 1);
}

// 페이지는 목록의 모든 LOD로 그린다. 목록이 준비되기 전에는 인스턴스의 메시로 그린다.
TEST(WorldIntegration_PageTexturesUseEveryListedLod) {
    PageUseRig rig;
    rig.resources.waitingLod = 2;
    REQUIRE(rig.Open() && rig.UseCoarseLod() && rig.Show());
    CHECK(rig.recorded.Fixes(BaseTexture, PlainSize) &&
          rig.recorded.UseOf(CoarseTexture, rig.recorded.PageUser()) == nullptr);

    // 목록이 끝난 프레임에 바로 적는다. 렌더러가 목록을 받은 뒤에 요구하면 그만큼 흐리게 그린다.
    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    REQUIRE(rig.Next());
    CHECK(rig.recorded.Fixes(CoarseTexture, PlainSize));
    REQUIRE(rig.Next());
    CHECK(rig.recorded.Fixes(BaseTexture, PlainSize) &&
          rig.recorded.Fixes(CoarseTexture, PlainSize));
    // 화면은 LOD 0만 그린다. 목록이 잡은 머티리얼도 크기를 잰 사용자다.
    REQUIRE(rig.recorded.LiveCount() == 2);
    CHECK(rig.recorded.UseOf(CoarseTexture, 1 - rig.recorded.PageUser()) == nullptr);
    CHECK(rig.resources.Ensure(CoarseMaterial).users > 0 &&
          rig.resources.Ensure(CoarseMaterial).unmeasuredUsers == 0);
    CHECK(rig.StaysQuiet());

    // 목록에만 있는 머티리얼의 새 판도 따른다.
    const AssetId next[] = {OtherGround};
    rig.SetTextures(CoarseMaterial, next);
    rig.resources.listedMaterials[0] = CoarseMaterial;
    REQUIRE(rig.Next() && rig.Next());
    CHECK(rig.recorded.Fixes(OtherGround, PlainSize) &&
          rig.recorded.UseOf(CoarseTexture, rig.recorded.PageUser()) == nullptr);

    // 장면을 떠나면 목록의 머티리얼까지 놓는다.
    REQUIRE(rig.world->DestroyComponent(rig.component));
    REQUIRE(rig.Next() && rig.Next() && rig.Next());
    CHECK(rig.recorded.LiveCount() == 0 && rig.resources.Ensure(CoarseMaterial).users == 0);
}

// 가상 텍스처에 그리는 출력이 없는 머티리얼의 텍스처는 페이지에 쓰지 않는다. 새 판이 출력을 얻으면
// 적는다. 런타임 머티리얼은 부모를 따른다.
TEST(WorldIntegration_PageTexturesNeedAnOutput) {
    PageUseRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    REQUIRE(rig.Open());
    rig.resources.Ensure(MaterialAsset).drawsVirtualTextures = false;
    rig.volume = rig.Add(rig.Volume(20000.0, 20000.0));
    REQUIRE(!rig.volume.IsNull() && rig.Next() && rig.Next());
    // 화면의 사용자만 있다. 쓸 텍스처가 없으면 페이지의 사용자를 만들지 않는다.
    REQUIRE(rig.recorded.LiveCount() == 1);
    CHECK(rig.recorded.PageUser() == 1);
    CHECK(rig.recorded.Live(0)->uses.Size() == 2);

    rig.resources.Ensure(MaterialAsset).drawsVirtualTextures = true;
    rig.resources.listedMaterials[0] = MaterialAsset;
    REQUIRE(rig.Next() && rig.Next());
    CHECK(rig.recorded.Fixes(BaseTexture, PlainSize));

    parent.Install(rig.resources);
    FakeResources::Entry& owner = rig.resources.Ensure(ParentAsset);
    owner.state = MaterialRenderState::Ready;
    owner.drawsVirtualTextures = false;
    for (const AssetId& id : {FirstTexture, SecondTexture}) {
        FakeResources::Entry& texture = rig.resources.Ensure(id);
        texture.textureState = TextureRenderState::Ready;
        texture.dimension = graphics::TextureDimension::Texture2D;
        texture.textureWidth = texture.textureHeight = 64;
    }

    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    auto made = store.Create(ParentAsset);
    REQUIRE(made);
    const RuntimeMaterialId id = made.Value();
    REQUIRE(store.SetTexture(id, parent.Named("Weights"), RuntimeMaterialTexture(FirstTexture)));
    REQUIRE(rig.Edit([id](StaticMeshComponent& mesh) noexcept {
        return mesh.SetRuntimeMaterial(0, id).IsOk();
    }));
    REQUIRE(rig.Next() && rig.Next() && rig.Next());
    // 머티리얼을 바꾸면 새 모습이 옛 모습을 대신한다. 새 모습에는 페이지의 사용자가 없다.
    REQUIRE(rig.recorded.LiveCount() == 1);
    CHECK(rig.recorded.PageUser() == 1);
    CHECK(rig.recorded.UseOf(FirstTexture) != nullptr);
    rig.resources.Ensure(ParentAsset).drawsVirtualTextures = true;
    rig.resources.listedMaterials[0] = ParentAsset;
    REQUIRE(rig.Next() && rig.Next());
    CHECK(rig.recorded.Fixes(FirstTexture, PlainSize));

    // LOD를 고정하면 LOD 목록이 없다. 그런 메시도 런타임 머티리얼이 바꾼 텍스처를 따른다.
    REQUIRE(rig.Edit(
        [](StaticMeshComponent& mesh) noexcept { return mesh.SetForcedLodModel(1).IsOk(); }));
    REQUIRE(rig.Next() && rig.Next() && rig.Next());
    CHECK(rig.recorded.Fixes(FirstTexture, PlainSize));
    REQUIRE(store.SetTexture(id, parent.Named("Weights"), RuntimeMaterialTexture(SecondTexture)));
    REQUIRE(rig.Next() && rig.Next());
    CHECK(rig.recorded.Fixes(SecondTexture, PlainSize) &&
          rig.recorded.UseOf(FirstTexture, rig.recorded.PageUser()) == nullptr);
}

// 페이지의 텍스처가 선명해지면 그 자리를 볼륨마다 한 번 다시 그린다. 화면의 사용자가 선명해진
// 것으로는 다시 그리지 않는다.
TEST(WorldIntegration_PageTexturesRedrawOnce) {
    PageUseRig rig;
    REQUIRE(rig.Open());
    rig.resources.Ensure(MaterialAsset).worldOffsetReach = 5.0f;
    REQUIRE(rig.Show());
    const usize page = rig.recorded.PageUser();
    REQUIRE(page < 2);
    rig.recorded.MarkSharper(1 - page);
    CHECK(rig.StaysQuiet());

    rig.recorded.MarkSharper(page);
    REQUIRE(rig.Next());
    CHECK(rig.invalidates == 1 && rig.redrawn.volume == rig.volume);
    const TextureUserPlace& place = rig.recorded.Live(page)->place;
    CHECK(place.margin == 5.0f);
    const Vec3d margin(5.0, 5.0, 5.0);
    CHECK(rig.redrawn.world.min == place.bounds.min - margin &&
          rig.redrawn.world.max == place.bounds.max + margin);
    CHECK(rig.StaysQuiet());

    // 같은 가상 텍스처의 볼륨 모두이고, 다른 가상 텍스처의 볼륨은 아니다.
    REQUIRE(!rig.Add(rig.Volume(10000.0, 10000.0)).IsNull() &&
            !rig.Add(rig.Volume(10000.0, 10000.0, OtherGround)).IsNull() && rig.Next());
    rig.recorded.MarkSharper(rig.recorded.PageUser());
    REQUIRE(rig.Next());
    CHECK(rig.invalidates == 2 && rig.StaysQuiet());
}

// 행을 둔 채 메시를 바꾸면 페이지의 사용자가 이어진다. 새로 만들지 않고 쓰는 텍스처만 고쳐 적는다.
TEST(WorldIntegration_PageTexturesSurviveMeshSwap) {
    constexpr int32 SwapFrames = 3;
    PageUseRig rig;
    REQUIRE(rig.Open() && rig.UseCoarseLod());
    // LOD를 고정하면 LOD 목록이 없어 인스턴스의 메시로 적는다.
    const auto force = [&rig](int32 lod) noexcept {
        return rig.Edit([lod](StaticMeshComponent& mesh) noexcept {
            return mesh.SetForcedLodModel(lod + 1).IsOk();
        });
    };
    REQUIRE(force(0) && rig.Show() && rig.Next());
    CHECK(rig.recorded.Fixes(BaseTexture, PlainSize) &&
          rig.recorded.UseOf(CoarseTexture, rig.recorded.PageUser()) == nullptr);
    CHECK(rig.StaysQuiet());

    rig.meshSwaps = 0;
    rig.recorded.ClearCounts();
    REQUIRE(force(2));
    for (int32 round = 0; round < SwapFrames; ++round) {
        REQUIRE(rig.Next());
        CHECK(rig.invalidates == 0);
    }

    CHECK(rig.meshSwaps == 1 && rig.recorded.LiveCount() == 2);
    // 화면의 사용자만 새로 만들고 옛것을 놓는다.
    CHECK(rig.recorded.adds == 1 && rig.recorded.removes == 1);
    CHECK(rig.recorded.Fixes(CoarseTexture, PlainSize) &&
          rig.recorded.Fixes(BaseTexture, PlainSize));
    CHECK(rig.StaysQuiet());

    REQUIRE(rig.world->DestroyComponent(rig.component));
    REQUIRE(rig.Next() && rig.Next() && rig.Next());
    CHECK(rig.recorded.LiveCount() == 0);
}

// 적지 못하면 다음 프레임에 다시 적는다. 연결을 떼면 모두 놓고, 다시 붙이면 처음부터 적는다.
TEST(WorldIntegration_PageTexturesRetryAndDetach) {
    PageUseRig rig;
    REQUIRE(rig.Open() && rig.Next() && rig.Next());
    rig.volume = rig.Add(rig.Volume(20000.0, 20000.0));
    rig.recorded.failure = ErrorCode::OutOfMemory;
    REQUIRE(!rig.volume.IsNull() && rig.Next());
    CHECK(rig.recorded.LiveCount() == 1);
    rig.recorded.failure = ErrorCode::None;
    REQUIRE(rig.Next());
    CHECK(rig.recorded.Fixes(BaseTexture, PlainSize));

    REQUIRE(rig.scene->AttachConnection(nullptr));
    CHECK(rig.recorded.LiveCount() == 0);
    REQUIRE(rig.scene->AttachConnection(rig.connection.Get()));
    REQUIRE(rig.Next() && rig.Next());
    CHECK(rig.recorded.LiveCount() == 1);
    REQUIRE(rig.Show());
    CHECK(rig.recorded.Fixes(BaseTexture, PlainSize));
}

} // namespace rocks::test
