#include "MeshLodTestSupport.h"
#include "RuntimeMaterialTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <RenderData/RenderMeshPolyte.h>
#include <RenderData/RenderPolyteReport.h>
#include <TestSupport/Test.h>

// Polyte로 그리는 스킨 메시의 LOD 시험이다(Docs/Design/Polyte 8.1.1절). 멀어지면 평가하는 LOD만
// 바뀌고, LOD 0을 계속 그린다. 렌더러, 컴포넌트, 머티리얼, 메시 가운데 하나라도 막으면 고른 LOD를
// 그리고, 풀리면 LOD 0으로 돌아온다.
namespace rocks::test {

namespace render_scene_polyte_lod_tests_file {

using namespace rocks::test::mesh_lod_test_support;
using material::PolyteMaterialSupport;

constexpr int32 FarLod = 2;
constexpr render::RenderPolyteUse Draws{true, true};
constexpr render::RenderPolyteUse OnlyOpaque{true, false};
constexpr render::RenderPolyteUse DrawsNothing{false, true};
constexpr render::RenderPolyteUse IgnoresNearOverride{true, true, false};
// LOD 0만 slot 1을 쓴다. 그 머티리얼이 LOD 0의 Polyte만 막게 한다.
constexpr uint32 NearSlots[] = {0, 1};
constexpr uint32 FarSlots[] = {0};
constexpr AssetId NearMaterial = LightFunctionAsset;
constexpr AssetId OtherNearMaterial = BrokenLightFunctionAsset;
// NearMaterial의 Polyte 대체 머티리얼이다.
constexpr AssetId NearOverride{Guid{0x5253504c00000000ull, 1}};
// 막은 것을 찾고, 새 LOD를 올리고, 컴포넌트가 바꾸고, 옛것을 놓기까지 넉넉한 프레임 수다.
constexpr int32 SettleFrames = 6;

struct PolyteRig : SkinnedLodRig {
    explicit PolyteRig(int32 minLod = 0) noexcept : SkinnedLodRig(minLod) {
        plain = assets.ReadWithLods(allocator, MeshLodCount);
        ready = ready && plain;
        if (lods) {
            // 방금 만든 사본이라 아직 아무도 읽지 않는다.
            const_cast<SkinnedMeshShared&>(*lods).hasPolyte = true;
        }

        for (render::RenderPath& path : renderPaths) {
            path = render::RenderPath::Deferred;
        }

        resources.skinnedPolyte = &polyte;
        resources.Ensure(NearMaterial).state = MaterialRenderState::Ready;
        resources.Ensure(OtherNearMaterial).state = MaterialRenderState::Ready;
    }

    // 평가하는 LOD다.
    int32 Predicted(ObjectHandle mesh) noexcept {
        auto lod = world->With<SkeletalMeshComponent>(
            mesh, [](SkeletalMeshComponent& value) noexcept { return value.PredictedLod(); });
        return lod ? lod.Value() : -1;
    }

    // 렌더러가 packet을 적용하며 답을 적은 것처럼 한다. 장면은 다음 프레임에 읽는다.
    bool Answer(render::RenderPolyteUse use) noexcept {
        RenderSceneFrame frame;
        if (!ViewFrame(frame) || !KeepsInstances(frame) ||
            frame.packets[0].polyteReport == nullptr) {
            return false;
        }

        frame.packets[0].polyteReport->Write(frame.packets[0].scene.index, use);
        connection->Commit(true);
        return true;
    }

    bool AssignNear(ObjectHandle mesh, AssetId material) noexcept {
        SoftObjectRef<MaterialBase> next(allocator);
        return next.TryAssign(material, {}).IsOk() &&
               Skinned(mesh, [&next](SkeletalMeshComponent& value) noexcept {
                   return value.SetMaterial(1, next).IsOk();
               });
    }

    // LOD 0만 두 번째 머티리얼을 쓰는 메시를 놓고 멀리서 LOD 0을 그린다.
    bool ShowFar() noexcept {
        resources.lodSectionSlots[0] = NearSlots;
        resources.lodSectionSlots[1] = FarSlots;
        resources.lodSectionSlots[FarLod] = FarSlots;
        return ShowSkinned() && AssignNear(component, NearMaterial) && Run(SettleFrames) &&
               MoveCamera(SkinnedDistances[FarLod]) && StaysFor(2) && DrawsLods(FarLod, 0);
    }

    bool DrawsLods(int32 predicted, int32 drawn) noexcept {
        return Predicted(component) == predicted && Lod(component) == drawn;
    }

    // 더 바뀌지 않고 메시 하나만 쥐고 있는지다.
    bool Settles(int32 predicted, int32 drawn) noexcept {
        return Run(SettleFrames) && StaysFor(SettleFrames) && DrawsLods(predicted, drawn) &&
               Users(HeroAsset) == 1;
    }

    // component를 leader로 하는 메시를 붙인다. 프레임을 보내지 않는다.
    ObjectHandle AttachFollower(bool hasPolyte) noexcept {
        const SharedPtr<const SkinnedMeshShared> kept = lods;
        lods = hasPolyte ? lods : plain;
        const ObjectHandle follower = AddSkinned(VillainAsset);
        lods = kept;
        const bool linked =
            !follower.IsNull() && Skinned(follower, [this](SkeletalMeshComponent& mesh) noexcept {
                return mesh.SetLeaderPoseComponent(component).IsOk();
            });
        return linked ? follower : ObjectHandle{};
    }

    ObjectHandle AddFollower(bool hasPolyte) noexcept {
        const ObjectHandle follower = AttachFollower(hasPolyte);
        return Run(SettleFrames) ? follower : ObjectHandle{};
    }

    // 멀리서 LOD 0을 그리는 leader와, 같은 머티리얼을 쓰는 Polyte follower다.
    ObjectHandle ShowFarWithFollower() noexcept {
        const ObjectHandle follower = ShowFar() ? AddFollower(true) : ObjectHandle{};
        return !follower.IsNull() && AssignNear(follower, NearMaterial) && Run(SettleFrames)
                   ? follower
                   : ObjectHandle{};
    }

    // component의 메시를 asset으로 바꾼다. 데이터는 같다.
    bool UseMesh(AssetId asset) noexcept {
        return Skinned(component, [&](SkeletalMeshComponent& mesh) noexcept {
            SoftObjectRef<SkinnedAsset> next(allocator);
            return next.TryAssign(asset, {}).IsOk() && mesh.SetSkinnedAsset(next).IsOk() &&
                   mesh.ApplyLoadedSkinnedMesh(asset, lods).IsOk();
        });
    }

    // 프레임마다 이 두 LOD인지다.
    bool KeepsLods(int32 predicted, int32 drawn) noexcept {
        for (int32 round = 0; round < SettleFrames; ++round) {
            if (!Run(1) || !DrawsLods(predicted, drawn)) {
                return false;
            }
        }

        return true;
    }

    render::RenderMeshPolyteDesc polyte;
    // Polyte가 없는 같은 메시다.
    SharedPtr<const SkinnedMeshShared> plain;
};

} // namespace render_scene_polyte_lod_tests_file

using namespace render_scene_polyte_lod_tests_file;

// 멀어지고 가까워져도 인스턴스와 자원은 그대로이고 평가하는 LOD만 따라간다.
TEST(WorldIntegration_PolyteLodKeepsDrawingLodZero) {
    PolyteRig rig;
    REQUIRE(rig.ShowSkinned());
    for (const int32 lod : {1, 2, 0, 2, 1, 0}) {
        REQUIRE(rig.MoveCamera(SkinnedDistances[lod]));
        CHECK(rig.StaysFor(2));
        CHECK(rig.DrawsLods(lod, 0));
        CHECK(rig.resources.lastMeshKey.lod == 0 && rig.Users(HeroAsset) == 1);
    }

    // 그리는 LOD가 그대로여서 새 자세를 이어서 보낸다. 컴포넌트는 view가 바뀐 다음다음 프레임에
    // 평가하는 LOD를 바꾼다.
    REQUIRE(rig.MoveCamera(SkinnedDistances[FarLod]));
    REQUIRE(rig.StaysFor(1));
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    CHECK(KeepsInstances(frame) && Changes(frame).skinPoses.Size() == 1);
    rig.connection->Commit(true);
}

// 처음부터 멀리 있어도 LOD 0을 그린다. Polyte가 없는 메시는 고른 LOD를 그린다.
TEST(WorldIntegration_PolyteLodStartsAtLodZero) {
    for (const bool hasPolyte : {true, false}) {
        PolyteRig rig;
        rig.lods = hasPolyte ? rig.lods : rig.plain;
        REQUIRE(rig.ready && rig.MoveCamera(SkinnedDistances[FarLod]));
        rig.component = rig.AddSkinned();
        REQUIRE(!rig.component.IsNull());
        CHECK(rig.Settles(FarLod, hasPolyte ? 0 : FarLod));
    }
}

// 렌더러의 답이 바뀌면 새 LOD를 올린 뒤에 바꾼다. Masked는 allowsMasked를 따른다.
TEST(WorldIntegration_PolyteLodFollowsTheRenderer) {
    PolyteRig rig;
    REQUIRE(rig.ShowFar());
    REQUIRE(rig.Answer(DrawsNothing));
    CHECK(rig.SwitchesTo(FarLod));
    CHECK(rig.Settles(FarLod, FarLod));
    REQUIRE(rig.Answer(Draws));
    CHECK(rig.SwitchesTo(0));
    CHECK(rig.Settles(FarLod, 0));

    // 불투명 머티리얼은 Masked를 막아도 그대로다.
    REQUIRE(rig.Answer(OnlyOpaque));
    CHECK(rig.StaysFor(3));
    rig.resources.Ensure(NearMaterial).polyte = PolyteMaterialSupport::Masked;
    CHECK(rig.SwitchesTo(FarLod));
    CHECK(rig.Settles(FarLod, FarLod));
    REQUIRE(rig.Answer(Draws));
    CHECK(rig.SwitchesTo(0));
    CHECK(rig.Settles(FarLod, 0));
}

// Polyte를 그리는 view가 하나도 없으면 고른 LOD를 그린다. 이번에 다시 그리지 않은 view도 센다.
// view가 없는 프레임에는 바꾸지 않는다.
TEST(WorldIntegration_PolyteLodFollowsTheViews) {
    PolyteRig rig;
    REQUIRE(rig.ShowFar());
    rig.renderPaths[0] = render::RenderPath::ForwardPlus;
    CHECK(rig.StaysFor(1));
    CHECK(rig.SwitchesTo(FarLod));
    CHECK(rig.Settles(FarLod, FarLod));
    rig.viewCount = 0;
    CHECK(rig.StaysFor(3) && rig.DrawsLods(FarLod, FarLod));

    rig.viewCount = 1;
    rig.renderPaths[0] = render::RenderPath::Deferred;
    CHECK(rig.StaysFor(1));
    CHECK(rig.SwitchesTo(0));
    CHECK(rig.Settles(FarLod, 0));
    rig.viewCount = 0;
    CHECK(rig.StaysFor(3) && rig.DrawsLods(FarLod, 0));
    rig.viewCount = 1;

    // 경로 추적 view는 Polyte를 그리지 않는다.
    const render::RenderMode raster = rig.renderMode;
    rig.renderMode = render::RenderMode::PathTracing;
    CHECK(rig.StaysFor(1));
    CHECK(rig.SwitchesTo(FarLod));
    rig.renderMode = raster;
    CHECK(rig.Settles(FarLod, 0));

    // Deferred view는 앞 그림을 남기고 Forward+ view만 다시 그린다.
    rig.cameras[1] = rig.cameras[0];
    rig.renderPaths[1] = render::RenderPath::ForwardPlus;
    rig.viewCount = 2;
    CHECK(rig.StaysFor(2));
    rig.keepsFirstView = true;
    CHECK(rig.StaysFor(4) && rig.DrawsLods(FarLod, 0));
    rig.keepsFirstView = false;
    rig.renderPaths[0] = render::RenderPath::ForwardPlus;
    CHECK(rig.StaysFor(1));
    CHECK(rig.SwitchesTo(FarLod));
}

// 새로 그릴 LOD가 준비될 때까지 지금 LOD를 그린다. 그동안 평가하는 LOD도 그대로다.
TEST(WorldIntegration_PolyteLodWaitsForResources) {
    PolyteRig rig;
    REQUIRE(rig.ShowFar());
    rig.resources.waitingLod = FarLod;
    REQUIRE(rig.Answer(DrawsNothing));
    CHECK(rig.StaysFor(3));
    CHECK(rig.DrawsLods(FarLod, 0) && rig.Users(HeroAsset) == 2);
    // 기다리는 동안 풀리면 올리던 것을 놓는다.
    REQUIRE(rig.Answer(Draws));
    CHECK(rig.Settles(FarLod, 0));

    REQUIRE(rig.Answer(DrawsNothing));
    CHECK(rig.StaysFor(2));
    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    CHECK(rig.SwitchesTo(FarLod));
}

// 컴포넌트가 Polyte를 끄면 고른 LOD를 그린다.
TEST(WorldIntegration_PolyteLodFollowsTheComponent) {
    PolyteRig rig;
    REQUIRE(rig.ShowFar());
    using Setter = void (SkinnedMeshComponent::*)(bool) noexcept;
    for (const Setter set : {static_cast<Setter>(&SkinnedMeshComponent::SetDisallowNanite),
                             static_cast<Setter>(&SkinnedMeshComponent::SetForceDisableNanite)}) {
        for (const bool disables : {true, false}) {
            REQUIRE(rig.Skinned(rig.component, [&](SkeletalMeshComponent& mesh) noexcept {
                (mesh.*set)(disables);
                return true;
            }));
            CHECK(rig.Settles(FarLod, disables ? FarLod : 0));
        }
    }

    // 고정 LOD를 풀면 LOD 0으로 돌아온다.
    for (const int32 model : {2, 0}) {
        REQUIRE(rig.Skinned(rig.component, [&](SkeletalMeshComponent& mesh) noexcept {
            return mesh.SetForcedLodModel(model).IsOk();
        }));
        // 고정을 풀면 고른 LOD를 거치지 않는다.
        CHECK(model != 0 || rig.KeepsLods(FarLod, 0));
        CHECK(model == 0 ? rig.Settles(FarLod, 0) : rig.Settles(1, 1));
    }

    // 멀리서 메시를 바꿔도 고른 LOD를 거치지 않는다.
    REQUIRE(rig.UseMesh(VillainAsset));
    CHECK(rig.KeepsLods(FarLod, 0));
    CHECK(rig.Users(HeroAsset) == 0 && rig.Users(VillainAsset) == 1);
}

// 최소 LOD가 0이 아니면 LOD 0을 그리지 않는다.
TEST(WorldIntegration_PolyteLodRespectsMinLod) {
    PolyteRig rig(1);
    rig.Look(SkinnedDistances[0]);
    REQUIRE(rig.ready);
    rig.component = rig.AddSkinned();
    REQUIRE(!rig.component.IsNull());
    CHECK(rig.Settles(1, 1));
    REQUIRE(rig.MoveCamera(SkinnedDistances[FarLod]));
    CHECK(rig.SwitchesTo(FarLod));
}

// LOD 0의 머티리얼이 막으면 고른 LOD를 그린다. 그 LOD가 쓰지 않는 머티리얼이어도 계속 잡아, LOD
// 0을 올렸다가 내리기를 되풀이하지 않는다.
static void CheckBlockingMaterial(bool hidesUnused) noexcept {
    PolyteRig rig;
    rig.resources.hidesUnused = hidesUnused;
    REQUIRE(rig.ShowFar());
    FakeResources::Entry& entry = rig.resources.Ensure(NearMaterial);
    entry.polyte = PolyteMaterialSupport::Unsupported;
    CHECK(rig.SwitchesTo(FarLod));
    CHECK(rig.Settles(FarLod, FarLod));
    CHECK(rig.resources.lastMeshKey.lod == FarLod && rig.Users(NearMaterial) == 1);

    // 머티리얼을 고쳐 저장하면 돌아온다.
    entry.polyte = PolyteMaterialSupport::Opaque;
    CHECK(rig.SwitchesTo(0));
    CHECK(rig.Settles(FarLod, 0) && rig.Users(NearMaterial) == 1);

    // 컴포넌트가 다른 머티리얼을 쓰면 막은 것을 놓고 돌아온다.
    entry.polyte = PolyteMaterialSupport::Unsupported;
    CHECK(rig.SwitchesTo(FarLod));
    REQUIRE(rig.AssignNear(rig.component, OtherNearMaterial));
    CHECK(rig.Settles(FarLod, 0));
    CHECK(rig.Users(NearMaterial) == 0 && rig.Users(OtherNearMaterial) == 1);

    // 새 머티리얼도 막으면 그것을 잡는다. hidesUnused면 LOD 0을 올린 뒤에야 막는지 안다. 그래도
    // LOD 0을 그리지 않는다.
    rig.resources.Ensure(OtherNearMaterial).polyte = PolyteMaterialSupport::Unsupported;
    CHECK(rig.Settles(FarLod, FarLod));
    REQUIRE(rig.AssignNear(rig.component, NearMaterial));
    CHECK(rig.KeepsLods(FarLod, FarLod));
    CHECK(rig.Settles(FarLod, FarLod));
    CHECK(rig.Users(NearMaterial) == 1 && rig.Users(OtherNearMaterial) == 0);

    // 컴포넌트를 부수면 놓는다.
    REQUIRE(rig.world->DestroyComponent(rig.component));
    REQUIRE(rig.Run(3));
    CHECK(rig.Users(NearMaterial) == 0 && rig.Users(HeroAsset) == 0);
}

TEST(WorldIntegration_PolyteLodRemembersTheBlockingMaterial) {
    for (const bool hidesUnused : {false, true}) {
        CheckBlockingMaterial(hidesUnused);
    }
}

// 대체 머티리얼이 있으면 그것으로 판정하고(Docs/Design/Polyte 12.4절), LOD 0을 올릴 때 함께
// 기다린다.
static void CheckOverrideDecides(bool hidesUnused) noexcept {
    PolyteRig rig;
    rig.resources.hidesUnused = hidesUnused;
    FakeResources::Entry& near = rig.resources.Ensure(NearMaterial);
    near.polyte = PolyteMaterialSupport::Unsupported;
    near.polyteOverride = NearOverride;
    FakeResources::Entry& replacement = rig.resources.Ensure(NearOverride);
    replacement.state = MaterialRenderState::Ready;
    REQUIRE(rig.ShowFar());
    CHECK(rig.Settles(FarLod, 0) && rig.Users(NearOverride) == 1);

    // 렌더러가 대체를 쓰지 않으면 원래 머티리얼이 막는다.
    REQUIRE(rig.Answer(IgnoresNearOverride));
    CHECK(rig.Settles(FarLod, FarLod));
    CHECK(rig.Users(NearOverride) == 0 && rig.Users(NearMaterial) == 1);

    // 다시 쓰면 대체가 준비될 때까지 지금 LOD를 그린다.
    replacement.state = MaterialRenderState::Loading;
    REQUIRE(rig.Answer(Draws));
    CHECK(rig.KeepsLods(FarLod, FarLod) && rig.Users(NearOverride) == 1);
    replacement.state = MaterialRenderState::Ready;
    CHECK(rig.Settles(FarLod, 0));

    // 대체가 막으면 원래 머티리얼과 함께 잡아 둔다.
    replacement.polyte = PolyteMaterialSupport::Unsupported;
    CHECK(rig.Settles(FarLod, FarLod));
    CHECK(rig.Users(NearOverride) == 1 && rig.Users(NearMaterial) == 1);

    // 로드하지 못한 대체는 없는 것으로 보되 잡아 둔다. 놓으면 다시 로드해 보려고 LOD 0을 되풀이해
    // 올린다.
    replacement.polyte = PolyteMaterialSupport::Opaque;
    CHECK(rig.Settles(FarLod, 0));
    replacement.state = MaterialRenderState::Failed;
    CHECK(rig.Settles(FarLod, FarLod));
    CHECK(rig.Users(NearOverride) == 1 && rig.Users(NearMaterial) == 1);
    replacement.state = MaterialRenderState::Ready;
    CHECK(rig.Settles(FarLod, 0));

    // 대체를 없애고 저장하면 원래 머티리얼로 판정한다.
    near.polyteOverride = AssetId{};
    near.polyte = PolyteMaterialSupport::Opaque;
    rig.resources.listedMaterials[0] = NearMaterial;
    CHECK(rig.Settles(FarLod, 0));
    CHECK(rig.Users(NearOverride) == 0 && rig.Users(NearMaterial) == 1);
}

TEST(WorldIntegration_PolyteLodJudgesTheOverrideMaterial) {
    for (const bool hidesUnused : {false, true}) {
        CheckOverrideDecides(hidesUnused);
    }
}

// 런타임 머티리얼은 부모가 막으면 막는다. 막은 것을 잡으므로 다른 LOD를 그리는 동안에도 남는다.
// 런타임 머티리얼은 부모의 새 판이 나왔다는 알림(listedMaterials)을 받아 다시 읽는다.
TEST(WorldIntegration_PolyteLodRemembersARuntimeMaterial) {
    PolyteRig rig;
    runtime_material_test_support::ParentMaterial parent(rig.allocator);
    parent.Install(rig.resources);
    REQUIRE(parent.ready && rig.ShowFar());
    RuntimeMaterialId made;
    REQUIRE(rig.Skinned(rig.component, [&made](SkeletalMeshComponent& mesh) noexcept {
        auto created = mesh.CreateRuntimeMaterial(1, NearMaterial);
        made = created ? created.Value() : RuntimeMaterialId{};
        return created.IsOk();
    }));
    CHECK(rig.Settles(FarLod, 0));
    rig.resources.Ensure(NearMaterial).polyte = PolyteMaterialSupport::Unsupported;
    rig.resources.listedMaterials[0] = NearMaterial;
    CHECK(rig.Settles(FarLod, FarLod));
    CHECK(rig.scene->RuntimeMaterials().Find(made) != nullptr);
    rig.resources.Ensure(NearMaterial).polyte = PolyteMaterialSupport::Opaque;
    rig.resources.listedMaterials[0] = NearMaterial;
    CHECK(rig.Settles(FarLod, 0));
}

// 막는 머티리얼을 쓰는 메시가 처음부터 멀리 있어도 한 번만 정한다.
TEST(WorldIntegration_PolyteLodSettlesWhenItStartsBlocked) {
    PolyteRig rig;
    REQUIRE(rig.ready && rig.MoveCamera(SkinnedDistances[FarLod]));
    rig.resources.Ensure(MaterialAsset).polyte = PolyteMaterialSupport::Unsupported;
    rig.component = rig.AddSkinned();
    REQUIRE(!rig.component.IsNull());
    CHECK(rig.Settles(FarLod, FarLod));

    // 연결을 떼면 막은 것도 놓는다.
    REQUIRE(rig.scene->AttachConnection(nullptr));
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame) && Accept(rig));
    CHECK(rig.Users(HeroAsset) == 0 && rig.Users(MaterialAsset) == 0);
}

// 쓸 수 없는 머티리얼은 엔진 기본 머티리얼로 그리므로 막지 않는다.
TEST(WorldIntegration_PolyteLodIgnoresFailedMaterials) {
    PolyteRig rig;
    REQUIRE(rig.ShowFar());
    FakeResources::Entry& entry = rig.resources.Ensure(NearMaterial);
    entry.polyte = PolyteMaterialSupport::Unsupported;
    entry.state = MaterialRenderState::Failed;
    CHECK(rig.Settles(FarLod, 0));
}

// page 소스를 열지 못했거나 올리지 못한 LOD 0은 새 메시가 올 때까지 다시 하지 않는다.
TEST(WorldIntegration_PolyteLodRemembersTheBrokenMesh) {
    PolyteRig rig;
    REQUIRE(rig.ShowFar());
    rig.resources.skinnedPolyte = nullptr;
    CHECK(rig.SwitchesTo(FarLod));
    CHECK(rig.Settles(FarLod, FarLod));
    CHECK(rig.resources.lastMeshKey.lod == FarLod);

    // 다른 메시로 바꾸면 다시 본다.
    rig.resources.skinnedPolyte = &rig.polyte;
    REQUIRE(rig.UseMesh(VillainAsset) && rig.Run(SettleFrames));
    CHECK(rig.StaysFor(SettleFrames) && rig.DrawsLods(FarLod, 0));

    // LOD 0을 올리지 못해도 멀어지고 가까워지는 LOD는 따라간다.
    REQUIRE(rig.Answer(DrawsNothing));
    REQUIRE(rig.SwitchesTo(FarLod) && rig.Run(SettleFrames));
    rig.resources.waitingLod = 0;
    rig.resources.waitingLodFailed = true;
    REQUIRE(rig.Answer(Draws));
    REQUIRE(rig.Run(SettleFrames));
    CHECK(rig.DrawsLods(FarLod, FarLod));
    REQUIRE(rig.MoveCamera(SkinnedDistances[1]));
    REQUIRE(rig.Run(SettleFrames));
    CHECK(rig.DrawsLods(1, 1));
}

// leader와 follower 가운데 하나만 Polyte여도 LOD를 함께 바꾼다. 보통 메시가 새 LOD를 기다리면
// Polyte인 쪽의 평가하는 LOD도 기다린다.
TEST(WorldIntegration_PolyteLodSwitchesWithFollowers) {
    for (const bool leaderHasPolyte : {true, false}) {
        PolyteRig rig;
        const SharedPtr<const SkinnedMeshShared> withPolyte = rig.lods;
        rig.lods = leaderHasPolyte ? withPolyte : rig.plain;
        REQUIRE(rig.ShowSkinned());
        rig.lods = withPolyte;
        const ObjectHandle follower = rig.AddFollower(!leaderHasPolyte);
        REQUIRE(!follower.IsNull());
        const AssetId plainAsset = leaderHasPolyte ? VillainAsset : HeroAsset;
        const ObjectHandle plainMesh = leaderHasPolyte ? follower : rig.component;
        const ObjectHandle polyteMesh = leaderHasPolyte ? rig.component : follower;

        rig.resources.waitingLod = FarLod;
        REQUIRE(rig.MoveCamera(SkinnedDistances[FarLod]));
        CHECK(rig.StaysFor(3));
        CHECK(rig.Predicted(rig.component) == 0 && rig.Predicted(follower) == 0);
        CHECK(rig.Users(plainAsset) == 2);
        rig.resources.waitingLod = NumericLimits<uint32>::Max();
        REQUIRE(rig.Run(SettleFrames));
        CHECK(rig.StaysFor(2));
        CHECK(rig.Predicted(rig.component) == FarLod && rig.Predicted(follower) == FarLod);
        CHECK(rig.Lod(plainMesh) == FarLod && rig.Lod(polyteMesh) == 0);
        CHECK(rig.Users(HeroAsset) == 1 && rig.Users(VillainAsset) == 1);

        // 렌더러가 Polyte를 끄면 Polyte인 쪽만 바뀐다.
        REQUIRE(rig.Answer(DrawsNothing));
        REQUIRE(rig.Run(SettleFrames));
        CHECK(rig.Lod(plainMesh) == FarLod && rig.Lod(polyteMesh) == FarLod);
        REQUIRE(rig.Answer(Draws));
        REQUIRE(rig.Run(SettleFrames));
        CHECK(rig.Lod(plainMesh) == FarLod && rig.Lod(polyteMesh) == 0);
        CHECK(rig.StaysFor(2));
        CHECK(rig.Users(HeroAsset) == 1 && rig.Users(VillainAsset) == 1);
    }
}

// follower의 머티리얼이 막으면 그 follower만 고른 LOD를 그린다.
TEST(WorldIntegration_PolyteLodBlocksOneFollower) {
    PolyteRig rig;
    const ObjectHandle follower = rig.ShowFarWithFollower();
    REQUIRE(!follower.IsNull());
    CHECK(rig.Lod(rig.component) == 0 && rig.Lod(follower) == 0);
    rig.resources.Ensure(OtherNearMaterial).polyte = PolyteMaterialSupport::Unsupported;
    REQUIRE(rig.AssignNear(follower, OtherNearMaterial) && rig.Run(SettleFrames));
    CHECK(rig.StaysFor(2));
    CHECK(rig.DrawsLods(FarLod, 0) && rig.Lod(follower) == FarLod);
    CHECK(rig.Predicted(follower) == FarLod && rig.Users(OtherNearMaterial) == 1);
    rig.resources.Ensure(OtherNearMaterial).polyte = PolyteMaterialSupport::Opaque;
    REQUIRE(rig.Run(SettleFrames));
    CHECK(rig.StaysFor(2) && rig.DrawsLods(FarLod, 0) && rig.Lod(follower) == 0);
}

// Tick하지 않는 World에서도 바뀐다.
TEST(WorldIntegration_PolyteLodWithoutTicks) {
    PolyteRig rig;
    rig.ticks = false;
    REQUIRE(rig.ShowSkinned());
    REQUIRE(rig.MoveCamera(SkinnedDistances[FarLod]));
    CHECK(rig.StaysFor(2));
    CHECK(rig.DrawsLods(FarLod, 0));
    REQUIRE(rig.Answer(DrawsNothing));
    CHECK(rig.Settles(FarLod, FarLod));
    REQUIRE(rig.Answer(Draws));
    CHECK(rig.Settles(FarLod, 0));
}

// 알린 뒤 컴포넌트가 Tick하기 전에 답이 돌아오면 거두고 놓는다.
TEST(WorldIntegration_PolyteLodWithdrawsBeforeTheTick) {
    PolyteRig rig;
    REQUIRE(rig.ShowFar());
    rig.ticks = false;
    REQUIRE(rig.Answer(DrawsNothing));
    CHECK(rig.StaysFor(3));
    CHECK(rig.DrawsLods(FarLod, 0) && rig.Users(HeroAsset) == 2);
    REQUIRE(rig.Answer(Draws));
    REQUIRE(rig.StaysFor(1) && Accept(rig));
    CHECK(rig.Users(HeroAsset) == 1);
    rig.ticks = true;
    CHECK(rig.Settles(FarLod, 0));
}

// follower가 있어도 모두 거두고 놓는다.
TEST(WorldIntegration_PolyteLodWithdrawsWithFollowers) {
    PolyteRig rig;
    const ObjectHandle follower = rig.ShowFarWithFollower();
    REQUIRE(!follower.IsNull());
    rig.ticks = false;
    REQUIRE(rig.Answer(DrawsNothing));
    CHECK(rig.StaysFor(3));
    CHECK(rig.Users(HeroAsset) == 2 && rig.Users(VillainAsset) == 2);
    REQUIRE(rig.Answer(Draws));
    REQUIRE(rig.StaysFor(1) && Accept(rig));
    CHECK(rig.Users(HeroAsset) == 1 && rig.Users(VillainAsset) == 1);
    rig.ticks = true;
    CHECK(rig.Settles(FarLod, 0) && rig.Lod(follower) == 0);
}

// 묶음의 목록을 늘리지 못한 프레임에도, 알렸지만 아직 바꾸지 않은 LOD는 계속 쥔다.
TEST(WorldIntegration_PolyteLodKeepsToldLodWithoutMemory) {
    // 목록의 첫 용량보다 많다.
    constexpr int32 FollowerCount = 12;
    constexpr uint64 MostAttempts = 256;
    uint64 attempt = 1;
    for (bool failed = true; failed && attempt < MostAttempts; ++attempt) {
        PolyteRig rig;
        REQUIRE(rig.ShowFar());
        rig.ticks = false;
        REQUIRE(rig.Answer(DrawsNothing));
        REQUIRE(rig.StaysFor(3) && rig.Users(HeroAsset) == 2);
        for (int32 index = 0; index < FollowerCount; ++index) {
            REQUIRE(!rig.AttachFollower(false).IsNull());
        }

        failed = rig.FailingFrame(attempt);
        CHECK(rig.Users(HeroAsset) == 2);
        rig.ticks = true;
        REQUIRE(rig.Run(RecoveryFrames));
        CHECK(rig.Settles(FarLod, FarLod));
    }

    CHECK(attempt > 2 && attempt < MostAttempts);
}

// 막은 것을 적는 프레임의 어느 할당이 실패해도 다음 프레임들이 끝내고, 잡은 것을 남기지 않는다.
TEST(WorldIntegration_PolyteLodRecoversFromAllocationFailure) {
    // 렌더러에 준비를 맡기는 프레임과 메시를 바꾸는 프레임이다. 사이의 프레임은 끝난 것을
    // 컴포넌트에 알릴 뿐이라 할당하지 않는다.
    for (const int32 before : {0, 2}) {
        uint64 attempt = 1;
        for (bool failed = true; failed && attempt < MaxFailedAttempts; ++attempt) {
            PolyteRig rig;
            REQUIRE(rig.ShowFar());
            rig.resources.Ensure(NearMaterial).polyte = PolyteMaterialSupport::Unsupported;
            REQUIRE(rig.StaysFor(before));
            failed = rig.FailingFrame(attempt);
            CHECK(rig.Settles(FarLod, FarLod));
            CHECK(rig.Users(NearMaterial) == 1 && rig.Users(MaterialAsset) == 1);
        }

        CHECK(attempt > 2 && attempt < MaxFailedAttempts);
    }
}

// World마다 답의 자리가 따로다. 떠난 World의 자리를 다음 World가 써도 앞 장면의 답을 읽지 않는다.
TEST(WorldIntegration_PolyteReportPerWorld) {
    SceneRig rig;
    REQUIRE(rig.Begin() && rig.AttachSecondWorld());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame) && frame.packets.Size() == 2);
    render::RenderPolyteReport* const first = frame.packets[0].polyteReport;
    render::RenderPolyteReport* const second = frame.packets[1].polyteReport;
    REQUIRE(first != nullptr && second != nullptr && first != second);
    const uint32 secondScene = frame.packets[1].scene.index;
    second->Write(secondScene, DrawsNothing);
    rig.connection->Commit(true);
    CHECK(rig.connection->PolyteUseOf(*rig.scene) == Draws);
    CHECK(rig.connection->PolyteUseOf(*rig.secondScene) == DrawsNothing);

    REQUIRE(rig.secondScene->AttachConnection(nullptr));
    CHECK(rig.connection->PolyteUseOf(*rig.secondScene) == Draws);
    REQUIRE(rig.secondScene->AttachConnection(rig.connection.Get()));
    REQUIRE(rig.Frame(frame) && frame.packets.Size() == 2);
    CHECK(frame.packets[1].polyteReport == second && frame.packets[1].scene.index != secondScene);
    CHECK(rig.connection->PolyteUseOf(*rig.secondScene) == Draws);
    // 늦게 온 앞 장면의 답이다.
    second->Write(secondScene, DrawsNothing);
    CHECK(rig.connection->PolyteUseOf(*rig.secondScene) == Draws);
    rig.connection->Commit(true);
}

} // namespace rocks::test
