#include "MeshLodTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <RenderData/RenderMeshPrepare.h>
#include <TestSupport/Test.h>

#include <string.h>

// 스킨 메시가 행을 둔 채 LOD를 바꾸는 시험이다(Docs/Design/EngineRuntime 30.9.7절 ML5c). 렌더러
// 대신 시험이 준비 요청을 받아 두고 끝낸다. 이전 행렬의 값은 SkinnedMeshFormerPoseTests.cpp가
// 시험한다.
namespace rocks::test {

namespace render_scene_skinned_swap_tests_file {

using namespace rocks::test::mesh_lod_test_support;

constexpr int32 SwapFarLod = 2;
// 끝난 준비를 다시 요청하는 간격이다(Prepare 수).
constexpr int32 SwapRenewInterval = 30;

struct SkinnedSwapRig : SkinnedLodRig {
    // 아래 둘은 파생 컴포넌트가 쓴다.
    struct DiscardAccess : SkeletalMeshComponent {
        using SkeletalMeshComponent::DiscardPoseMotion;
        using SkeletalMeshComponent::MarkSkinningDirty;
    };

    struct Request {
        render::RenderInstanceId id;
        render::RenderMeshId mesh;
        usize sections = 0;
        bool hasNullMaterial = false;
        SharedPtr<render::RenderMeshPrepareSource> source;
    };

    // 스킨 메시 하나를 놓고 LOD 0을 그린다.
    bool Show() noexcept {
        Look(SkinnedDistances[0]);
        component = ready ? AddSkinned() : ObjectHandle{};
        if (component.IsNull() || !Build() || Changes(frame).adds.Size() != 1) {
            return false;
        }

        instance = Changes(frame).adds[0].id;
        connection->Commit(true);
        return Waits(3) && Lod(component) == 0;
    }

    // component의 자세를 따르는 메시를 놓는다.
    bool ShowFollower() noexcept {
        follower = AddSkinned(VillainAsset);
        const bool linked =
            !follower.IsNull() && Skinned(follower, [this](SkeletalMeshComponent& mesh) noexcept {
                return mesh.SetLeaderPoseComponent(component).IsOk();
            });
        return linked && Step() && Waits(3);
    }

    // packet을 만들고, 실은 요청을 받아 둔다. 보내기 전이다.
    bool Build() noexcept {
        if (!ViewFrame(frame)) {
            return false;
        }

        for (const render::RenderInstanceMeshPrepare& prepare : Changes(frame).meshPrepares) {
            Request request;
            request.id = prepare.id;
            request.mesh = prepare.mesh;
            request.sections = prepare.sectionMaterials.Size();
            for (const render::RenderMaterialId material : prepare.sectionMaterials) {
                request.hasNullMaterial = request.hasNullMaterial || material.IsNull();
            }

            request.source = prepare.source;
            if (!prepare.source || !requests.TryPushBack(Move(request))) {
                return false;
            }
        }

        return true;
    }

    bool Step() noexcept {
        const bool built = Build();
        connection->Commit(built);
        return built;
    }

    // 아무것도 바꾸지 않고 요청도 하지 않는 프레임이 count번 이어지는지다.
    bool Waits(int32 count) noexcept {
        for (int32 round = 0; round < count; ++round) {
            if (!Step() || !KeepsInstances(frame) || !Changes(frame).meshPrepares.IsEmpty()) {
                return false;
            }
        }

        return true;
    }

    // 카메라를 옮기고, 새 LOD의 준비를 맡기는 프레임까지 보낸다.
    bool Requests(double distance, usize count = 1) noexcept {
        Look(distance);
        const usize before = requests.Size();
        return Waits(1) && Step() && KeepsInstances(frame) && requests.Size() == before + count;
    }

    // 기다리는 요청을 모두 끝낸다.
    void FinishAll() noexcept {
        for (Request& request : requests) {
            if (request.source->IsWaiting()) {
                request.source->Finish();
            }
        }
    }

    // m0의 가중치를 바꾼다. 다음 Tick이 skinning을 다시 구한다.
    bool SetWeight(float weight) noexcept {
        const Name target = assets.Intern("m0");
        return Skinned(component, [target, weight](SkeletalMeshComponent& mesh) noexcept {
            return mesh.SetMorphTarget(target, weight, false).IsOk();
        });
    }

    // 다음 Tick이 skinning을 다시 구한다.
    bool Refresh() noexcept {
        return Skinned(component, [](SkeletalMeshComponent& mesh) noexcept {
            (mesh.*(&DiscardAccess::MarkSkinningDirty))();
            return true;
        });
    }

    // 자세의 이전 행렬이 그 컴포넌트가 가진 것인지다.
    bool HasFormerBones(ObjectHandle mesh, const render::RenderSkinPose& pose) noexcept {
        return Skinned(mesh, [&pose](SkeletalMeshComponent& value) noexcept {
            const Span<const SkinningMatrix> previous = value.SkinningHistory().Previous();
            return previous.Size() == 2 && pose.previousBones.Size() == 2 &&
                   memcmp(previous.Data(), pose.previousBones.Data(),
                          previous.Size() * sizeof(SkinningMatrix)) == 0;
        });
    }

    bool AssignSecond(AssetId material) noexcept {
        SoftObjectRef<MaterialBase> next(allocator);
        return next.TryAssign(material, {}).IsOk() &&
               Skinned(component, [&next](SkeletalMeshComponent& mesh) noexcept {
                   return mesh.SetMaterial(1, next).IsOk();
               });
    }

    Array<Request> requests{allocator};
    RenderSceneFrame frame;
    ObjectHandle follower{};
    render::RenderInstanceId instance;
};

} // namespace render_scene_skinned_swap_tests_file

using namespace render_scene_skinned_swap_tests_file;

// leader와 follower의 준비를 따로 맡기고, 둘 다 끝나야 LOD를 알린다. 그때까지 둘 다 앞 LOD로
// 움직인다.
TEST(WorldIntegration_SkinnedSwapWaitsForEveryMember) {
    for (const bool leaderFirst : {false, true}) {
        SkinnedSwapRig rig;
        REQUIRE(rig.Show() && rig.ShowFollower());
        REQUIRE(rig.Requests(SkinnedDistances[SwapFarLod], 2));
        CHECK(rig.requests[0].id != rig.requests[1].id &&
              rig.requests[0].mesh != rig.requests[1].mesh);
        const usize leader = rig.requests[0].id == rig.instance ? 0u : 1u;
        REQUIRE(rig.requests[leader].id == rig.instance);
        const usize first = leaderFirst ? leader : 1u - leader;
        rig.requests[first].source->Finish();
        CHECK(rig.Waits(3));
        CHECK(rig.Lod(rig.component) == 0 && rig.Lod(rig.follower) == 0);

        // 준비는 실패해도 끝난 것이다.
        rig.requests[1 - first].source->Fail(ErrorCode::OutOfMemory);
        CHECK(rig.Waits(1));
        CHECK(rig.Lod(rig.component) == 0 && rig.Lod(rig.follower) == 0);
        REQUIRE(rig.Step());
        CHECK(Changes(rig.frame).meshUpdates.Size() == 2 &&
              Changes(rig.frame).skinPoses.Size() == 2);
        CHECK(Changes(rig.frame).adds.IsEmpty() && Changes(rig.frame).removes.IsEmpty());
        CHECK(rig.Lod(rig.component) == SwapFarLod && rig.Lod(rig.follower) == SwapFarLod);
        CHECK(rig.Waits(2));
        CHECK(rig.Users(HeroAsset) == 1 && rig.Users(VillainAsset) == 1);
    }
}

// leader의 LOD를 따르지 않는 follower는 자기 준비만 기다린다. leader도 그 follower를 기다리지
// 않는다.
TEST(WorldIntegration_SkinnedSwapIgnoringFollowerGoesAlone) {
    SkinnedSwapRig rig;
    REQUIRE(rig.Show() && rig.ShowFollower());
    REQUIRE(rig.Skinned(rig.follower, [](SkeletalMeshComponent& mesh) noexcept {
        mesh.SetIgnoreLeaderPoseComponentLod(true);
        return true;
    }));
    REQUIRE(rig.Run(3));
    REQUIRE(rig.Requests(SkinnedDistances[SwapFarLod], 2));
    const usize leader = rig.requests[0].id == rig.instance ? 0u : 1u;
    REQUIRE(rig.requests[leader].id == rig.instance);
    const render::RenderInstanceId own = rig.requests[1 - leader].id;
    REQUIRE(own != rig.instance);
    rig.requests[1 - leader].source->Finish();
    CHECK(rig.Waits(1));
    REQUIRE(rig.Step());
    REQUIRE(Swaps(rig.frame));
    CHECK(Changes(rig.frame).meshUpdates[0].id == own);
    CHECK(rig.Lod(rig.component) == 0 && rig.Lod(rig.follower) == SwapFarLod);
    CHECK(rig.Waits(2));
    CHECK(rig.Users(HeroAsset) == 2 && rig.Users(VillainAsset) == 1);
    CHECK(rig.requests[leader].source->IsWaiting());

    rig.requests[leader].source->Finish();
    CHECK(rig.Waits(1));
    REQUIRE(rig.Step());
    REQUIRE(Swaps(rig.frame));
    CHECK(Changes(rig.frame).meshUpdates[0].id == rig.instance);
    CHECK(rig.Lod(rig.component) == SwapFarLod && rig.Lod(rig.follower) == SwapFarLod);
    CHECK(rig.Waits(2));
    CHECK(rig.Users(HeroAsset) == 1 && rig.Users(VillainAsset) == 1);
}

// 멈춘 World는 LOD를 바꾸지 못한다. 준비한 것을 렌더러가 놓지 않게 다시 요청하고, 그 답은
// 기다리지 않는다.
TEST(WorldIntegration_SkinnedSwapHoldsPrepareWhilePaused) {
    SkinnedSwapRig rig;
    REQUIRE(rig.Show());
    rig.ticks = false;
    REQUIRE(rig.Requests(SkinnedDistances[SwapFarLod]));
    const render::RenderMeshId mesh = rig.requests[0].mesh;
    rig.requests[0].source->Finish();
    for (usize renewal = 1; renewal <= 2; ++renewal) {
        // 끝난 것을 본 프레임부터 센다.
        REQUIRE(rig.Waits(SwapRenewInterval - 1));
        REQUIRE(rig.Step() && rig.requests.Size() == renewal + 1);
        CHECK(KeepsInstances(rig.frame));
        CHECK(rig.requests[renewal].id == rig.instance && rig.requests[renewal].mesh == mesh);
        CHECK(rig.Lod(rig.component) == 0);
    }

    rig.ticks = true;
    REQUIRE(rig.Step());
    CHECK(Swaps(rig.frame) && rig.Lod(rig.component) == SwapFarLod);
    CHECK(rig.Waits(2));
    // 마지막 요청은 답이 없었다. 쓴 뒤에는 거둔다.
    CHECK(!rig.requests[2].source->IsWaiting());
    CHECK(rig.Users(HeroAsset) == 1);
}

// 컴포넌트가 LOD를 바꾸었어도 그 LOD의 자세를 구하기 전에는 앞 LOD를 그린다.
TEST(WorldIntegration_SkinnedSwapWaitsForNewPose) {
    SkinnedSwapRig rig;
    REQUIRE(rig.Show());
    rig.ticks = false;
    REQUIRE(rig.Skinned(rig.component, [](SkeletalMeshComponent& mesh) noexcept {
        return mesh.SetForcedLodModel(SwapFarLod + 1).IsOk() && mesh.UpdateLodStatus();
    }));
    CHECK(rig.Waits(3));
    CHECK(Changes(rig.frame).skinPoses.IsEmpty());
    CHECK(rig.Lod(rig.component) == SwapFarLod && rig.scene->FindInstanceLod(rig.instance) == 0);

    rig.ticks = true;
    REQUIRE(rig.Step());
    REQUIRE(Swaps(rig.frame) && Changes(rig.frame).skinPoses.Size() == 1);
    CHECK(Changes(rig.frame).meshUpdates[0].id == rig.instance &&
          Changes(rig.frame).skinPoses[0].id == rig.instance);
    CHECK(Changes(rig.frame).skinPoses[0].morphWeights.Size() == SwapFarLod + 1);
    CHECK(rig.scene->FindInstanceLod(rig.instance) == SwapFarLod);
}

// 기다리지 않게 되면 까닭과 상관없이 요청을 거두고, 필요하면 지금 행과 머티리얼로 다시 요청한다.
TEST(WorldIntegration_SkinnedSwapCancelsPrepare) {
    enum class Reason : uint8 {
        Destroyed,
        Returned,
        OtherLod,
        Rebuilt,
        Material,
        Recovered,
        NoViews,
        Detached
    };
    for (const Reason reason :
         {Reason::Destroyed, Reason::Returned, Reason::OtherLod, Reason::Rebuilt, Reason::Material,
          Reason::Recovered, Reason::NoViews, Reason::Detached}) {
        SkinnedSwapRig rig;
        // LOD 2만 slot 1을 쓴다.
        const uint32 slots[] = {0, 1};
        rig.resources.lodSectionSlots[SwapFarLod] = Span<const uint32>(slots, 2);
        rig.resources.Ensure(LightFunctionAsset).state =
            reason == Reason::Recovered ? MaterialRenderState::Failed : MaterialRenderState::Ready;
        rig.resources.Ensure(BrokenLightFunctionAsset).state = MaterialRenderState::Ready;
        REQUIRE(rig.Show() && rig.AssignSecond(LightFunctionAsset) && rig.Run(3));
        REQUIRE(rig.Requests(SkinnedDistances[SwapFarLod]) && rig.requests[0].sections == 2);
        CHECK(rig.requests[0].hasNullMaterial == (reason == Reason::Recovered));
        const render::RenderInstanceId row = rig.requests[0].id;
        int32 finalLod = SwapFarLod;
        bool asksAgain = true;
        switch (reason) {
        case Reason::Destroyed:
            REQUIRE(rig.world->DestroyComponent(rig.component));
            asksAgain = false;
            break;
        case Reason::Returned:
            rig.Look(SkinnedDistances[0]);
            finalLod = 0;
            asksAgain = false;
            break;
        case Reason::OtherLod:
            rig.Look(SkinnedDistances[1]);
            finalLod = 1;
            break;
        case Reason::Rebuilt:
            REQUIRE(rig.Skinned(rig.component, [](SkeletalMeshComponent& mesh) noexcept {
                return mesh.MarkSystemStateDirty(SystemStateKind::Render).IsOk();
            }));
            break;
        case Reason::Material:
            REQUIRE(rig.AssignSecond(BrokenLightFunctionAsset));
            break;
        case Reason::Recovered:
            rig.resources.Ensure(LightFunctionAsset).state = MaterialRenderState::Ready;
            rig.resources.listedMaterials[0] = LightFunctionAsset;
            break;
        case Reason::NoViews:
            // LOD를 고르지 않으므로 앞 LOD로 남는다.
            rig.viewCount = 0;
            finalLod = 0;
            asksAgain = false;
            break;
        case Reason::Detached:
            REQUIRE(rig.scene->AttachConnection(nullptr));
            CHECK(!rig.requests[0].source->IsWaiting());
            continue;
        }

        REQUIRE(rig.Step() && rig.Step());
        CHECK(!rig.requests[0].source->IsWaiting());
        REQUIRE(rig.requests.Size() == (asksAgain ? 2u : 1u));
        if (asksAgain) {
            const SkinnedSwapRig::Request& again = rig.requests[1];
            const bool isNewRow = reason == Reason::Rebuilt || reason == Reason::Material;
            CHECK(again.source->IsWaiting() && !again.hasNullMaterial);
            CHECK((again.id == row) == !isNewRow);
        }

        rig.FinishAll();
        REQUIRE(rig.Run(4));
        CHECK(reason == Reason::Destroyed || rig.Lod(rig.component) == finalLod);
        CHECK(rig.Users(HeroAsset) == (reason == Reason::Destroyed ? 0 : 1));
        CHECK(rig.Users(BrokenLightFunctionAsset) == (reason == Reason::Material ? 1 : 0));
        CHECK(rig.scene->PendingPrimitives() == 0);
    }
}

// 거부된 packet에 실은 요청은 거두고 다음 packet에 새로 싣는다.
TEST(WorldIntegration_SkinnedSwapRequestsAgainAfterReject) {
    SkinnedSwapRig rig;
    REQUIRE(rig.Show());
    rig.Look(SkinnedDistances[SwapFarLod]);
    REQUIRE(rig.Waits(1) && rig.Build() && rig.requests.Size() == 1);
    rig.connection->Commit(false);
    CHECK(!rig.requests[0].source->IsWaiting());
    REQUIRE(rig.Step() && rig.requests.Size() == 2);
    CHECK(rig.requests[1].source->IsWaiting() && rig.requests[1].id == rig.instance);
    CHECK(rig.Waits(2) && rig.Lod(rig.component) == 0);
    rig.FinishAll();
    CHECK(rig.Waits(1));
    REQUIRE(rig.Step());
    CHECK(Swaps(rig.frame));
}

// 움직이는 자세가 이어지면 교체하는 packet에 지난 프레임의 행렬과 가중치를 새 LOD의 차례로
// 싣는다. 가중치는 이름으로 옮긴다. 이어지지 않으면 비워 둔다.
TEST(WorldIntegration_SkinnedSwapSendsFormerPose) {
    enum class Motion : uint8 {
        Continuous,
        Reordered,
        // 자세가 멈춰 있어 앞 프레임에 보내지 않았다.
        Skipped,
        // 자세나 물체가 순간 이동했다.
        Discarded,
        Teleported,
        // 앞 packet이 받아들여지지 않았다.
        Rejected
    };
    for (const Motion motion : {Motion::Continuous, Motion::Reordered, Motion::Skipped,
                                Motion::Discarded, Motion::Teleported, Motion::Rejected}) {
        SkinnedSwapRig rig;
        usize m0 = 0;
        if (motion == Motion::Reordered) {
            // 방금 만든 사본이라 아직 아무도 읽지 않는다.
            auto& targets =
                const_cast<SkinnedMeshShared&>(*rig.lods).lods[usize(SwapFarLod)].morphTargets;
            REQUIRE(targets.Size() == 3);
            targets[0].name = rig.assets.Intern("m2");
            targets[2].name = rig.assets.Intern("m0");
            m0 = 2;
        }

        REQUIRE(rig.Show());
        const bool moves = motion != Motion::Skipped;
        REQUIRE(rig.Requests(SkinnedDistances[SwapFarLod]));
        rig.FinishAll();
        REQUIRE(!moves || rig.SetWeight(0.25f));
        REQUIRE(rig.Waits(1));
        REQUIRE(Changes(rig.frame).skinPoses.Size() == (moves ? 1u : 0u));
        REQUIRE(!moves || rig.SetWeight(0.5f));
        if (motion == Motion::Discarded) {
            REQUIRE(rig.Skinned(rig.component, [](SkeletalMeshComponent& mesh) noexcept {
                (mesh.*(&SkinnedSwapRig::DiscardAccess::MarkSkinningDirty))();
                (mesh.*(&SkinnedSwapRig::DiscardAccess::DiscardPoseMotion))();
                return true;
            }));
        } else if (motion == Motion::Teleported) {
            REQUIRE(rig.Skinned(rig.component, [](SkeletalMeshComponent& mesh) noexcept {
                mesh.ResetSceneVelocity();
                return true;
            }));
        }

        REQUIRE(rig.Build());
        if (motion == Motion::Rejected) {
            rig.connection->Commit(false);
            REQUIRE(rig.SetWeight(0.75f) && rig.Build());
        }

        REQUIRE(Swaps(rig.frame) && Changes(rig.frame).skinPoses.Size() == 1);
        const render::RenderSkinPose& pose = Changes(rig.frame).skinPoses[0];
        CHECK(pose.id == rig.instance && pose.bones.Size() == 2);
        REQUIRE(pose.morphWeights.Size() == 3);
        const float now = motion == Motion::Rejected ? 0.75f : 0.5f;
        CHECK(pose.morphWeights[m0] == (moves ? now : 0.0f) && pose.morphWeights[1] == 0.0f);
        const bool continues = motion == Motion::Continuous || motion == Motion::Reordered;
        if (continues) {
            REQUIRE(pose.previousBones.Size() == 2 && pose.previousMorphWeights.Size() == 3);
            CHECK(pose.previousMorphWeights[m0] == 0.25f);
            CHECK(pose.previousMorphWeights[1] == 0.0f &&
                  pose.previousMorphWeights[2 - m0] == 0.0f);
            CHECK(rig.HasFormerBones(rig.component, pose));
        } else {
            CHECK(pose.previousBones.IsEmpty() && pose.previousMorphWeights.IsEmpty());
        }

        rig.connection->Commit(true);
        // 다음 자세부터는 렌더러가 앞 자세를 안다.
        REQUIRE(rig.SetWeight(0.125f) && rig.Step());
        REQUIRE(KeepsInstances(rig.frame) && Changes(rig.frame).skinPoses.Size() == 1);
        CHECK(Changes(rig.frame).skinPoses[0].id == rig.instance &&
              Changes(rig.frame).skinPoses[0].previousBones.IsEmpty() &&
              Changes(rig.frame).skinPoses[0].previousMorphWeights.IsEmpty());
    }
}

// follower도 자기가 지난 프레임에 그린 행렬과 가중치를 싣는다.
TEST(WorldIntegration_SkinnedSwapSendsFollowerFormerPose) {
    constexpr uint32 MovingBone = 1;
    SkinnedSwapRig rig;
    REQUIRE(rig.Show() && rig.ShowFollower());
    REQUIRE(rig.Requests(SkinnedDistances[SwapFarLod], 2));
    rig.FinishAll();
    // 본을 숨겼다가 풀어 지난 행렬과 지금 행렬을 다르게 한다.
    REQUIRE(rig.SetWeight(0.25f) &&
            rig.Skinned(rig.component, [](SkeletalMeshComponent& mesh) noexcept {
                return mesh.HideBone(MovingBone).IsOk();
            }));
    REQUIRE(rig.Waits(1) && Changes(rig.frame).skinPoses.Size() == 2);
    REQUIRE(rig.SetWeight(0.5f) &&
            rig.Skinned(rig.component, [](SkeletalMeshComponent& mesh) noexcept {
                return mesh.UnHideBone(MovingBone).IsOk();
            }));
    REQUIRE(rig.Step());
    REQUIRE(Changes(rig.frame).meshUpdates.Size() == 2 && Changes(rig.frame).skinPoses.Size() == 2);
    CHECK(Changes(rig.frame).skinPoses[0].id != Changes(rig.frame).skinPoses[1].id);
    for (const render::RenderSkinPose& pose : Changes(rig.frame).skinPoses) {
        const ObjectHandle mesh = pose.id == rig.instance ? rig.component : rig.follower;
        REQUIRE(pose.bones.Size() == 2 && rig.HasFormerBones(mesh, pose));
        CHECK(memcmp(&pose.bones[MovingBone], &pose.previousBones[MovingBone],
                     sizeof(render::RenderSkinBone)) != 0);
        REQUIRE(pose.morphWeights.Size() == 3 && pose.previousMorphWeights.Size() == 3);
        CHECK(pose.morphWeights[0] == 0.5f && pose.previousMorphWeights[0] == 0.25f);
    }
}

// morph target이 없는 LOD와 있는 LOD 사이에서도 뼈의 움직임은 잇는다.
TEST(WorldIntegration_SkinnedSwapCrossesMorphlessLod) {
    SkinnedSwapRig rig;
    REQUIRE(rig.ready);
    rig.resources.morphlessLod = 0;
    // 방금 만든 사본이라 아직 아무도 읽지 않는다.
    SkinnedMeshLodInfo& morphless = const_cast<SkinnedMeshShared&>(*rig.lods).lods[0];
    morphless.morphTargets.Clear();
    morphless.morphDriven.Clear();
    REQUIRE(rig.Show() && rig.SetWeight(0.5f));
    for (const int32 lod : {SwapFarLod, 0}) {
        REQUIRE(rig.Requests(SkinnedDistances[lod]));
        rig.FinishAll();
        REQUIRE(rig.Refresh() && rig.Waits(1) && Changes(rig.frame).skinPoses.Size() == 1);
        REQUIRE(rig.Step() && Swaps(rig.frame) && Changes(rig.frame).skinPoses.Size() == 1);
        CHECK(rig.Lod(rig.component) == lod);
        const render::RenderSkinPose& pose = Changes(rig.frame).skinPoses[0];
        CHECK(rig.HasFormerBones(rig.component, pose));
        const usize targets = lod == 0 ? 0 : 3;
        REQUIRE(pose.morphWeights.Size() == targets && pose.previousMorphWeights.Size() == targets);
        CHECK(targets == 0 ||
              (pose.morphWeights[0] == 0.5f && pose.previousMorphWeights[0] == 0.5f));
        REQUIRE(rig.Waits(3));
    }
}

// 앞 LOD에 없던 morph target은 지금 가중치를 이전으로 갖는다.
TEST(WorldIntegration_SkinnedSwapGivesNewMorphItsWeight) {
    SkinnedSwapRig rig;
    REQUIRE(rig.Show());
    const auto setBoth = [&rig](float first, float third) noexcept {
        const Name m2 = rig.assets.Intern("m2");
        return rig.SetWeight(first) &&
               rig.Skinned(rig.component, [m2, third](SkeletalMeshComponent& mesh) noexcept {
                   return mesh.SetMorphTarget(m2, third, false).IsOk();
               });
    };
    REQUIRE(rig.Requests(SkinnedDistances[SwapFarLod]));
    rig.FinishAll();
    REQUIRE(setBoth(0.25f, 0.375f) && rig.Waits(1));
    REQUIRE(setBoth(0.5f, 0.625f) && rig.Step() && Swaps(rig.frame));
    REQUIRE(Changes(rig.frame).skinPoses.Size() == 1);
    const render::RenderSkinPose& pose = Changes(rig.frame).skinPoses[0];
    REQUIRE(pose.morphWeights.Size() == 3 && pose.previousMorphWeights.Size() == 3);
    CHECK(pose.morphWeights[0] == 0.5f && pose.morphWeights[2] == 0.625f);
    CHECK(pose.previousMorphWeights[0] == 0.25f && pose.previousMorphWeights[2] == 0.625f);
}

// 경로 추적은 정적 메시의 교체를 모은다. 스킨 메시는 그 때문에 기다리지 않는다.
TEST(WorldIntegration_SkinnedSwapDoesNotGather) {
    SkinnedSwapRig rig;
    rig.renderMode = render::RenderMode::PathTracing;
    REQUIRE(rig.Show());
    const ObjectHandle skinned = rig.component;
    REQUIRE(rig.AddStatic());
    const ObjectHandle placed = rig.component;
    rig.component = skinned;
    REQUIRE(!placed.IsNull() && rig.Run(3));
    REQUIRE(rig.Requests(SkinnedDistances[SwapFarLod], 2));
    const usize own = rig.requests[0].id == rig.instance ? 0u : 1u;
    REQUIRE(rig.requests[own].id == rig.instance);
    rig.requests[own].source->Finish();
    CHECK(rig.Waits(1));
    REQUIRE(rig.Step());
    REQUIRE(Swaps(rig.frame));
    CHECK(Changes(rig.frame).meshUpdates[0].id == rig.instance);
    CHECK(rig.requests[1 - own].source->IsWaiting());
    rig.FinishAll();
    REQUIRE(rig.Step());
    REQUIRE(Swaps(rig.frame));
    CHECK(Changes(rig.frame).meshUpdates[0].id == rig.requests[1 - own].id);
}

} // namespace rocks::test
