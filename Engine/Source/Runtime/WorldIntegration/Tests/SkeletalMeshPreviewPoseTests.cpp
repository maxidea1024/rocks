#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "RagdollTestSupport.h"
#include "SlotLayerRig.h"

#include <Animation/Composition/CompositionBlendMode.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <WorldIntegration/Components/PreviewBoneOffset.h>

#include <Base/InitializerList.h>

// 편집 미리 보기의 본 옮기기 시험이다(Docs/Design/EngineRuntime 38.16절). 시험 메시의 본은 root와
// arm(기준 이동 x = 10)이다.
namespace rocks::test {
namespace skeletal_mesh_preview_pose_tests_file {

using namespace composition_component_fixture;
namespace mesh_fixture = skinned_mesh_component_tests_file;

using mesh_fixture::HeroAsset;

constexpr double ArmShift = 5.0;
constexpr double RootShift = 2.0;
// 단일 클립을 0.5초에 멈췄을 때의 arm 이동이다.
constexpr float HeldArm = 25.0f;

Transform Shift(double x) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, 0.0, 0.0), Vec3d::One());
}

// z축으로 90도 돌린다: x축이 y축이 된다.
Transform QuarterTurn() noexcept {
    return Transform(Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), math::DegreesToRadians(90.0)),
                     Vec3d::Zero(), Vec3d::One());
}

struct PreviewRig : SlotRig {
    ErrorCode SetError(StringView bone, const Transform& offset) noexcept {
        ErrorCode error = ErrorCode::None;
        const Name name = bone.IsEmpty() ? Name{} : N(bone);
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.SetPreviewBoneOffset(name, offset));
            return true;
        });
        return error;
    }

    bool Set(StringView bone, const Transform& offset) noexcept {
        return SetError(bone, offset) == ErrorCode::None;
    }

    bool Remove(StringView bone) noexcept {
        const Name name = N(bone);
        return With(
            [&](SkeletalMeshComponent& c) noexcept { return c.RemovePreviewBoneOffset(name); });
    }

    bool Clear() noexcept {
        return With([](SkeletalMeshComponent& c) noexcept {
            c.ClearPreviewBoneOffsets();
            return c.PreviewBoneOffsets().IsEmpty();
        });
    }

    usize Count() noexcept {
        usize count = 0;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            count = c.PreviewBoneOffsets().Size();
            return true;
        });
        return count;
    }

    // component 공간의 본 위치다.
    bool IsAt(uint32 bone, const Vec3& expected) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            const Vec3 at = c.ComponentSpaceTransforms()[bone].translation;
            return Near(at.x, expected.x, PoseTolerance) && Near(at.y, expected.y, PoseTolerance) &&
                   Near(at.z, expected.z, PoseTolerance);
        });
    }
};

// 클립이 없으면 참조 pose 위에 더하고, 빼면 참조 pose로 바로 돌아간다.
TEST(SkeletalMeshPreviewPose_OverTheReferencePose) {
    PreviewRig rig;
    REQUIRE(rig.ready && rig.Set("arm", Shift(ArmShift)));
    CHECK(rig.IsPose(0.0f, ReferenceArm + 5.0f));
    REQUIRE(rig.Set("root", Shift(RootShift)));
    // 자식은 함께 움직인다.
    CHECK(rig.IsPose(2.0f, ReferenceArm + 5.0f) && rig.Count() == 2);
    // 다시 넣으면 더하지 않고 바꾼다.
    REQUIRE(rig.Set("arm", Shift(1.0)) && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(2.0f, ReferenceArm + 1.0f) && rig.Count() == 2);

    CHECK(rig.Remove("root") && !rig.Remove("root"));
    CHECK(rig.IsPose(0.0f, ReferenceArm + 1.0f) && rig.Count() == 1);
    CHECK(rig.Remove("arm") && rig.IsReference());
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsReference());

    REQUIRE(rig.Set("root", Shift(RootShift)) && rig.Clear());
    CHECK(rig.IsReference() && rig.Clear());
}

// 값은 재생 중인 본의 좌표계에서 먼저 적용한다. 부모 기준 값을 통째로 바꾸지 않는다.
TEST(SkeletalMeshPreviewPose_IsInTheFrameOfTheAnimatedBone) {
    PreviewRig rig;
    REQUIRE(rig.ready && rig.HoldClip(0.5f) && rig.Tick(HalfBlend));
    REQUIRE(rig.IsPose(0.0f, HeldArm));

    // root를 돌리면 arm이 따라 돈다. arm의 이동은 돌아간 축을 따른다.
    REQUIRE(rig.Set("root", QuarterTurn()) && rig.Set("arm", Shift(ArmShift)));
    CHECK(rig.IsAt(Root, Vec3(0.0f, 0.0f, 0.0f)));
    CHECK(rig.IsAt(Arm, Vec3(0.0f, HeldArm + 5.0f, 0.0f)));

    // 회전은 본의 자리를 옮기지 않는다. 거꾸로 곱하면 arm이 (0, 25, 0)으로 간다.
    REQUIRE(rig.Clear() && rig.Set("arm", QuarterTurn()));
    CHECK(rig.IsAt(Arm, Vec3(HeldArm, 0.0f, 0.0f)));
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        const Vec3 axis =
            c.ComponentSpaceTransforms()[Arm].TransformDirection(Vec3(1.0f, 0.0f, 0.0f));
        return Near(axis.y, 1.0f, PoseTolerance) && Near(axis.x, 0.0f, PoseTolerance);
    }));

    // scale은 자식에게도 간다.
    const Transform twice(Quatd::Identity(), Vec3d::Zero(), Vec3d(2.0, 2.0, 2.0));
    REQUIRE(rig.Clear() && rig.Set("root", twice));
    CHECK(rig.IsPose(0.0f, HeldArm * 2.0f));
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        return Near(c.ComponentSpaceTransforms()[Arm].scale.x, 2.0f, PoseTolerance);
    }));
}

// 재생이 진행하면 애니메이션 위에서 함께 움직인다. 단일 노드를 끝내도 남는다.
TEST(SkeletalMeshPreviewPose_FollowsTheClip) {
    constexpr float Later = 32.5f; // 10 + 30 × 0.75초
    PreviewRig rig;
    REQUIRE(rig.ready && rig.HoldClip(0.5f) && rig.Set("arm", Shift(ArmShift)));
    CHECK(rig.IsPose(0.0f, HeldArm + 5.0f));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.Play(false);
        return true;
    }) && rig.Tick(0.25));
    CHECK(rig.IsPose(0.0f, Later + 5.0f));
    // 여러 번 평가해도 쌓이지 않는다.
    REQUIRE(rig.Tick(0.0) && rig.Tick(0.0));
    CHECK(rig.IsPose(0.0f, Later + 5.0f));

    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetAnimationMode(AnimationMode::AnimationGraph);
        return true;
    }));
    CHECK(rig.IsPose(0.0f, ReferenceArm + 5.0f) && rig.Count() == 1);
}

// 목록을 통째로 바꾼다. 실패하면 그대로다.
TEST(SkeletalMeshPreviewPose_ReplacesTheList) {
    PreviewRig rig;
    REQUIRE(rig.ready && rig.Set("arm", Shift(ArmShift)));
    const Name root = rig.N("root");
    const Name arm = rig.N("arm");
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        const PreviewBoneOffset both[] = {{root, Shift(RootShift)}, {arm, Shift(1.0)}};
        return c.SetPreviewBoneOffsets(both).IsOk() && c.PreviewBoneOffsets().Size() == 2 &&
               c.PreviewBoneOffsets()[0].bone == root && c.PreviewBoneOffsets()[1].bone == arm;
    }));
    CHECK(rig.IsPose(2.0f, ReferenceArm + 1.0f));
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        const auto found = c.FindPreviewBoneOffset(root);
        return found && found->translation.x == RootShift && !c.FindPreviewBoneOffset(Name{});
    }));

    // 지금 목록을 그대로 주어도 된다.
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        return c.SetPreviewBoneOffsets(c.PreviewBoneOffsets()).IsOk();
    }));
    CHECK(rig.IsPose(2.0f, ReferenceArm + 1.0f) && rig.Count() == 2);

    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        const PreviewBoneOffset repeated[] = {{arm, Shift(3.0)}, {arm, Shift(4.0)}};
        const PreviewBoneOffset unnamed[] = {{arm, Shift(3.0)}, {Name{}, Shift(4.0)}};
        return c.SetPreviewBoneOffsets(repeated).Error() == ErrorCode::InvalidArgument &&
               c.SetPreviewBoneOffsets(unnamed).Error() == ErrorCode::InvalidArgument;
    }));
    CHECK(rig.IsPose(2.0f, ReferenceArm + 1.0f) && rig.Count() == 2);
    CHECK(rig.With(
        [](SkeletalMeshComponent& c) noexcept { return c.SetPreviewBoneOffsets({}).IsOk(); }));
    CHECK(rig.IsReference() && rig.Count() == 0);
}

// 쓸 수 없는 값은 거부하고 그대로 둔다.
TEST(SkeletalMeshPreviewPose_RefusesUnusableValues) {
    PreviewRig rig;
    REQUIRE(rig.ready && rig.Set("arm", Shift(ArmShift)));
    Transform invalid = Shift(platform::PlatformMath::QuietNaN<double>());
    CHECK(rig.SetError("arm", invalid) == ErrorCode::InvalidArgument);
    // float 범위를 넘는 이동이다.
    CHECK(rig.SetError("arm", Shift(1.0e300)) == ErrorCode::InvalidArgument);
    invalid = Shift(1.0);
    invalid.rotation = Quatd(0.0, 0.0, 0.0, 2.0);
    CHECK(rig.SetError("arm", invalid) == ErrorCode::InvalidArgument);
    CHECK(rig.SetError("", Shift(1.0)) == ErrorCode::InvalidArgument);
    CHECK(rig.IsPose(0.0f, ReferenceArm + 5.0f) && rig.Count() == 1);
}

// 본 이름으로 기억한다. 메시에 없는 본은 건너뛰고, 메시를 다시 읽으면 다시 찾는다.
TEST(SkeletalMeshPreviewPose_SurvivesAMeshReload) {
    PreviewRig rig;
    REQUIRE(rig.ready && rig.Set("tail", Shift(ArmShift)));
    CHECK(rig.IsReference() && rig.Count() == 1);
    REQUIRE(rig.Set("arm", Shift(ArmShift)) && rig.ApplyMesh(HeroAsset));
    CHECK(rig.IsPose(0.0f, ReferenceArm + 5.0f) && rig.Count() == 2);
    // 메시를 놓은 동안에도 값을 넣고 뺄 수 있다.
    REQUIRE(rig.SetMesh({}));
    CHECK(rig.Set("root", Shift(RootShift)) && rig.Remove("tail"));
    REQUIRE(rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset));
    CHECK(rig.IsPose(2.0f, ReferenceArm + 5.0f));
    // 멈춘 동안 다시 읽으면 기준 pose로 두고, 풀린 뒤에 따른다.
    const auto setFrozen = [&](bool value) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            c.SetNoSkeletonUpdate(value);
            return true;
        });
    };
    REQUIRE(setFrozen(true) && rig.ApplyMesh(HeroAsset));
    CHECK(rig.IsReference());
    REQUIRE(setFrozen(false) && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(2.0f, ReferenceArm + 5.0f));
}

// 지금 LOD에서 계산하지 않는 본에도 뺀 값이 남지 않는다.
TEST(SkeletalMeshPreviewPose_ReachesBonesTheLodSkips) {
    // SetForcedLodModel의 값이다(1부터). 둘째 LOD는 root만 계산한다.
    constexpr int32 AllBones = 1;
    constexpr int32 RootOnly = 2;
    constexpr uint32 Lods = 2;
    PreviewRig rig;
    REQUIRE(rig.ready);
    {
        // 소켓이 있는 본은 LOD가 빼도 계산한다. 첫 LOD부터 쓴다.
        auto borrowed = rig.assets.Write();
        SkeletalMesh* const source = borrowed ? mesh_fixture::Get(borrowed.Value()) : nullptr;
        REQUIRE(source != nullptr);
        source->sockets.Clear();
        source->minLod.defaultValue = 0;
    }

    const auto mesh = rig.assets.ReadWithLods(rig.fixture.allocator, Lods, 0, SkeletonAsset, true);
    REQUIRE(mesh && rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.ApplyLoadedSkinnedMesh(HeroAsset, mesh).IsOk();
    }));
    const auto useLod = [&](int32 model) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetForcedLodModel(model).IsOk();
        }) && rig.Tick(0.0) &&
               rig.Tick(0.0);
    };
    REQUIRE(rig.HoldClip(0.5f) && rig.Set("arm", Shift(ArmShift)) && useLod(AllBones));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept { return c.PredictedLod() == 0; }));
    REQUIRE(rig.IsPose(0.0f, HeldArm + 5.0f) && useLod(RootOnly));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept { return c.PredictedLod() == 1; }));
    REQUIRE(rig.Remove("arm"));
    CHECK(rig.IsReference());
    REQUIRE(rig.Set("root", Shift(RootShift)));
    CHECK(rig.IsPose(2.0f, ReferenceArm));
    REQUIRE(rig.Set("arm", Shift(ArmShift)));
    CHECK(rig.IsPose(2.0f, ReferenceArm + 5.0f));
    REQUIRE(useLod(AllBones));
    CHECK(rig.IsPose(2.0f, HeldArm + 5.0f));
}

// leader를 따르는 동안의 변경은 기억했다가, 놓으면 따른다.
TEST(SkeletalMeshPreviewPose_WaitsWhileFollowingALeader) {
    PreviewRig rig;
    REQUIRE(rig.ready && rig.Set("arm", Shift(ArmShift)));
    const ObjectHandle leader = rig.fixture.AddMesh();
    const auto follow = [&](ObjectHandle target) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetLeaderPoseComponent(target).IsOk();
        });
    };
    REQUIRE(!leader.IsNull() && follow(leader) && rig.Set("root", Shift(RootShift)));
    REQUIRE(rig.Tick(HalfBlend) && rig.Count() == 2);
    REQUIRE(follow({}) && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(2.0f, ReferenceArm + 5.0f));
}

// 시간을 진행하는 중의 처리기가 바꾸면 그 진행이 끝난 평가가 따른다.
TEST(SkeletalMeshPreviewPose_ChangesInsideAnEventHandler) {
    constexpr float PlayedArm = 30.0f;
    bool waited = false;
    PreviewRig rig;
    const MutableComposition data = rig.Pose("Body", "DefaultSlot", 0.0f, PlayedArm);
    REQUIRE(rig.ready && data && rig.AddEvent(data, "Hit", 0.4f, 0.0f, true));
    REQUIRE(rig.Apply(Attack, data));
    const Name arm = rig.N("arm");
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.clipEvent
            .TryAddLambda([&rig, &waited, arm](WeakObjectRef<SkeletalMeshComponent>,
                                               const SkeletalMeshClipEvent&) noexcept {
                (void)rig.With([&](SkeletalMeshComponent& mesh) noexcept {
                    const float before = mesh.ComponentSpaceTransforms()[Arm].translation.x;
                    waited = mesh.SetPreviewBoneOffset(arm, Shift(ArmShift)).IsOk() &&
                             mesh.ComponentSpaceTransforms()[Arm].translation.x == before;
                    return true;
                });
            })
            .IsOk();
    }));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.3) && !waited);
    CHECK(rig.IsPose(0.0f, PlayedArm));
    REQUIRE(rig.Tick(0.2));
    CHECK(waited && rig.IsPose(0.0f, PlayedArm + 5.0f) && rig.Count() == 1);
}

// 옮기지 않았을 때의 자리는 자기 값만 빼고 부모의 값은 넣는다. 역변환이 없는 값이어도 된다.
TEST(SkeletalMeshPreviewPose_FindsTheBaseOfABone) {
    PreviewRig rig;
    REQUIRE(rig.ready);
    const auto isBase = [&](StringView bone, const Vec3d& expected) noexcept {
        const Name name = rig.N(bone);
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            const auto base = c.FindPreviewBoneBase(name);
            return base && (base->translation - expected).Length() <= PoseTolerance &&
                   base->scale == Vec3d::One();
        });
    };
    CHECK(isBase("arm", Vec3d(ReferenceArm, 0.0, 0.0)));
    REQUIRE(rig.HoldClip(0.5f) && rig.Set("root", QuarterTurn()));
    const Transform flat(Quatd::Identity(), Vec3d(ArmShift, 0.0, 0.0), Vec3d::Zero());
    REQUIRE(rig.Set("arm", flat));
    CHECK(isBase("root", Vec3d::Zero()) && isBase("arm", Vec3d(0.0, HeldArm, 0.0)));
    const Name missing = rig.N("tail");
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return !c.FindPreviewBoneBase(missing) && !c.FindPreviewBoneBase(Name{});
    }));
    REQUIRE(rig.SetMesh({}));
    const Name arm = rig.N("arm");
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept { return !c.FindPreviewBoneBase(arm); }));
}

// 자세를 계산하지 않는 동안에는 보이지 않거나 멈춰 있고, 다시 계산하면 그때 목록을 따른다.
TEST(SkeletalMeshPreviewPose_WaitsWhileThePoseIsNotEvaluated) {
    PreviewRig rig;
    REQUIRE(rig.ready);
    const auto setForced = [&](bool value) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            c.SetForceRefPose(value);
            return true;
        });
    };
    REQUIRE(setForced(true) && rig.Set("arm", Shift(ArmShift)) && rig.Tick(HalfBlend));
    CHECK(rig.IsReference() && rig.Count() == 1);
    REQUIRE(setForced(false) && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(0.0f, ReferenceArm + 5.0f));

    // 멈춘 동안 모두 빼면, 다시 계산할 때 참조 pose로 돌아간다.
    const auto setFrozen = [&](bool value) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            c.SetNoSkeletonUpdate(value);
            return true;
        });
    };
    REQUIRE(setFrozen(true) && rig.Clear() && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(0.0f, ReferenceArm + 5.0f));
    REQUIRE(setFrozen(false) && rig.Tick(HalfBlend));
    CHECK(rig.IsReference());
}

// 관성 블렌드는 옮기지 않은 자세를 잇는다. 옮긴 값이 블렌드와 함께 사라지지 않는다.
TEST(SkeletalMeshPreviewPose_StaysOutOfTheInertialBlend) {
    constexpr float PlayedArm = 30.0f;
    PreviewRig rig;
    const MutableComposition data = rig.Pose("Body", "DefaultSlot", 0.0f, PlayedArm);
    REQUIRE(rig.ready && data);
    data->blendIn.mode = CompositionBlendMode::Inertial;
    REQUIRE(rig.Apply(Attack, data) && rig.Set("arm", Shift(ArmShift)));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));

    PreviewRig plain;
    const MutableComposition same = plain.Pose("Body", "DefaultSlot", 0.0f, PlayedArm);
    REQUIRE(plain.ready && same);
    same->blendIn.mode = CompositionBlendMode::Inertial;
    REQUIRE(plain.Apply(Attack, same) && !plain.Play(Attack).IsNull() && plain.Tick(HalfBlend));
    float expected = 0.0f;
    REQUIRE(plain.With([&](SkeletalMeshComponent& c) noexcept {
        expected = c.ComponentSpaceTransforms()[Arm].translation.x;
        return expected > ReferenceArm && expected < PlayedArm;
    }));
    CHECK(rig.IsPose(0.0f, expected + 5.0f));
    REQUIRE(rig.Tick(HalfBlend) && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(0.0f, PlayedArm + 5.0f));

    // 본 질의는 애니메이션의 자세를 준다.
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        constexpr uint16 Bones[] = {Arm};
        Transform3f at[1];
        return c.EvaluateAnimationBones(Bones, at).IsOk() &&
               Near(at[0].translation.x, PlayedArm, PoseTolerance);
    }));
}

// 할당에 실패하면 아무것도 바뀌지 않는다.
TEST(SkeletalMeshPreviewPose_FailedAllocationChangesNothing) {
    PreviewRig rig;
    REQUIRE(rig.ready);
    auto& gate = rig.fixture.worldAllocator;
    const Name root = rig.N("root");
    const Name arm = rig.N("arm");
    const auto run = [&](auto&& change) noexcept {
        constexpr usize MaxAttempts = 32;
        for (usize attempt = 1; attempt <= MaxAttempts; ++attempt) {
            gate.FailOnAttempt(attempt);
            ErrorCode error = ErrorCode::None;
            (void)rig.With([&](SkeletalMeshComponent& c) noexcept {
                error = ErrorOf(change(c));
                return true;
            });
            gate.DisableFailure();
            if (error == ErrorCode::None) {
                return attempt > 1;
            }

            CHECK(error == ErrorCode::OutOfMemory && rig.Count() == 0 && rig.IsReference());
        }

        return false;
    };
    // 처음 평가가 pose 버퍼를 만드는 할당은 세지 않는다.
    REQUIRE(rig.Set("arm", Shift(ArmShift)) && rig.Clear());
    CHECK(run([&](SkeletalMeshComponent& c) noexcept {
        return c.SetPreviewBoneOffset(arm, Shift(ArmShift));
    }));
    CHECK(rig.IsPose(0.0f, ReferenceArm + 5.0f));
    REQUIRE(rig.Clear());
    CHECK(run([&](SkeletalMeshComponent& c) noexcept {
        const PreviewBoneOffset both[] = {{root, Shift(RootShift)}, {arm, Shift(ArmShift)}};
        return c.SetPreviewBoneOffsets(both);
    }));
    CHECK(rig.IsPose(2.0f, ReferenceArm + 5.0f));
}

// 물리와 소켓이 옮긴 자세를 쓴다: kinematic body가 따라가고, 섞기 뒤에도 쌓이지 않는다.
TEST(SkeletalMeshPreviewPose_MovesBodiesAndSockets) {
    constexpr double Lift = 6.0;
    using ragdoll_test_support::BoneSpacing;
    using ragdoll_test_support::HandBody;
    using ragdoll_test_support::Ragdoll;
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept { component.SetEnableGravity(false); },
        rig.MakePhysics(BodyCollisionResponse::Enabled, false));
    REQUIRE(!mesh.IsNull());
    const Name hand = rig.assets.Intern("hand");
    const Transform up(Quatd::Identity(), Vec3d(0.0, 0.0, Lift), Vec3d::One());
    PhysicsBodyHandle body;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetPreviewBoneOffset(hand, up));
        body = component.PhysicsBodies()[static_cast<usize>(HandBody)];
        CHECK(ragdoll_test_support::Near(
            component.SocketTransform(hand, SocketSpace::World).translation.z, Lift));
    });
    constexpr int Frames = 3;
    rig.Frames(Frames);
    CHECK(ragdoll_test_support::Near(rig.Read(body).location.z, Lift));
    CHECK(ragdoll_test_support::Near(rig.Read(body).location.x, BoneSpacing * 2.0));

    // 섞이는 본의 부모를 옮겨도 프레임마다 쌓이지 않는다.
    const Name root = rig.assets.Intern("root");
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetPreviewBoneOffset(root, up));
    });
    rig.Frames(Frames * 2);
    CHECK(ragdoll_test_support::Near(rig.Read(body).location.z, Lift * 2.0));
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.RemovePreviewBoneOffset(root));
    });

    // 메시를 다시 읽으면 새 body가 옮긴 자리에 생긴다.
    REQUIRE(rig.ApplyMesh(mesh, rig.MakePhysics(BodyCollisionResponse::Enabled, false)));
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        body = component.PhysicsBodies()[static_cast<usize>(HandBody)];
    });
    CHECK(ragdoll_test_support::Near(rig.Read(body).location.z, Lift));
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.ClearPreviewBoneOffsets();
    });
    rig.Frames(Frames);
    CHECK(ragdoll_test_support::Near(rig.Read(body).location.z, 0.0));
}

} // namespace skeletal_mesh_preview_pose_tests_file
} // namespace rocks::test

#endif // ROCKS_WITH_EDITOR_DATA
