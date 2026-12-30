#include "MeshLodTestSupport.h"
#include "ShaderBundleTestSupport.h"
#include "TextureUseTestSupport.h"

#include <Base/InitializerList.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderData/RenderMeshPolyte.h>
#include <RenderData/RenderPolyteReport.h>
#include <TestSupport/Test.h>

// Polyte로 그릴 때만 쓰는 대체 머티리얼을 장면이 잡고 보내고 놓는 규칙의 시험이다(Docs/Design/
// Polyte 12.4절). 스킨 메시의 LOD 판정은 RenderScenePolyteLodTests.cpp에 있다.
namespace rocks::test {

namespace render_scene_polyte_material_tests_file {

using namespace rocks::test::mesh_lod_test_support;
using namespace rocks::test::shader_bundle_test_support;
using namespace rocks::test::texture_use_test_support;

constexpr AssetId FirstOverride{Guid{0x5253504d00000000ull, 1}};
constexpr AssetId NextOverride{Guid{0x5253504d00000000ull, 2}};
constexpr AssetId SecondSlotMaterial{Guid{0x5253504d00000000ull, 3}};
constexpr AssetId OriginalTexture{Guid{0x5253504d00000000ull, 4}};
constexpr AssetId OverrideTexture{Guid{0x5253504d00000000ull, 5}};
constexpr AssetId RefilledTexture{Guid{0x5253504d00000000ull, 6}};
constexpr render::RenderPolyteUse UsesOverrides{true, true, true};
constexpr render::RenderPolyteUse IgnoresOverrides{true, true, false};
// 바뀐 것을 보내고 옛것을 놓기까지 넉넉한 프레임 수다.
constexpr int32 ReleaseFrames = 4;

// Polyte가 있는 정적 메시 하나를 그리는 장면이다. MaterialAsset의 대체는 FirstOverride다.
struct PolyteMaterialRig : LodRig {
    PolyteMaterialRig() noexcept {
        resources.meshDesc.polyte = &polyte;
        resources.Ensure(MaterialAsset).polyteOverride = FirstOverride;
    }

    // 메시를 놓기만 한다. 대체의 상태는 state다.
    bool Place(MaterialRenderState state) noexcept {
        resources.Ensure(FirstOverride).state = state;
        return Begin() && AddStatic();
    }

    // 메시를 놓고 첫 packet을 받아들인다.
    bool Open(MaterialRenderState state) noexcept {
        return Place(state) && SendAdd(true);
    }

    // 다음 packet이 메시를 추가하는지다. 추가에 실린 머티리얼을 적어 둔다.
    bool SendAdd(bool accepted) noexcept {
        RenderSceneFrame frame;
        if (!Frame(frame) || Changes(frame).adds.Size() != 1) {
            return false;
        }

        const render::RenderInstanceAdd& add = Changes(frame).adds[0];
        instance = add.id;
        original = add.desc.sectionMaterials[0];
        const Span<const render::RenderMaterialId> overrides = add.desc.polyteSectionMaterials;
        added = overrides.IsEmpty() ? render::RenderMaterialId{} : overrides[0];
        const bool quiet = Changes(frame).materialAssignments.IsEmpty();
        connection->Commit(accepted);
        return quiet && Settle();
    }

    // 물체에 아무 변경도 싣지 않는 프레임이 count번 이어지는지다.
    bool Quiet(int32 count = 2) noexcept {
        for (int32 round = 0; round < count; ++round) {
            RenderSceneFrame frame;
            const bool quiet = Frame(frame) && KeepsInstances(frame) &&
                               Changes(frame).materialAssignments.IsEmpty();
            if (!Accept(*this) || !quiet) {
                return false;
            }
        }

        return true;
    }

    // packet이 이 물체의 대체를 material로 바꾸는 배정 하나만 싣는지다.
    bool Assigns(const RenderSceneFrame& frame, render::RenderMaterialId material) const noexcept {
        const Span<const render::RenderMaterialAssignment> sent =
            Changes(frame).materialAssignments;
        return KeepsInstances(frame) && sent.Size() == 1 && sent[0].instance == instance &&
               sent[0].section == 0 && sent[0].material == original &&
               sent[0].polyteMaterial == material;
    }

    // 렌더러가 packet을 적용하며 답을 적은 것처럼 한다. 장면은 다음 프레임에 읽는다.
    bool Answer(render::RenderPolyteUse use) noexcept {
        RenderSceneFrame frame;
        if (!Frame(frame) || frame.packets[0].polyteReport == nullptr) {
            return false;
        }

        frame.packets[0].polyteReport->Write(frame.packets[0].scene.index, use);
        return Accept(*this);
    }

    render::RenderMeshPolyteDesc polyte;
    render::RenderInstanceId instance;
    // 추가에 실린 원래 머티리얼과 대체다.
    render::RenderMaterialId original;
    render::RenderMaterialId added;
};

// 텍스처 사용 기록까지 보는 장면이다.
struct PolyteTextureRig : TextureUseRig {
    PolyteTextureRig() noexcept {
        density = DensityOf(10.0f);
        resources.sectionUvDensities = Span<const MeshUvDensity>(&density, 1);
        resources.meshDesc.polyte = &polyte;
        FakeResources::Entry& material = resources.Ensure(MaterialAsset);
        material.state = MaterialRenderState::Ready;
        material.polyteOverride = FirstOverride;
        material.textures = Span<const AssetId>(&OriginalTexture, 1);
        resources.Ensure(FirstOverride).textures = Span<const AssetId>(&OverrideTexture, 1);
    }

    MeshUvDensity density;
    render::RenderMeshPolyteDesc polyte;
};

} // namespace render_scene_polyte_material_tests_file

using namespace render_scene_polyte_material_tests_file;

// 처음 그리는 물체는 대체를 기다리지 않는다. 준비되면 배정 하나를 보내고, 거부되면 다시 보낸다.
TEST(WorldIntegration_PolyteMaterialArrivesAfterTheAdd) {
    PolyteMaterialRig rig;
    REQUIRE(rig.Open(MaterialRenderState::Loading));
    CHECK(rig.added.IsNull() && !rig.original.IsNull());
    CHECK(rig.Users(FirstOverride) == 1);
    CHECK(rig.Quiet());

    rig.resources.Ensure(FirstOverride).state = MaterialRenderState::Ready;
    for (const bool accepted : {false, true}) {
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        REQUIRE(Changes(frame).materialAdds.Size() == 1);
        CHECK(rig.Assigns(frame, Changes(frame).materialAdds[0].id));
        rig.connection->Commit(accepted);
    }

    CHECK(rig.Quiet());
}

// 이미 준비된 대체는 추가에 실린다. 추가가 거부되면 다음 추가에 다시 실리고, 배정은 가지 않는다.
TEST(WorldIntegration_PolyteMaterialGoesWithTheAdd) {
    PolyteMaterialRig rig;
    REQUIRE(rig.Place(MaterialRenderState::Ready));
    REQUIRE(rig.SendAdd(false));
    CHECK(!rig.added.IsNull());
    REQUIRE(rig.SendAdd(true));
    CHECK(rig.added == rig.connection->MaterialIdOf(FirstOverride) && rig.added != rig.original);
    CHECK(rig.Quiet());
}

// Polyte로 그리지 않을 물체는 대체를 로드하지 않는다. 로드하지 못한 대체는 없는 것과 같다.
TEST(WorldIntegration_PolyteMaterialNeedsPolyte) {
    enum class Case : uint8 {
        NoPolyteMesh,
        NoOverride,
        Disallowed,
        ForceDisabled,
        FailedOverride
    };

    for (const Case tested : {Case::NoPolyteMesh, Case::NoOverride, Case::Disallowed,
                              Case::ForceDisabled, Case::FailedOverride}) {
        PolyteMaterialRig rig;
        const bool fails = tested == Case::FailedOverride;
        if (tested == Case::NoPolyteMesh) {
            rig.resources.meshDesc.polyte = nullptr;
        }

        if (tested == Case::NoOverride) {
            rig.resources.Ensure(MaterialAsset).polyteOverride = AssetId{};
        }

        REQUIRE(rig.Place(fails ? MaterialRenderState::Failed : MaterialRenderState::Ready));
        REQUIRE(rig.Static([tested](StaticMeshComponent& mesh) noexcept {
            mesh.SetDisallowNanite(tested == Case::Disallowed);
            mesh.SetForceDisableNanite(tested == Case::ForceDisabled);
            return true;
        }));
        REQUIRE(rig.SendAdd(true));
        CHECK(rig.added.IsNull());
        CHECK(rig.Quiet());
        CHECK(rig.Users(FirstOverride) == (fails ? 1 : 0));
    }
}

// 그리는 도중에 컴포넌트가 Polyte를 끄면 대체를 놓고, 켜면 다시 잡는다.
TEST(WorldIntegration_PolyteMaterialFollowsTheComponent) {
    PolyteMaterialRig rig;
    REQUIRE(rig.Open(MaterialRenderState::Ready));
    for (const bool disallow : {true, false}) {
        REQUIRE(rig.Static([disallow](StaticMeshComponent& mesh) noexcept {
            mesh.SetDisallowNanite(disallow);
            return true;
        }));
        REQUIRE(rig.Run(ReleaseFrames));
        CHECK(rig.Users(FirstOverride) == (disallow ? 0 : 1));
        CHECK(rig.Users(MaterialAsset) == 1);
    }
}

// 렌더러가 대체를 쓰지 않는다고 답하면 빼는 배정이 받아들여진 뒤에 놓는다. 다시 쓰면 다시 잡는다.
TEST(WorldIntegration_PolyteMaterialFollowsTheRenderer) {
    PolyteMaterialRig rig;
    REQUIRE(rig.Open(MaterialRenderState::Ready));
    REQUIRE(rig.Answer(IgnoresOverrides));
    for (const bool accepted : {false, true}) {
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        CHECK(rig.Assigns(frame, render::RenderMaterialId{}));
        CHECK(Changes(frame).materialRemoves.IsEmpty());
        CHECK(rig.Users(FirstOverride) == 1);
        rig.connection->Commit(accepted);
    }

    CHECK(rig.Quiet(ReleaseFrames));
    CHECK(rig.Users(FirstOverride) == 0);

    REQUIRE(rig.Answer(UsesOverrides));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(rig.Assigns(frame, rig.connection->MaterialIdOf(FirstOverride)));
    rig.connection->Commit(true);
    CHECK(rig.Quiet() && rig.Users(FirstOverride) == 1);
}

// 머티리얼을 다시 저장해 대체가 바뀌면 배정만 보낸다. 옛 대체는 새 배정이 받아들여진 뒤에 놓는다.
TEST(WorldIntegration_PolyteMaterialChangesWithoutNewInstance) {
    PolyteMaterialRig rig;
    REQUIRE(rig.Open(MaterialRenderState::Ready));
    rig.resources.Ensure(NextOverride).state = MaterialRenderState::Ready;
    rig.resources.Ensure(MaterialAsset).polyteOverride = NextOverride;
    rig.resources.listedMaterials[0] = MaterialAsset;
    for (const bool accepted : {false, true}) {
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        const render::RenderMaterialId next = rig.connection->MaterialIdOf(NextOverride);
        CHECK(!next.IsNull() && next != rig.added && rig.Assigns(frame, next));
        CHECK(Changes(frame).materialRemoves.IsEmpty());
        CHECK(rig.Users(FirstOverride) == 1);
        rig.connection->Commit(accepted);
    }

    CHECK(rig.Quiet(ReleaseFrames));
    CHECK(rig.Users(FirstOverride) == 0 && rig.Users(NextOverride) == 1);
}

// 셰이더가 아직 없는 대체는 보내지 않는다. 처음 그리는 물체는 그동안 원래 머티리얼로, 대체가 바뀐
// 물체는 앞의 대체로 그린다.
TEST(WorldIntegration_PolyteMaterialWaitsForShaders) {
    // 장면보다 오래 산다(연결이 호스트를 가리킨다).
    SystemAllocator allocator;
    render::EngineShaderHost host(allocator);
    BundleStateProvider provider;
    BundleDesc drawn(allocator, 1);
    BundleDesc first(allocator, 2);
    BundleDesc next(allocator, 3);
    REQUIRE(drawn.ok && first.ok && next.ok);
    const uint64 bundles[] = {drawn.bundle, first.bundle, next.bundle};
    const auto publish = [&](usize count) noexcept {
        return host.ProjectBundles()
            .Publish(render::ProjectBundleSource::Provider, StringView(BundleTestFormat),
                     Span<const uint64>(bundles, count))
            .IsOk();
    };
    REQUIRE(host.AttachProvider(provider) && publish(1));

    PolyteMaterialRig rig;
    rig.resources.Ensure(EngineDefaultSurfaceMaterialId).desc = &drawn.desc;
    rig.resources.Ensure(MaterialAsset).desc = &drawn.desc;
    rig.resources.Ensure(FirstOverride).desc = &first.desc;
    REQUIRE(rig.Place(MaterialRenderState::Ready));
    rig.connection->AttachShaderHost(&host);
    REQUIRE(rig.SendAdd(true));
    CHECK(rig.added.IsNull() && rig.Quiet());

    REQUIRE(publish(2));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(rig.Assigns(frame, rig.connection->MaterialIdOf(FirstOverride)));
    rig.connection->Commit(true);
    CHECK(rig.Quiet());

    FakeResources::Entry& replacement = rig.resources.Ensure(NextOverride);
    replacement.desc = &next.desc;
    replacement.state = MaterialRenderState::Ready;
    rig.resources.Ensure(MaterialAsset).polyteOverride = NextOverride;
    rig.resources.listedMaterials[0] = MaterialAsset;
    CHECK(rig.Quiet(ReleaseFrames));
    CHECK(rig.Users(FirstOverride) == 1 && rig.Users(NextOverride) == 1);

    REQUIRE(publish(3));
    REQUIRE(rig.Frame(frame));
    CHECK(rig.Assigns(frame, rig.connection->MaterialIdOf(NextOverride)));
    rig.connection->Commit(true);
    CHECK(rig.Quiet(ReleaseFrames));
    CHECK(rig.Users(FirstOverride) == 0 && rig.Users(NextOverride) == 1);
    rig.connection->AttachShaderHost(nullptr);
    host.DetachProvider(provider);
}

// 로드하지 못했던 대체를 고쳐 저장하면 배정을 보낸다.
TEST(WorldIntegration_PolyteMaterialRecoversAFailedOverride) {
    PolyteMaterialRig rig;
    REQUIRE(rig.Open(MaterialRenderState::Failed));
    CHECK(rig.added.IsNull() && rig.Quiet());
    rig.resources.Ensure(FirstOverride).state = MaterialRenderState::Ready;
    rig.resources.listedMaterials[0] = FirstOverride;
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::RenderMaterialId recovered = rig.connection->MaterialIdOf(FirstOverride);
    CHECK(!recovered.IsNull() && rig.Assigns(frame, recovered));
    rig.connection->Commit(true);
    CHECK(rig.Quiet());
}

// 옛 모습을 대신하는 메시는 새 섹션의 대체까지 기다린다. 로드하지 못한 대체는 기다리지 않는다.
TEST(WorldIntegration_PolyteMaterialHoldsAReplacement) {
    for (const MaterialRenderState settled :
         {MaterialRenderState::Ready, MaterialRenderState::Failed}) {
        PolyteMaterialRig rig;
        // LOD 1만 섹션이 둘이다.
        rig.resources.twoSectionLod = 1;
        FakeResources::Entry& second = rig.resources.Ensure(SecondSlotMaterial);
        second.state = MaterialRenderState::Ready;
        second.polyteOverride = NextOverride;
        REQUIRE(rig.Place(MaterialRenderState::Ready));
        StaticMeshLoadInfo info = rig.MeshInfo();
        info.materialSlotCount = 2;
        REQUIRE(info.renderSlotMaterials.TryPushBack(SecondSlotMaterial));
        REQUIRE(rig.ApplyMesh(info) && rig.SendAdd(true));

        REQUIRE(rig.Static(
            [](StaticMeshComponent& mesh) noexcept { return mesh.SetForcedLodModel(2).IsOk(); }));
        CHECK(rig.Quiet(3));
        CHECK(rig.scene->PendingPrimitives() == 1 && rig.Users(NextOverride) == 1);

        rig.resources.Ensure(NextOverride).state = settled;
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        REQUIRE(Swaps(frame));
        const render::RenderInstanceMeshUpdate& update = Changes(frame).meshUpdates[0];
        REQUIRE(update.sectionMaterials.Size() == 2 && update.polyteSectionMaterials.Size() == 2);
        CHECK(update.polyteSectionMaterials[0] == rig.added);
        const bool draws = settled == MaterialRenderState::Ready;
        CHECK(update.polyteSectionMaterials[1].IsNull() == !draws);
        CHECK(!draws ||
              update.polyteSectionMaterials[1] == rig.connection->MaterialIdOf(NextOverride));
        CHECK(Changes(frame).materialAssignments.IsEmpty());
        rig.connection->Commit(true);
        CHECK(rig.Quiet());
    }
}

// 런타임 머티리얼은 부모의 대체를 쓴다. 부모의 새 판이 대체를 바꾸면 따라 바뀐다.
TEST(WorldIntegration_PolyteMaterialOfARuntimeMaterial) {
    PolyteMaterialRig rig;
    REQUIRE(rig.Open(MaterialRenderState::Ready));
    REQUIRE(rig.Static([](StaticMeshComponent& mesh) noexcept {
        return mesh.CreateRuntimeMaterial(0, MaterialAsset).IsOk();
    }));
    Span<const render::RenderMaterialId> materials;
    Span<const render::RenderMaterialId> overrides;
    RenderSceneFrame frame;
    for (int32 round = 0; round < ReleaseFrames && materials.IsEmpty(); ++round) {
        REQUIRE(rig.Frame(frame));
        if (!Changes(frame).adds.IsEmpty()) {
            materials = Changes(frame).adds[0].desc.sectionMaterials;
            overrides = Changes(frame).adds[0].desc.polyteSectionMaterials;
        } else if (!Changes(frame).meshUpdates.IsEmpty()) {
            materials = Changes(frame).meshUpdates[0].sectionMaterials;
            overrides = Changes(frame).meshUpdates[0].polyteSectionMaterials;
        }

        rig.connection->Commit(true);
    }

    REQUIRE(materials.Size() == 1 && overrides.Size() == 1);
    CHECK(materials[0] != rig.original && overrides[0] == rig.added);
    CHECK(rig.Quiet(ReleaseFrames) && rig.Users(FirstOverride) == 1);

    rig.resources.Ensure(NextOverride).state = MaterialRenderState::Ready;
    rig.resources.Ensure(MaterialAsset).polyteOverride = NextOverride;
    rig.resources.listedMaterials[0] = MaterialAsset;
    REQUIRE(rig.Run(ReleaseFrames));
    CHECK(rig.Users(FirstOverride) == 0 && rig.Users(NextOverride) == 1);
}

// 텍스처 스트리밍은 두 머티리얼의 텍스처를 모두 센다. 밀도는 같은 섹션의 것이고, bounds의 여유는
// 큰 쪽이다. 아직 준비되지 않은 대체는 세지 않는다.
TEST(WorldIntegration_PolyteMaterialStreamsItsTextures) {
    constexpr float OverrideReach = 50.0f;
    PolyteTextureRig rig;
    FakeResources::Entry& entry = rig.resources.Ensure(FirstOverride);
    ObjectHandle actor;
    REQUIRE(rig.Begin() && !rig.AddMesh(actor).IsNull() && rig.Step());
    REQUIRE(rig.recorded.LiveCount() == 1);
    CHECK(rig.recorded.UseOf(OriginalTexture) != nullptr);
    CHECK(rig.recorded.UseOf(OverrideTexture) == nullptr);
    CHECK(rig.recorded.Live()->place.margin < OverrideReach);

    entry.worldOffsetReach = OverrideReach;
    entry.state = MaterialRenderState::Ready;
    REQUIRE(rig.Step());
    const TextureUse* const used = rig.recorded.UseOf(OriginalTexture);
    REQUIRE(used != nullptr && used->kind == TextureUseKind::Measured);
    CHECK(rig.recorded.Measures(OverrideTexture, used->texelFactor));
    CHECK(rig.recorded.Live()->place.margin >= OverrideReach);

    // 대체의 텍스처만 바뀌어도 다시 적는다.
    entry.textures = Span<const AssetId>(&RefilledTexture, 1);
    rig.resources.refilledMaterials[0] = FirstOverride;
    REQUIRE(rig.Step());
    CHECK(rig.recorded.UseOf(RefilledTexture) != nullptr);
    CHECK(rig.recorded.UseOf(OverrideTexture) == nullptr);
    CHECK(rig.recorded.UseOf(OriginalTexture) != nullptr && rig.recorded.LiveCount() == 1);
}

} // namespace rocks::test
