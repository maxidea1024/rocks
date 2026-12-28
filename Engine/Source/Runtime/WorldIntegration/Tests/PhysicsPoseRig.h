#pragma once

#include "PoseUpdateRig.h"
#include "RagdollTestSupport.h"

// 물리 body가 있는 메시에서 pose를 건너뛰는 시험이 함께 쓰는 준비
// 코드다(Docs/Design/AnimationBudget 2.4, 6.5절).
namespace rocks::test::pose_update_fixture {

// 움직이는 클립을 재생하고 body를 시뮬레이션하지 않는 메시 하나다. arm 이동은 ReferenceArm +
// 30 × 초다.
struct PhysicsPoseRig : ragdoll_test_support::Ragdoll {
    PhysicsPoseRig() noexcept {
        ready = ready && StartMesh();
    }

    // 메시를 고친 뒤 한 프레임을 진행한다.
    template <class Change>
    void FrameAfter(Change&& change) noexcept {
        Inspect(mesh, change);
        Frames(1);
    }

    ObjectHandle mesh;

private:
    bool StartMesh() noexcept {
        Allocator& allocator = fixture.allocator;
        mesh = Spawn([](SkeletalMeshComponent& c) noexcept { c.SetEnableGravity(false); });
        auto shared = SharedPtr<SkinnedMeshShared>::TryMake(allocator, allocator);
        auto borrowed = assets.Write();
        SkeletalMesh* const source =
            borrowed ? skinned_mesh_component_tests_file::Get(borrowed.Value()) : nullptr;
        if (mesh.IsNull() || !shared || source == nullptr ||
            !ReadSkinnedMeshShared(*source, assets.skeleton, nullptr, &assets.registry,
                                   *shared.Value())) {
            return false;
        }

        shared.Value()->skeleton = SkeletonAsset;
        shared.Value()->physicsAsset = MakePhysics();
        auto clip = mesh_fixture::MakeAnimatedClip(allocator, assets.skeleton, assets.Intern("m0"));
        SoftObjectRef<AnimationAsset> reference(allocator);
        return clip && reference.TryAssign(ClipAsset, {}) &&
               With(mesh, [&](SkeletalMeshComponent& c) noexcept {
                   const bool isApplied =
                       c.ApplyLoadedSkinnedMesh(
                            HeroAsset, SharedPtr<const SkinnedMeshShared>(Move(shared.Value())))
                           .IsOk();
                   c.SetAllBodiesSimulatePhysics(false);
                   return isApplied && c.PlayAnimation(reference, true).IsOk() &&
                          c.ApplyLoadedClip(ClipAsset, clip).IsOk();
               });
    }
};

} // namespace rocks::test::pose_update_fixture
