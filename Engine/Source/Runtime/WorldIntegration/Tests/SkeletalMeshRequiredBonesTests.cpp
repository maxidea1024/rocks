#include "SlotLayerRig.h"

#include <Core/Move.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>
#include <WorldIntegration/Physics/PhysicsAssetShared.h>

#include <Base/InitializerList.h>

// LOD가 뺀 본을 계속 계산하는 경우의 시험이다(Docs/Design/MeshAnimationAssets 6.8.6절). 메시의
// 마지막 LOD는 필요 본이 root뿐이라 arm이 멈춘다. arm이 움직이면 무언가가 그 본을 더한 것이다.
namespace rocks::test {
namespace skeletal_mesh_required_bones_tests_file {

using namespace composition_component_fixture;
using mesh_fixture::OtherAsset;

constexpr float ClipSpeed = 30.0f;
constexpr double StepSeconds = 0.125;
constexpr float Step = 0.125f;
constexpr uint32 LodCount = 2;
constexpr int32 FarLod = 1;
constexpr uint32 FarLodBit = 1u << FarLod;
constexpr AssetId PhysicsId{Guid{0x50485953ull, 1}};

float ClipArm(float seconds) noexcept {
    return ReferenceArm + ClipSpeed * seconds;
}

struct BonesRig : SlotRig {
    BonesRig() noexcept {
        ready = ready && Prepare();
    }

    // bones마다 body 하나가 있는 physics asset이다.
    SharedPtr<const PhysicsAssetShared> Bodies(std::initializer_list<StringView> bones) noexcept {
        auto made = SharedPtr<PhysicsAssetShared>::TryMake(fixture.allocator, fixture.allocator);
        bool filled = made.IsOk();
        int32 index = 0;
        for (const StringView bone : bones) {
            filled = filled && made.Value()->bodies.TryEmplaceBack(fixture.allocator).IsOk();
            if (filled) {
                made.Value()->bodies[made.Value()->bodies.Size() - 1].boneName = N(bone);
                filled = made.Value()->bodyIndices.Insert(N(bone), index).IsOk();
            }

            ++index;
        }

        return filled ? SharedPtr<const PhysicsAssetShared>(Move(made.Value()))
                      : SharedPtr<const PhysicsAssetShared>{};
    }

    // 1번 LOD의 필요 본이 root뿐인 메시다. clothMask 비트 LOD에 천이 있다.
    SharedPtr<const SkinnedMeshShared> Mesh(uint32 clothMask = 0,
                                            SharedPtr<const PhysicsAssetShared> physics = {},
                                            bool rootOnlyLastLod = true) noexcept {
        return assets.ReadWithLods(fixture.allocator, LodCount, 0, SkeletonAsset, rootOnlyLastLod,
                                   clothMask, Move(physics));
    }

    bool Use(AssetId asset, SharedPtr<const SkinnedMeshShared> mesh) noexcept {
        return mesh && SetMesh(asset) && With([&](SkeletalMeshComponent& c) noexcept {
                   return c.ApplyLoadedSkinnedMesh(asset, mesh).IsOk();
               });
    }

    // 1초 동안 arm을 30 움직이는 클립을 재생한다.
    bool PlayMoving() noexcept {
        auto clip = mesh_fixture::MakeAnimatedClip(fixture.allocator, assets.skeleton, N("m0"));
        SoftObjectRef<AnimationAsset> reference(fixture.allocator);
        return clip && reference.TryAssign(ClipAsset, {}) &&
               With([&](SkeletalMeshComponent& c) noexcept {
                   return c.PlayAnimation(reference, true).IsOk() &&
                          c.ApplyLoadedClip(ClipAsset, clip).IsOk();
               });
    }

    // Polyte가 있는 메시다.
    SharedPtr<const SkinnedMeshShared> PolyteMesh() noexcept {
        auto mesh = Mesh();
        if (mesh) {
            // 방금 만든 사본이라 아직 아무도 읽지 않는다.
            const_cast<SkinnedMeshShared&>(*mesh).hasPolyte = true;
        }

        return mesh;
    }

    // 렌더 장면이 고른 값이다. 고정 LOD와 달리 Polyte를 끄지 않는다.
    bool Select(int32 lod, bool drawsPolyte) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            c.SetDesiredLodFromRender(lod);
            c.SetDrawsPolyteFromRender(drawsPolyte);
            return true;
        });
    }

    bool HasLods(int32 predicted, int32 drawn) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            return c.PredictedLod() == predicted && c.RenderLod() == drawn;
        });
    }

    bool ForceLod(int32 lod) noexcept {
        return With(
            [&](SkeletalMeshComponent& c) noexcept { return c.SetForcedLodModel(lod + 1).IsOk(); });
    }

    // 소켓과 최소 LOD를 없앤다. 소켓은 자기 본을 늘 계산하게 한다.
    bool Prepare() noexcept {
        auto borrowed = assets.Write();
        SkeletalMesh* mesh = borrowed ? mesh_fixture::Get(borrowed.Value()) : nullptr;
        if (mesh == nullptr) {
            return false;
        }

        mesh->sockets.Clear();
        mesh->minLod.defaultValue = 0;
        return true;
    }

    // 뺀 본이 있는 LOD로 재생을 시작한다.
    bool Start(SharedPtr<const SkinnedMeshShared> mesh) noexcept {
        return ready && Use(HeroAsset, Move(mesh)) && ForceLod(FarLod) && PlayMoving();
    }

    ObjectHandle AddFollower(SharedPtr<const SkinnedMeshShared> mesh) noexcept {
        const ObjectHandle leader = component;
        const ObjectHandle follower = fixture.AddMesh();
        component = follower;
        const bool linked = !follower.IsNull() && Use(HeroAsset, Move(mesh)) &&
                            With([&](SkeletalMeshComponent& c) noexcept {
                                return c.SetLeaderPoseComponent(leader).IsOk();
                            });
        component = leader;
        return linked ? follower : ObjectHandle{};
    }

    template <typename Body>
    bool WithOther(ObjectHandle other, Body&& body) noexcept {
        const ObjectHandle kept = component;
        component = other;
        const bool passed = body();
        component = kept;
        return passed;
    }
};

// 뺀 본은 멈추고, 빼지 않은 LOD로 돌아오면 다시 계산한다.
TEST(SkeletalMeshRequiredBones_RemovedBoneStops) {
    BonesRig rig;
    REQUIRE(rig.Start(rig.Mesh()));
    CHECK(rig.IsReference());
    REQUIRE(rig.Tick(StepSeconds));
    CHECK(rig.IsReference());
    REQUIRE(rig.ForceLod(0) && rig.Tick(StepSeconds));
    CHECK(rig.IsPose(0.0f, ClipArm(2.0f * Step)));
}

TEST(SkeletalMeshRequiredBones_PhysicsBodies) {
    {
        BonesRig rig;
        REQUIRE(rig.Start(rig.Mesh(0, rig.Bodies({"missing", "arm"}))) && rig.Tick(StepSeconds));
        CHECK(rig.IsPose(0.0f, ClipArm(Step)));
    }

    // 뺀 본에 body가 없으면 그대로 멈춘다.
    BonesRig rig;
    REQUIRE(rig.Start(rig.Mesh(0, rig.Bodies({"root", "missing"}))) && rig.Tick(StepSeconds));
    CHECK(rig.IsReference());
}

// 재생하는 동안 physics asset을 바꾸면 다음 Tick부터 새 body의 본을 계산한다.
TEST(SkeletalMeshRequiredBones_PhysicsAssetChange) {
    BonesRig rig;
    REQUIRE(rig.Start(rig.Mesh(0, rig.Bodies({"root"}))) && rig.Tick(StepSeconds));
    CHECK(rig.IsReference());
    SoftObjectRef<PhysicsAsset> reference(rig.fixture.allocator);
    REQUIRE(reference.TryAssign(PhysicsId, {}) && rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetPhysicsAsset(reference).IsOk() &&
               c.ApplyLoadedPhysicsAsset(PhysicsId, rig.Bodies({"arm"})).IsOk();
    }));
    REQUIRE(rig.Tick(StepSeconds));
    CHECK(rig.IsPose(0.0f, ClipArm(2.0f * Step)));

    // 다시 메시의 physics asset을 쓰면 arm은 마지막 자리에 멈춘다.
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetPhysicsAsset(SoftObjectRef<PhysicsAsset>(rig.fixture.allocator)).IsOk();
    }));
    REQUIRE(rig.Tick(StepSeconds));
    CHECK(rig.IsPose(0.0f, ClipArm(2.0f * Step)));
}

// 천 충돌체가 읽는 본은 그 천을 쓰는 LOD에서만 더한다.
TEST(SkeletalMeshRequiredBones_ClothCollision) {
    for (const bool clothInFarLod : {true, false}) {
        BonesRig rig;
        REQUIRE(rig.ready);
        auto mesh = rig.Mesh(clothInFarLod ? FarLodBit : 1u);
        REQUIRE(mesh && mesh->cloth.Size() == 1);
        // 방금 만든 사본이라 아직 아무도 읽지 않는다. -1은 메시에 없는 본이다.
        Array<int32>& used = const_cast<SkinnedMeshShared&>(*mesh).cloth[0].collision.usedBones;
        REQUIRE(used.TryPushBack(-1) && used.TryPushBack(static_cast<int32>(Arm)));
        REQUIRE(rig.Start(Move(mesh)) && rig.Tick(StepSeconds));
        CHECK(rig.IsPose(0.0f, clothInFarLod ? ClipArm(Step) : ReferenceArm));
    }
}

// follower는 지금 LOD에 천이 있을 때만 자기 필요 본을 leader에게 더한다.
TEST(SkeletalMeshRequiredBones_ClothFollower) {
    for (const bool hasCloth : {true, false}) {
        BonesRig rig;
        REQUIRE(rig.Start(rig.Mesh()) && rig.Tick(StepSeconds));
        CHECK(rig.IsReference());
        const ObjectHandle follower =
            rig.AddFollower(rig.Mesh(hasCloth ? FarLodBit : 0u, {}, false));
        REQUIRE(!follower.IsNull() && rig.Tick(StepSeconds));
        CHECK(rig.IsPose(0.0f, hasCloth ? ClipArm(2.0f * Step) : ReferenceArm));
        if (!hasCloth) {
            continue;
        }

        // 떨어지면 arm이 그 자리에 멈춘다.
        REQUIRE(rig.WithOther(follower, [&]() noexcept {
            return rig.With([](SkeletalMeshComponent& c) noexcept {
                return c.SetLeaderPoseComponent({}).IsOk();
            });
        }));
        REQUIRE(rig.Tick(StepSeconds));
        CHECK(rig.IsPose(0.0f, ClipArm(2.0f * Step)));
    }
}

// follower의 천 충돌체 본도 leader의 본 번호로 더한다.
TEST(SkeletalMeshRequiredBones_FollowerClothCollision) {
    BonesRig rig;
    REQUIRE(rig.Start(rig.Mesh()));
    auto mesh = rig.Mesh(FarLodBit);
    REQUIRE(mesh && mesh->cloth.Size() == 1);
    Array<int32>& used = const_cast<SkinnedMeshShared&>(*mesh).cloth[0].collision.usedBones;
    REQUIRE(used.TryPushBack(static_cast<int32>(Arm)));
    REQUIRE(!rig.AddFollower(Move(mesh)).IsNull() && rig.Tick(StepSeconds));
    CHECK(rig.IsPose(0.0f, ClipArm(Step)));
}

// follower가 메시나 LOD를 바꾸거나 사라지면 leader가 필요 본을 다시 만든다. 스스로 LOD를 고르는
// follower도 같다.
TEST(SkeletalMeshRequiredBones_FollowerChanges) {
    for (const bool ignoresLeaderLod : {false, true}) {
        BonesRig rig;
        REQUIRE(rig.Start(rig.Mesh()));
        const ObjectHandle follower = rig.AddFollower(rig.Mesh());
        REQUIRE(!follower.IsNull() && rig.Tick(StepSeconds));
        CHECK(rig.IsReference());

        // 0번 LOD에만 천이 있는 메시다. follower가 1번 LOD인 동안은 더하지 않는다.
        REQUIRE(rig.WithOther(follower, [&]() noexcept {
            return rig.Use(OtherAsset, rig.Mesh(1u, {}, false)) &&
                   rig.With([&](SkeletalMeshComponent& c) noexcept {
                       c.SetIgnoreLeaderPoseComponentLod(ignoresLeaderLod);
                       return c.SetForcedLodModel(FarLod + 1).IsOk() && c.PredictedLod() == FarLod;
                   });
        }));
        REQUIRE(rig.Tick(StepSeconds));
        CHECK(rig.IsReference());

        REQUIRE(rig.WithOther(follower, [&]() noexcept {
            return rig.ForceLod(0) && rig.With([&](SkeletalMeshComponent& c) noexcept {
                // leader의 LOD를 따르는 follower는 leader의 Tick이 갱신한다.
                (void)c.UpdateLodStatus();
                return c.PredictedLod() == (ignoresLeaderLod ? 0 : FarLod);
            });
        }));
        REQUIRE(rig.Tick(StepSeconds));
        CHECK(rig.IsPose(0.0f, ClipArm(3.0f * Step)));

        // 파괴는 World Tick의 정리 단계에서 끝난다. 그다음 Tick부터 arm이 멈춘다.
        REQUIRE(rig.fixture.world->DestroyComponent(follower) &&
                rig.fixture.world->Tick(0.0).IsOk() && rig.Tick(StepSeconds));
        CHECK(rig.IsPose(0.0f, ClipArm(3.0f * Step)));
    }
}

// Polyte로 LOD 0을 그리면 평가하지 않는 본도 기준 local로 부모를 따른다. 움직이던 자세에 멈추지
// 않는다. 같은 LOD를 보통 메시로 그리면 멈춘다(Docs/Design/Polyte 8.1.1절).
TEST(SkeletalMeshRequiredBones_PolyteDrawsRemovedBone) {
    for (const bool drawsPolyte : {true, false}) {
        BonesRig rig;
        REQUIRE(rig.ready && rig.Use(HeroAsset, rig.PolyteMesh()) && rig.PlayMoving());
        REQUIRE(rig.Select(0, drawsPolyte) && rig.Tick(StepSeconds));
        CHECK(rig.IsPose(0.0f, ClipArm(Step)) && rig.HasLods(0, 0));

        REQUIRE(rig.Select(FarLod, drawsPolyte) && rig.Tick(StepSeconds));
        CHECK(rig.HasLods(FarLod, drawsPolyte ? 0 : FarLod));
        CHECK(rig.IsPose(0.0f, drawsPolyte ? ReferenceArm : ClipArm(Step)));

        // 그리는 LOD만 바뀌어도 다시 만든다. 가까워지면 다시 평가한다.
        REQUIRE(rig.Select(FarLod, true) && rig.Tick(StepSeconds));
        CHECK(rig.IsReference() && rig.HasLods(FarLod, 0));
        REQUIRE(rig.Select(0, drawsPolyte) && rig.Tick(StepSeconds));
        CHECK(rig.IsPose(0.0f, ClipArm(4.0f * Step)));
    }
}

// 보통 메시인 leader를 따르는 follower가 Polyte로 LOD 0을 그리면 leader가 그 본을 채운다.
TEST(SkeletalMeshRequiredBones_PolyteFollower) {
    BonesRig rig;
    REQUIRE(rig.ready && rig.Use(HeroAsset, rig.Mesh()) && rig.PlayMoving());
    const ObjectHandle follower = rig.AddFollower(rig.PolyteMesh());
    REQUIRE(!follower.IsNull() && rig.Select(0, false) && rig.Tick(StepSeconds));
    CHECK(rig.IsPose(0.0f, ClipArm(Step)));

    REQUIRE(rig.WithOther(follower, [&]() noexcept { return rig.Select(-1, true); }));
    REQUIRE(rig.Select(FarLod, false) && rig.Tick(StepSeconds));
    CHECK(rig.HasLods(FarLod, FarLod) && rig.IsReference());
    CHECK(rig.WithOther(follower, [&]() noexcept { return rig.HasLods(FarLod, 0); }));

    // follower가 보통 메시로 돌아가면 더하지 않는다.
    REQUIRE(rig.WithOther(follower, [&]() noexcept { return rig.Select(-1, false); }));
    REQUIRE(rig.Select(0, false) && rig.Tick(StepSeconds));
    REQUIRE(rig.Select(FarLod, false) && rig.Tick(StepSeconds));
    CHECK(rig.IsPose(0.0f, ClipArm(3.0f * Step)));
    CHECK(rig.WithOther(follower, [&]() noexcept { return rig.HasLods(FarLod, FarLod); }));
}

// follower가 leader의 LOD에서 뺀 본을 쓰면, LOD 번호와 Polyte에 상관없이 leader가 그 본을 채운다.
TEST(SkeletalMeshRequiredBones_FollowerKeepsMoreBones) {
    for (const bool hasOneLod : {true, false}) {
        BonesRig rig;
        REQUIRE(rig.ready && rig.Use(HeroAsset, rig.Mesh()) && rig.PlayMoving());
        // LOD가 하나뿐인 메시와, 마지막 LOD에서도 arm을 쓰는 메시다.
        const ObjectHandle follower = rig.AddFollower(
            hasOneLod ? rig.assets.ReadWithLods(rig.fixture.allocator, 1, 0, SkeletonAsset)
                      : rig.Mesh(0, {}, false));
        REQUIRE(!follower.IsNull() && rig.Select(0, false) && rig.Tick(StepSeconds));
        CHECK(rig.IsPose(0.0f, ClipArm(Step)));

        REQUIRE(rig.Select(FarLod, false) && rig.Tick(StepSeconds));
        CHECK(rig.HasLods(FarLod, FarLod) && rig.IsReference());
        const int32 lod = hasOneLod ? 0 : FarLod;
        CHECK(rig.WithOther(follower, [&]() noexcept { return rig.HasLods(lod, lod); }));
    }
}

// 숨긴 본은 body가 있어도 계산하지 않는다. 기본 옵션은 숨긴 본도 계산한다.
TEST(SkeletalMeshRequiredBones_HiddenBone) {
    for (const bool always : {true, false}) {
        BonesRig rig;
        REQUIRE(rig.Start(rig.Mesh(0, rig.Bodies({"arm"}))));
        REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
            c.SetVisibilityBasedPoseTick(
                always ? VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones
                       : VisibilityBasedPoseTick::AlwaysTickPose);
            return c.HideBone(Arm).IsOk();
        }));
        REQUIRE(rig.Tick(StepSeconds));
        CHECK(rig.IsPose(0.0f, always ? ClipArm(Step) : ReferenceArm));
    }
}

} // namespace skeletal_mesh_required_bones_tests_file
} // namespace rocks::test
