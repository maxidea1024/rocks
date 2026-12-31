#include "../../RenderBase/Tests/LogErrorCapture.h"
#include "MeshLodTestSupport.h"
#include "RuntimeMaterialTestSupport.h"
#include "ShaderBundleTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderData/RenderMeshPolyte.h>
#include <TestSupport/Test.h>
#include <World/Environment/DecalComponent.generated.h>
#include <World/Environment/DecalComponent.h>
#include <World/Environment/VolumetricCloudComponent.generated.h>
#include <World/Environment/VolumetricCloudComponent.h>
#include <WorldIntegration/Rendering/RenderMaterialHold.h>

// 곧 쓸 머티리얼을 미리 올려 쥐는 핸들의 시험이다(Docs/Design/MaterialHold 6장).
namespace rocks::test {

namespace render_scene_material_hold_tests_file {

using namespace rocks::test::mesh_lod_test_support;
using namespace rocks::test::runtime_material_test_support;
using namespace rocks::test::shader_bundle_test_support;
using rocks::texture_cache_test::LogErrorCapture;

using HoldState = RenderMaterialHoldState;

constexpr AssetId HeldAsset{Guid{0x52534d4800000000ull, 1}};
constexpr AssetId HeldOverride{Guid{0x52534d4800000000ull, 2}};
constexpr AssetId NextHeldOverride{Guid{0x52534d4800000000ull, 3}};
constexpr AssetId HeldTexture{Guid{0x52534d4800000000ull, 4}};
constexpr AssetId HeldVolume{Guid{0x52534d4800000000ull, 5}};
constexpr AssetId NextVolume{Guid{0x52534d4800000000ull, 6}};
constexpr StringView HoldLogCategory = "WorldIntegration.MaterialHold";
// 놓은 것을 렌더러가 지우고 자원까지 놓기에 넉넉한 프레임 수다.
constexpr int32 HoldReleaseFrames = 4;
// 요구한 mip이 놓은 뒤에 남는 프레임 수보다 많다(RenderSceneConnection::RequireFullTextures).
constexpr int32 HoldFullTextureFrames = 130;

// 머티리얼을 지정하는 컴포넌트의 종류다.
enum class HoldUser : uint8 {
    Cloud,
    Decal,
    Mesh
};

// HeldAsset을 미리 쥐는 장면이다. 다른 것은 MaterialAsset으로 그린다.
struct HoldRig : LodRig {
    HoldRig() noexcept {
        materialTextures[0].slot = SlotHandle{80, 1};
        texturedDesc.textures = Span<const render::RenderTextureRef>(materialTextures, 1);
        resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        resources.Ensure(HeldAsset);
    }

    // reader가 텍스처 하나를 읽는다. 텍스처의 상태는 state다.
    FakeResources::Entry& UseTexture(TextureRenderState state,
                                     AssetId reader = HeldAsset) noexcept {
        FakeResources::Entry& material = resources.Ensure(reader);
        material.desc = &texturedDesc;
        material.textures = Span<const AssetId>(&HeldTexture, 1);
        FakeResources::Entry& texture = resources.Ensure(HeldTexture);
        texture.dimension = graphics::TextureDimension::Texture2D;
        texture.textureState = state;
        return texture;
    }

    RenderMaterialHold Take(const SceneMaterialRef& material = HeldAsset) noexcept {
        auto held = scene->HoldMaterial(material);
        CHECK(held);
        return held ? Move(held.Value()) : RenderMaterialHold{};
    }

    void SetState(AssetId material, MaterialRenderState state) noexcept {
        resources.Ensure(material).state = state;
    }

    // 프레임을 count번 만든다. 진짜 캐시처럼, 앞 프레임에 쓰이기 시작한 HeldAsset은 준비된다
    // (loadsHeld).
    bool Step(int32 count = 1, bool accepted = true) noexcept {
        for (int32 round = 0; round < count; ++round) {
            FakeResources::Entry& held = resources.Ensure(HeldAsset);
            if (loadsHeld && held.users > 0 && held.state == MaterialRenderState::Loading) {
                held.state = MaterialRenderState::Ready;
            }

            if (!Frame(frame)) {
                return false;
            }

            connection->Commit(accepted);
            if (!Settle()) {
                return false;
            }
        }

        return true;
    }

    // 핸들이 준비될 때까지 프레임을 만든다.
    bool Settles(const RenderMaterialHold& hold, HoldState state) noexcept {
        for (int32 round = 0; round < HoldReleaseFrames && !hold.IsSettled(); ++round) {
            if (!Step()) {
                return false;
            }
        }

        return hold.State() == state;
    }

    // kind의 컴포넌트를 MaterialAsset으로 그린다.
    bool Show(HoldUser kind) noexcept {
        shown = kind;
        if (kind == HoldUser::Mesh) {
            ObjectHandle actor;
            component = AddMesh(actor);
        } else {
            component = kind == HoldUser::Cloud ? AddLight<VolumetricCloudComponent>()
                                                : AddLight<DecalComponent>();
        }

        return !component.IsNull() && Assign(MaterialAsset) && Step(HoldReleaseFrames);
    }

    bool Assign(AssetId material) noexcept {
        if (shown == HoldUser::Mesh) {
            SoftObjectRef<MaterialBase> next(allocator);
            return next.TryAssign(material, {}).IsOk() &&
                   Static([&next](StaticMeshComponent& mesh) noexcept {
                       return mesh.SetMaterial(0, next).IsOk();
                   });
        }

        SoftObjectRef<Object> next(allocator);
        if (!next.TryAssign(material, {})) {
            return false;
        }

        return shown == HoldUser::Cloud ? IsTrue(world->With<VolumetricCloudComponent>(
                                              component,
                                              [&next](VolumetricCloudComponent& cloud) noexcept {
                                                  return cloud.SetMaterial(next).IsOk();
                                              }))
                                        : IsTrue(world->With<DecalComponent>(
                                              component, [&next](DecalComponent& decal) noexcept {
                                                  return decal.SetMaterial(next).IsOk();
                                              }));
    }

    // 마지막 packet이 컴포넌트를 material로 바꾸는지다.
    bool Shows(AssetId material) const noexcept {
        const render::RenderMaterialId id = connection->MaterialIdOf(material);
        const render::SceneChangeList& changes = Changes(frame);
        switch (shown) {
        case HoldUser::Cloud:
            return !id.IsNull() && changes.volumetricCloudChanged &&
                   changes.volumetricCloud.material == id;
        case HoldUser::Decal:
            return !id.IsNull() && changes.decalAdds.Size() == 1 &&
                   changes.decalAdds[0].desc.material == id;
        case HoldUser::Mesh:
            return !id.IsNull() && changes.adds.Size() == 1 &&
                   changes.adds[0].desc.sectionMaterials.Size() == 1 &&
                   changes.adds[0].desc.sectionMaterials[0] == id;
        }

        return false;
    }

    RenderSceneFrame frame;
    HoldUser shown = HoldUser::Mesh;
    bool loadsHeld = true;
    render::RenderTextureRef materialTextures[1];
    render::RenderMaterialDesc texturedDesc;
};

} // namespace render_scene_material_hold_tests_file

using namespace render_scene_material_hold_tests_file;

// 쥔 머티리얼로 바꾸면 그 프레임의 packet이 새 머티리얼을 그린다. 쥐지 않으면 다음 프레임부터다.
TEST(WorldIntegration_MaterialHoldShowsInTheSameFrame) {
    for (const HoldUser user : {HoldUser::Cloud, HoldUser::Decal, HoldUser::Mesh}) {
        for (const bool isHeld : {true, false}) {
            HoldRig rig;
            REQUIRE(rig.Begin() && rig.Show(user));
            RenderMaterialHold hold;
            if (isHeld) {
                hold = rig.Take();
                CHECK(hold.IsValid() && hold.State() == HoldState::Loading && !hold.IsSettled());
                REQUIRE(rig.Settles(hold, HoldState::Ready));
                CHECK(hold.Error() == ErrorCode::None);
            }

            REQUIRE(rig.Assign(HeldAsset) && rig.Step());
            CHECK(rig.Shows(HeldAsset) == isHeld);
            if (!isHeld) {
                REQUIRE(rig.Step());
                CHECK(rig.Shows(HeldAsset));
                continue;
            }

            // 놓아도 컴포넌트가 쓰므로 그대로다. 컴포넌트까지 놓으면 내려간다.
            hold.Reset();
            CHECK(!hold.IsValid() && hold.State() == HoldState::Empty && hold.IsSettled());
            REQUIRE(rig.Step(HoldReleaseFrames));
            CHECK(rig.Users(HeldAsset) > 0);
            REQUIRE(rig.world->DestroyComponent(rig.component) && rig.Step(HoldReleaseFrames));
            CHECK(rig.Users(HeldAsset) == 0);
        }
    }
}

// Polyte 메시가 대신 쓰는 머티리얼도 함께 준비한다. 새 판에서 대체가 바뀌면 새것을 잡고 앞의 것을
// 놓는다.
TEST(WorldIntegration_MaterialHoldPreparesPolyteOverride) {
    HoldRig rig;
    render::RenderMeshPolyteDesc polyte;
    rig.resources.meshDesc.polyte = &polyte;
    rig.resources.Ensure(HeldAsset).polyteOverride = HeldOverride;
    rig.resources.Ensure(HeldOverride);
    REQUIRE(rig.Begin() && rig.Show(HoldUser::Mesh));
    RenderMaterialHold hold = rig.Take();
    REQUIRE(rig.Step(HoldReleaseFrames));
    CHECK(hold.State() == HoldState::Loading && rig.Users(HeldOverride) > 0);
    rig.SetState(HeldOverride, MaterialRenderState::Ready);
    REQUIRE(rig.Settles(hold, HoldState::Ready));
    CHECK(hold.Error() == ErrorCode::None);

    REQUIRE(rig.Assign(HeldAsset) && rig.Step());
    REQUIRE(rig.Shows(HeldAsset));
    const Span<const render::RenderMaterialId> sent =
        Changes(rig.frame).adds[0].desc.polyteSectionMaterials;
    REQUIRE(sent.Size() == 1);
    CHECK(sent[0] == rig.connection->MaterialIdOf(HeldOverride) && !sent[0].IsNull());

    rig.resources.Ensure(NextHeldOverride);
    rig.resources.Ensure(HeldAsset).polyteOverride = NextHeldOverride;
    rig.resources.listedMaterials[0] = HeldAsset;
    REQUIRE(rig.Step(HoldReleaseFrames));
    CHECK(hold.State() == HoldState::Loading && rig.Users(NextHeldOverride) > 0);
    rig.SetState(NextHeldOverride, MaterialRenderState::Ready);
    REQUIRE(rig.Settles(hold, HoldState::Ready) && rig.Step(HoldReleaseFrames));
    CHECK(rig.Users(HeldOverride) == 0 && rig.Users(NextHeldOverride) > 0);

    // 쥔 쪽과 메시가 모두 놓으면 대체도 내려간다.
    hold.Reset();
    REQUIRE(rig.world->DestroyComponent(rig.component) && rig.Step(HoldReleaseFrames));
    CHECK(rig.Users(HeldAsset) == 0 && rig.Users(NextHeldOverride) == 0);
}

// 대체가 실패하거나 요청이 거부되면 메시는 원래 머티리얼로 그린다. 준비된 것으로 보고 알린다.
TEST(WorldIntegration_MaterialHoldSurvivesFailedPolyteOverride) {
    for (const bool isRefused : {false, true}) {
        HoldRig rig;
        rig.resources.Ensure(HeldAsset).polyteOverride = HeldOverride;
        rig.SetState(HeldOverride, MaterialRenderState::Failed);
        rig.resources.missingMaterial = isRefused ? HeldOverride : AssetId{};
        REQUIRE(rig.Begin());
        RenderMaterialHold hold = rig.Take();
        REQUIRE(rig.Settles(hold, HoldState::Ready));
        CHECK(hold.Error() == ErrorCode::DependencyFailed);
        CHECK((rig.Users(HeldOverride) == 0) == isRefused);
        hold.Reset();
        REQUIRE(rig.Step(HoldReleaseFrames));
        CHECK(rig.Users(HeldAsset) == 0 && rig.Users(HeldOverride) == 0);
    }
}

// 거부된 대체 요청은 프레임마다 다시 한다. 메시도 그렇게 하므로, 살아나면 대체까지 준비한다.
TEST(WorldIntegration_MaterialHoldRetriesRefusedPolyteOverride) {
    HoldRig rig;
    rig.resources.Ensure(HeldAsset).polyteOverride = HeldOverride;
    rig.SetState(HeldOverride, MaterialRenderState::Ready);
    rig.resources.missingMaterial = HeldOverride;
    REQUIRE(rig.Begin());
    RenderMaterialHold hold = rig.Take();
    REQUIRE(rig.Settles(hold, HoldState::Ready));
    CHECK(hold.Error() == ErrorCode::DependencyFailed && rig.Users(HeldOverride) == 0);
    rig.resources.missingMaterial = AssetId{};
    REQUIRE(rig.Step(HoldReleaseFrames));
    CHECK(hold.State() == HoldState::Ready && hold.Error() == ErrorCode::None);
    CHECK(rig.Users(HeldOverride) > 0);
    hold.Reset();
    REQUIRE(rig.Step(HoldReleaseFrames));
    CHECK(rig.Users(HeldAsset) == 0 && rig.Users(HeldOverride) == 0);
}

// 대체의 텍스처도 모든 mip을 요구하고 기다린다. 읽지 못하면 준비된 것으로 보고 알린다.
TEST(WorldIntegration_MaterialHoldWaitsForPolyteOverrideTextures) {
    for (const bool fails : {false, true}) {
        HoldRig rig;
        rig.resources.Ensure(HeldAsset).polyteOverride = HeldOverride;
        rig.SetState(HeldOverride, MaterialRenderState::Ready);
        FakeResources::Entry& texture = rig.UseTexture(TextureRenderState::Ready, HeldOverride);
        texture.textureTailOnly = true;
        REQUIRE(rig.Begin());
        RenderMaterialHold hold = rig.Take();
        REQUIRE(rig.Step(HoldReleaseFrames));
        CHECK(hold.State() == HoldState::Loading && rig.Users(HeldTexture) == 1);
        texture.textureTailOnly = fails;
        texture.textureTailFailed = fails;
        REQUIRE(rig.Settles(hold, HoldState::Ready));
        CHECK(hold.Error() == (fails ? ErrorCode::DependencyFailed : ErrorCode::None));
    }
}

// 한 핸들을 놓는 프레임에 다른 핸들이 같은 머티리얼을 대체로 잡으면 자원이 내려가지 않는다.
TEST(WorldIntegration_MaterialHoldTakesOverridesBeforeReleasing) {
    HoldRig rig;
    rig.loadsHeld = false;
    rig.resources.Ensure(HeldAsset).polyteOverride = HeldOverride;
    rig.SetState(HeldOverride, MaterialRenderState::Ready);
    REQUIRE(rig.Begin());
    RenderMaterialHold leaving = rig.Take(HeldOverride);
    RenderMaterialHold hold = rig.Take();
    REQUIRE(rig.Step(HoldReleaseFrames));
    CHECK(leaving.State() == HoldState::Ready && hold.State() == HoldState::Loading);
    const render::RenderMaterialId id = rig.connection->MaterialIdOf(HeldOverride);
    REQUIRE(!id.IsNull());

    // 원래 머티리얼이 준비되는 프레임에 대체를 처음 안다.
    rig.SetState(HeldAsset, MaterialRenderState::Ready);
    leaving.Reset();
    REQUIRE(rig.Step(HoldReleaseFrames));
    CHECK(hold.State() == HoldState::Ready && hold.Error() == ErrorCode::None);
    CHECK(rig.connection->MaterialIdOf(HeldOverride) == id);
    CHECK(rig.resources.Ensure(HeldOverride).releases == 0 && rig.Users(HeldOverride) > 0);
}

// 핸들마다 따로 센다.
TEST(WorldIntegration_MaterialHoldCountsEachHandle) {
    HoldRig rig;
    REQUIRE(rig.Begin());
    RenderMaterialHold first = rig.Take();
    RenderMaterialHold second = rig.Take();
    REQUIRE(rig.Settles(first, HoldState::Ready));
    CHECK(second.State() == HoldState::Ready);
    first.Reset();
    REQUIRE(rig.Step(HoldReleaseFrames));
    CHECK(rig.Users(HeldAsset) > 0 && second.State() == HoldState::Ready);
    second.Reset();
    REQUIRE(rig.Step(HoldReleaseFrames));
    CHECK(rig.Users(HeldAsset) == 0);
}

// 잡은 적이 없는 것을 놓아도 같은 머티리얼을 쓰는 컴포넌트의 몫은 그대로다.
TEST(WorldIntegration_MaterialHoldReleasesOnlyWhatItTook) {
    LogErrorCapture logs(HoldLogCategory);
    REQUIRE(logs.started);
    HoldRig rig;
    REQUIRE(rig.Begin() && rig.Show(HoldUser::Mesh));
    const int32 users = rig.Users(MaterialAsset);
    REQUIRE(users > 0);

    // 첫 Prepare 전에 놓는다.
    RenderMaterialHold hold = rig.Take(MaterialAsset);
    hold.Reset();
    REQUIRE(rig.Step(HoldReleaseFrames));
    CHECK(rig.Users(MaterialAsset) == users);

    // 요청이 거부됐다. 다른 연결이 붙을 때까지 실패로 남고 한 번만 알린다.
    rig.resources.missingMaterial = MaterialAsset;
    hold = rig.Take(MaterialAsset);
    REQUIRE(rig.Step(HoldReleaseFrames));
    CHECK(hold.State() == HoldState::Failed && hold.Error() == ErrorCode::NotFound);
    CHECK(logs.Warnings() == 1);
    hold.Reset();
    REQUIRE(rig.Step(HoldReleaseFrames));
    CHECK(rig.Users(MaterialAsset) == users);
    CHECK(!rig.connection->MaterialIdOf(MaterialAsset).IsNull());
}

// 같은 프레임에 놓고 지정해도 순서와 관계없이 머티리얼이 내려가지 않는다.
TEST(WorldIntegration_MaterialHoldReleasesAfterNewUsers) {
    for (const HoldUser user : {HoldUser::Cloud, HoldUser::Decal, HoldUser::Mesh}) {
        for (const bool resetsFirst : {true, false}) {
            HoldRig rig;
            REQUIRE(rig.Begin() && rig.Show(user));
            RenderMaterialHold hold = rig.Take();
            REQUIRE(rig.Settles(hold, HoldState::Ready));
            const render::RenderMaterialId id = rig.connection->MaterialIdOf(HeldAsset);
            REQUIRE(!id.IsNull());
            if (resetsFirst) {
                hold.Reset();
            }

            REQUIRE(rig.Assign(HeldAsset));
            hold.Reset();
            REQUIRE(rig.Step());
            CHECK(rig.Shows(HeldAsset) && Changes(rig.frame).materialAdds.IsEmpty());
            for (int32 round = 0; round < HoldReleaseFrames; ++round) {
                REQUIRE(rig.Step());
                for (const render::RenderMaterialId removed : Changes(rig.frame).materialRemoves) {
                    CHECK(removed != id);
                }
            }

            CHECK(rig.connection->MaterialIdOf(HeldAsset) == id && rig.Users(HeldAsset) > 0);
        }
    }
}

// 읽기에 실패하면 한 번 알린다. 고친 판이 오면 준비되고, 또 실패하면 다시 알린다.
TEST(WorldIntegration_MaterialHoldFollowsFailureAndRecovery) {
    LogErrorCapture logs(HoldLogCategory);
    REQUIRE(logs.started);
    HoldRig rig;
    rig.loadsHeld = false;
    REQUIRE(rig.Begin());
    RenderMaterialHold hold = rig.Take();
    REQUIRE(rig.Step(HoldReleaseFrames));
    CHECK(hold.State() == HoldState::Loading && hold.Error() == ErrorCode::None);

    for (uint32 failure = 1; failure <= 2; ++failure) {
        rig.SetState(HeldAsset, MaterialRenderState::Failed);
        REQUIRE(rig.Step(HoldReleaseFrames));
        CHECK(hold.State() == HoldState::Failed && hold.IsSettled());
        CHECK(hold.Error() == ErrorCode::DependencyFailed && logs.Warnings() == failure);
        rig.SetState(HeldAsset, MaterialRenderState::Loading);
        REQUIRE(rig.Step());
        CHECK(hold.State() == HoldState::Loading && hold.Error() == ErrorCode::None);
        rig.SetState(HeldAsset, MaterialRenderState::Ready);
        REQUIRE(rig.Settles(hold, HoldState::Ready));
    }
}

// 텍스처의 모든 mip을 기다린다. 읽지 못한 텍스처나 큰 mip은 있는 것까지로 준비된 것이다.
TEST(WorldIntegration_MaterialHoldWaitsForFullTextures) {
    for (const bool isTailOnly : {false, true}) {
        for (const bool fails : {false, true}) {
            HoldRig rig;
            FakeResources::Entry& texture = rig.UseTexture(
                isTailOnly ? TextureRenderState::Ready : TextureRenderState::Uploading);
            texture.textureTailOnly = isTailOnly;
            REQUIRE(rig.Begin());
            RenderMaterialHold hold = rig.Take();
            REQUIRE(rig.Step(HoldReleaseFrames));
            CHECK(hold.State() == HoldState::Loading);
            if (isTailOnly) {
                texture.textureTailOnly = fails;
                texture.textureTailFailed = fails;
            } else {
                texture.textureState =
                    fails ? TextureRenderState::Failed : TextureRenderState::Ready;
            }

            REQUIRE(rig.Settles(hold, HoldState::Ready));
            CHECK(hold.Error() == (fails ? ErrorCode::DependencyFailed : ErrorCode::None));
        }
    }
}

// 차원이 달라 읽지 못하는 텍스처의 새 판이 오는 중이면 기다린다. 새 판도 맞지 않으면 알린다.
TEST(WorldIntegration_MaterialHoldWaitsForReplacedTexture) {
    for (const bool fits : {false, true}) {
        HoldRig rig;
        FakeResources::Entry& texture = rig.UseTexture(TextureRenderState::Ready);
        const render::RenderTextureRef read = rig.materialTextures[0];
        rig.materialTextures[0] = render::RenderTextureRef{};
        texture.textureRefreshing = true;
        REQUIRE(rig.Begin());
        RenderMaterialHold hold = rig.Take();
        REQUIRE(rig.Step(HoldReleaseFrames));
        CHECK(hold.State() == HoldState::Loading);
        texture.textureRefreshing = false;
        if (fits) {
            rig.materialTextures[0] = read;
        }

        REQUIRE(rig.Settles(hold, HoldState::Ready));
        CHECK(hold.Error() == (fits ? ErrorCode::None : ErrorCode::DependencyFailed));
    }
}

// 읽지 못했거나 요청이 거부된 sparse volume texture도 알린다.
TEST(WorldIntegration_MaterialHoldReportsMissingSparseVolume) {
    for (const bool isRefused : {false, true}) {
        HoldRig rig;
        FakeResources::Entry& material = rig.resources.Ensure(HeldAsset);
        material.volumes[0] = HeldVolume;
        material.volumeCount = 1;
        rig.resources.Ensure(HeldVolume).svtState = SparseVolumeTextureRenderState::Loading;
        rig.resources.refusedVolume = isRefused ? HeldVolume : AssetId{};
        REQUIRE(rig.Begin());
        RenderMaterialHold hold = rig.Take();
        if (!isRefused) {
            REQUIRE(rig.Step(HoldReleaseFrames));
            CHECK(hold.State() == HoldState::Loading);
            rig.resources.Ensure(HeldVolume).svtState = SparseVolumeTextureRenderState::Failed;
        }

        REQUIRE(rig.Settles(hold, HoldState::Ready));
        CHECK(hold.Error() == ErrorCode::DependencyFailed);
    }
}

// 소스 실행에서는 셰이더 묶음을 기다린다. 텍스처가 실패했어도 컴파일하는 중이면 아직이다.
TEST(WorldIntegration_MaterialHoldWaitsForShaders) {
    for (const bool fails : {false, true}) {
        // 장면보다 오래 산다(연결이 호스트를 가리킨다).
        SystemAllocator allocator;
        render::EngineShaderHost host(allocator);
        BundleStateProvider provider;
        BundleDesc drawn(allocator, 1);
        BundleDesc held(allocator, 2);
        REQUIRE(drawn.ok && held.ok);
        const uint64 bundles[] = {drawn.bundle, held.bundle};
        const auto publish = [&](usize count) noexcept {
            return host.ProjectBundles()
                .Publish(render::ProjectBundleSource::Provider, StringView(BundleTestFormat),
                         Span<const uint64>(bundles, count))
                .IsOk();
        };
        REQUIRE(host.AttachProvider(provider) && publish(1));

        HoldRig rig;
        rig.resources.Ensure(EngineDefaultSurfaceMaterialId).desc = &drawn.desc;
        (void)rig.UseTexture(TextureRenderState::Failed);
        held.desc.textures = Span<const render::RenderTextureRef>(rig.materialTextures, 1);
        rig.resources.Ensure(HeldAsset).desc = &held.desc;
        REQUIRE(rig.Begin());
        rig.connection->AttachShaderHost(&host);
        RenderMaterialHold hold = rig.Take();
        REQUIRE(rig.Step(HoldReleaseFrames));
        CHECK(hold.State() == HoldState::Loading);

        if (fails) {
            provider.provision = render::MaterialBundleProvision::Failed;
            REQUIRE(rig.Settles(hold, HoldState::Failed));
        } else {
            REQUIRE(publish(2) && rig.Settles(hold, HoldState::Ready));
        }

        CHECK(hold.Error() == ErrorCode::DependencyFailed);
        rig.connection->AttachShaderHost(nullptr);
        host.DetachProvider(provider);
    }
}

// 다시 저장한 머티리얼의 새 판을 준비하는 동안에는 앞 판이 나온다. 새 판이 실패해도 같다.
TEST(WorldIntegration_MaterialHoldStaysReadyWhileRefreshing) {
    HoldRig rig;
    FakeResources::Entry& texture = rig.UseTexture(TextureRenderState::Ready);
    REQUIRE(rig.Begin());
    RenderMaterialHold hold = rig.Take();
    REQUIRE(rig.Settles(hold, HoldState::Ready));
    FakeResources::Entry& material = rig.resources.Ensure(HeldAsset);
    material.refreshPending = true;
    texture.textureRefreshing = true;
    REQUIRE(rig.Step());
    CHECK(hold.State() == HoldState::Ready && hold.Error() == ErrorCode::None);
    material.refreshPending = false;
    material.refreshFailed = true;
    texture.textureRefreshing = false;
    texture.textureRefreshFailed = true;
    REQUIRE(rig.Step());
    CHECK(hold.State() == HoldState::Ready && hold.Error() == ErrorCode::None);

    // 새 판이 새 sparse volume texture를 기다리는 동안에도 앞 판이 나온다.
    material.refreshFailed = false;
    material.volumes[0] = NextVolume;
    material.volumeCount = 1;
    rig.resources.Ensure(NextVolume);
    rig.resources.listedMaterials[0] = HeldAsset;
    REQUIRE(rig.Step(HoldReleaseFrames));
    CHECK(Changes(rig.frame).materialReplaces.IsEmpty() && hold.State() == HoldState::Ready);
    rig.resources.Ensure(NextVolume).svtState = SparseVolumeTextureRenderState::Ready;
    REQUIRE(rig.Step());
    CHECK(Changes(rig.frame).materialReplaces.Size() == 1);
    REQUIRE(rig.Step());
    CHECK(hold.State() == HoldState::Ready && hold.Error() == ErrorCode::None);
}

// 렌더러가 추가를 받아들인 뒤에만 준비된 것이다.
TEST(WorldIntegration_MaterialHoldWaitsForAcceptedAdd) {
    HoldRig rig;
    rig.SetState(HeldAsset, MaterialRenderState::Ready);
    REQUIRE(rig.Begin() && Prime(rig));
    RenderMaterialHold hold = rig.Take();
    REQUIRE(rig.Step(HoldReleaseFrames, false));
    CHECK(Changes(rig.frame).materialAdds.Size() == 1 && hold.State() == HoldState::Loading);
    REQUIRE(rig.Step());
    CHECK(Changes(rig.frame).materialAdds.Size() == 1 && hold.State() == HoldState::Loading);
    REQUIRE(rig.Step());
    CHECK(Changes(rig.frame).materialAdds.IsEmpty() && hold.State() == HoldState::Ready);
}

// 연결이 없으면 기다릴 것이 없다. 연결을 떼면 놓고, 붙이면 처음부터 다시 잡는다.
TEST(WorldIntegration_MaterialHoldFollowsTheConnection) {
    HoldRig rig;
    REQUIRE(rig.StartConnection() && rig.world->Initialize());
    rig.scene = rig.world->GetSubsystem<RenderSceneSubsystem>();
    REQUIRE(rig.scene != nullptr && rig.world->BeginPlay());
    RenderMaterialHold hold = rig.Take();
    CHECK(hold.IsValid() && hold.State() == HoldState::NoRenderer && hold.IsSettled());
    // 연결 없이 놓은 것은 흔적이 없다.
    RenderMaterialHold dropped = rig.Take();
    dropped.Reset();
    CHECK(rig.Users(HeldAsset) == 0);

    for (int32 round = 0; round < 2; ++round) {
        REQUIRE(rig.scene->AttachConnection(rig.connection.Get()));
        CHECK(hold.State() == HoldState::Loading);
        REQUIRE(rig.Settles(hold, HoldState::Ready));
        // 놓기로 했지만 아직 놓지 않은 것도 함께 놓는다.
        RenderMaterialHold leaving = rig.Take();
        REQUIRE(rig.Step());
        leaving.Reset();
        REQUIRE(rig.scene->AttachConnection(nullptr));
        CHECK(hold.IsValid() && hold.State() == HoldState::NoRenderer);
        REQUIRE(rig.Step(HoldReleaseFrames));
        CHECK(rig.Users(HeldAsset) == 0);
    }

    // 거부된 요청도 다시 붙이면 다시 한다.
    rig.resources.missingMaterial = HeldAsset;
    REQUIRE(rig.scene->AttachConnection(rig.connection.Get()) &&
            rig.Settles(hold, HoldState::Failed));
    rig.resources.missingMaterial = AssetId{};
    REQUIRE(rig.Step(HoldReleaseFrames));
    CHECK(hold.State() == HoldState::Failed);
    REQUIRE(rig.scene->AttachConnection(nullptr) &&
            rig.scene->AttachConnection(rig.connection.Get()));
    REQUIRE(rig.Settles(hold, HoldState::Ready));
}

// 그래픽 장치를 잃으면 Failed로 남고, 그 뒤에 쥔 것도 같다. 핸들마다 한 번만 알리고, 연결을 다시
// 붙이면 처음부터 잡는다.
TEST(WorldIntegration_MaterialHoldLosesTheDevice) {
    LogErrorCapture logs(HoldLogCategory);
    REQUIRE(logs.started);
    HoldRig rig;
    REQUIRE(rig.Begin());
    RenderMaterialHold hold = rig.Take();
    REQUIRE(rig.Settles(hold, HoldState::Ready));
    rig.device.InjectLost();
    // 잃은 것은 결과를 넘길 때 알고, 프레임마다 다시 온다.
    for (int32 round = 0; round < 2; ++round) {
        rig.connection->DeliverResults(Span<const render::RenderNotice>{});
        CHECK(hold.State() == HoldState::Failed && hold.Error() == ErrorCode::Destroyed);
    }

    const RenderMaterialHold late = rig.Take();
    CHECK(late.State() == HoldState::Failed && late.Error() == ErrorCode::Destroyed);
    // 잃은 lane은 packet을 버리므로 lane을 기다리지 않는다.
    const auto step = [&rig](int32 count) noexcept {
        for (int32 round = 0; round < count; ++round) {
            if (!rig.Frame(rig.frame)) {
                return false;
            }

            rig.connection->Commit(true);
        }

        return true;
    };
    REQUIRE(step(HoldReleaseFrames));
    for (const RenderMaterialHold* lost : {static_cast<const RenderMaterialHold*>(&hold), &late}) {
        CHECK(lost->State() == HoldState::Failed && lost->Error() == ErrorCode::Destroyed);
    }

    CHECK(logs.Warnings() == 2);
    REQUIRE(rig.scene->AttachConnection(nullptr));
    CHECK(hold.State() == HoldState::NoRenderer && late.State() == HoldState::NoRenderer);
    // 렌더러에 보냈던 머티리얼은 제거를 실은 packet 뒤에 놓는다.
    REQUIRE(step(HoldReleaseFrames));
    CHECK(rig.Users(HeldAsset) == 0);
    REQUIRE(rig.scene->AttachConnection(rig.connection.Get()));
    REQUIRE(step(HoldReleaseFrames));
    CHECK(hold.State() == HoldState::Ready && late.State() == HoldState::Ready);
    CHECK(rig.Users(HeldAsset) > 0 && logs.Warnings() == 2);
}

// 쥐다가 할당에 실패하면 아무것도 남지 않고, 다시 하면 된다.
TEST(WorldIntegration_MaterialHoldSurvivesAllocationFailures) {
    HoldRig rig;
    REQUIRE(rig.Begin());
    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    auto made = store.Create(HeldAsset);
    REQUIRE(made);
    const RuntimeMaterialId id = made.Value();
    RenderMaterialHold hold;
    uint64 failures = 0;
    for (uint64 attempt = 1; !hold.IsValid(); ++attempt) {
        rig.worldGate.FailOnAttempt(attempt);
        auto held = rig.scene->HoldMaterial(id);
        const bool failed = rig.worldGate.Attempts() >= attempt;
        rig.worldGate.DisableFailure();
        REQUIRE(failed != held.IsOk());
        if (held) {
            hold = Move(held.Value());
        } else {
            CHECK(held.Error() == ErrorCode::OutOfMemory);
            ++failures;
        }
    }

    // 목록을 만들 때와 항목을 더할 때다.
    CHECK(failures >= 2);
    REQUIRE(store.Release(id));
    CHECK(store.Find(id) != nullptr);
    hold.Reset();
    CHECK(store.Find(id) == nullptr);
}

// World가 끝나면 모두 놓고 핸들은 빈다.
TEST(WorldIntegration_MaterialHoldOutlivesTheWorld) {
    HoldRig rig;
    REQUIRE(rig.Begin() && rig.AttachSecondWorld());
    auto held = rig.secondScene->HoldMaterial(HeldAsset);
    auto released = rig.secondScene->HoldMaterial(HeldAsset);
    REQUIRE(held && released);
    REQUIRE(rig.Settles(held.Value(), HoldState::Ready));
    released.Value().Reset();
    rig.secondScene = nullptr;
    rig.secondWorld.Reset();
    CHECK(!held.Value().IsValid() && held.Value().State() == HoldState::Empty);
    CHECK(held.Value().Error() == ErrorCode::None && held.Value().IsSettled());
    held.Value().Reset();
    REQUIRE(rig.Step(HoldReleaseFrames));
    CHECK(rig.Users(HeldAsset) == 0);

    // World에 붙지 않은 장면이다.
    RenderSceneSubsystem idle(rig.allocator);
    CHECK(idle.HoldMaterial(HeldAsset).Error() == ErrorCode::ShuttingDown);
    CHECK(rig.scene->HoldMaterial(AssetId{}).Error() == ErrorCode::InvalidArgument);
}

// 런타임 머티리얼은 쥐는 자리에서 값을 붙잡는다. 텍스처 값을 바꾸면 그것이 올라올 때까지 기다린다.
TEST(WorldIntegration_MaterialHoldKeepsRuntimeMaterial) {
    HoldRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    rig.SetState(ParentAsset, MaterialRenderState::Ready);
    REQUIRE(rig.Begin() && rig.AttachSecondWorld());
    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    auto made = store.Create(ParentAsset);
    REQUIRE(made);
    const RuntimeMaterialId id = made.Value();
    CHECK(rig.secondScene->HoldMaterial(id).Error() == ErrorCode::NotFound);

    RenderMaterialHold hold = rig.Take(id);
    REQUIRE(store.Release(id));
    REQUIRE(store.Find(id) != nullptr);
    REQUIRE(rig.Settles(hold, HoldState::Ready));
    CHECK(hold.Error() == ErrorCode::None);

    FakeResources::Entry& texture = rig.resources.Ensure(FirstTexture);
    texture.dimension = graphics::TextureDimension::Texture2D;
    texture.textureWidth = 64;
    texture.textureHeight = 64;
    texture.textureState = TextureRenderState::Uploading;
    REQUIRE(store.SetTexture(id, parent.Named("Weights"), RuntimeMaterialTexture(FirstTexture)));
    REQUIRE(rig.Step(HoldReleaseFrames));
    CHECK(hold.State() == HoldState::Loading);
    texture.textureState = TextureRenderState::Ready;
    REQUIRE(rig.Settles(hold, HoldState::Ready));

    // 마지막으로 놓으면 값도 사라진다. 모르는 번호는 쥐지 못한다.
    hold.Reset();
    REQUIRE(rig.Step(HoldReleaseFrames));
    CHECK(store.Find(id) == nullptr && rig.Users(ParentAsset) == 0);
    CHECK(rig.scene->HoldMaterial(id).Error() == ErrorCode::NotFound);
}

// 핸들은 옮겨지고, 덮어쓰면 앞의 것을 놓는다.
TEST(WorldIntegration_MaterialHoldMoves) {
    HoldRig rig;
    REQUIRE(rig.Begin());
    RenderMaterialHold hold = rig.Take();
    REQUIRE(rig.Settles(hold, HoldState::Ready));
    RenderMaterialHold moved = Move(hold);
    CHECK(!hold.IsValid() && hold.State() == HoldState::Empty);
    CHECK(moved.State() == HoldState::Ready);
    RenderMaterialHold& self = moved;
    moved = Move(self);
    CHECK(moved.State() == HoldState::Ready);

    moved = rig.Take(MaterialAsset);
    REQUIRE(rig.Settles(moved, HoldState::Ready) && rig.Step(HoldReleaseFrames));
    CHECK(rig.Users(HeldAsset) == 0 && rig.Users(MaterialAsset) > 0);
    moved = RenderMaterialHold{};
    REQUIRE(rig.Step(HoldReleaseFrames));
    CHECK(rig.Users(MaterialAsset) == 0);
}

// packet을 만들고 받아들이는 사이에 놓아도 된다(연결은 그 사이의 놓기를 금한다).
TEST(WorldIntegration_MaterialHoldResetsWhileBuilding) {
    HoldRig rig;
    REQUIRE(rig.Begin());
    RenderMaterialHold hold = rig.Take();
    REQUIRE(rig.Settles(hold, HoldState::Ready));
    REQUIRE(rig.Frame(rig.frame) && rig.connection->IsBuildOpen());
    hold.Reset();
    rig.connection->Commit(true);
    CHECK(rig.Users(HeldAsset) > 0);
    REQUIRE(rig.Step(HoldReleaseFrames));
    CHECK(rig.Users(HeldAsset) == 0);
}

// 쥔 동안에는 모든 mip의 요구가 계속 남고, 놓으면 얼마 뒤 사라진다.
TEST(WorldIntegration_MaterialHoldKeepsFullTextures) {
    HoldRig rig;
    (void)rig.UseTexture(TextureRenderState::Ready);
    REQUIRE(rig.Begin());
    RenderMaterialHold hold = rig.Take();
    REQUIRE(rig.Settles(hold, HoldState::Ready) && rig.Step(HoldFullTextureFrames));
    CHECK(rig.Users(HeldTexture) == 1 && hold.State() == HoldState::Ready);
    hold.Reset();
    REQUIRE(rig.Step(HoldFullTextureFrames));
    CHECK(rig.Users(HeldTexture) == 0);
}

} // namespace rocks::test
