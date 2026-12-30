#include "../../ControlRig/Tests/RigTestHierarchy.h"
#include "../Private/ControlRigMeshPose.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <ControlRig/RigTransformMath.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 스켈레탈 메시의 자세를 읽고 만드는 계산이다(Docs/Design/ControlRig 12.4절).
namespace rocks::test {
namespace control_rig_mesh_pose_tests_file {

using namespace rig_test;
using detail::ControlRigPosedBone;

constexpr uint32 BoneCount = 5;
enum Bones : uint32 {
    Root,
    Spine,
    Arm,
    Hand,
    Leg
};

// root 아래에 spine, arm, hand가 이어지고 leg는 root의 다른 자식이다.
struct PoseScene {
    PoseScene() noexcept : names(allocator), skeleton(allocator), bones(allocator) {
        ready = names.Initialize(NamePoolConfig{}).IsOk() &&
                Add("root", -1, Turned(0.0, 0.0, 0.0)) &&
                Add("spine", Root, Turned(0.0, 30.0, 0.0, 40.0)) &&
                Add("arm", Spine, Turned(20.0, 0.0, 10.0, 20.0)) &&
                Add("hand", Arm, At(10.0, 0.0, 0.0)) && Add("leg", Root, At(0.0, 8.0, -30.0));
        PoseSkeletonReport report(allocator);
        ready = ready && BuildPoseSkeleton(skeleton, bones, report).IsOk() &&
                bones.BoneCount() == BoneCount;
    }

    bool Add(StringView text, int32 parent, const Transform3d& local) noexcept {
        BoneInfo bone(allocator);
        const auto name = names.TryIntern(text);
        bone.name = name ? name.Value() : Name();
        bone.parentIndex = parent;
        return name && skeleton.bones.bones.TryPushBack(Move(bone)) &&
               skeleton.bones.referencePose.TryPushBack(local.ToTransform()) &&
               skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation);
    }

    Transform3d Reference(uint32 bone) const noexcept {
        return bones.ReferenceLocal()[bone].ToTransform3d();
    }

    void Build(Span<ControlRigPosedBone> posed) noexcept {
        detail::BuildMeshPose(bones, posed, Span<Transform3d>(places), Span<Transform3f>(local));
    }

    // local을 이어 붙인 것이 places와 같은지다.
    bool AreJoined(double tolerance = 1.0e-3) const noexcept {
        Transform3d joined[BoneCount];
        for (uint32 bone = 0; bone < BoneCount; ++bone) {
            const int32 parent = bones.ParentIndex(bone);
            const Transform3d own = local[bone].ToTransform3d();
            joined[bone] = parent < 0 ? own : PlaceRigTransform(own, joined[parent]);
            if (!NearTransform(joined[bone], places[bone], tolerance)) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    NamePool names;
    Skeleton skeleton;
    PoseSkeleton bones;
    Transform3d places[BoneCount];
    Transform3f local[BoneCount];
    bool ready = false;
};

ControlRigPosedBone Posed(uint32 bone, const Transform3d& place, float weight = 1.0f) noexcept {
    ControlRigPosedBone posed;
    posed.bone = bone;
    posed.place = place;
    posed.weight = weight;
    return posed;
}

TEST(ControlRigMeshPose_NothingPosedIsTheReference) {
    PoseScene scene;
    REQUIRE(scene.ready);
    scene.Build({});
    for (uint32 bone = 0; bone < BoneCount; ++bone) {
        CHECK(NearTransform(scene.local[bone].ToTransform3d(), scene.Reference(bone)));
        CHECK(NearTransform(scene.places[bone],
                            scene.bones.ReferenceComponent()[bone].ToTransform3d(), 1.0e-4));
    }
}

TEST(ControlRigMeshPose_PosedBonesAreInPlaceAndTheRestFollows) {
    PoseScene scene;
    REQUIRE(scene.ready);
    const Transform3d arm = Turned(5.0, -70.0, 15.0, 33.0);
    ControlRigPosedBone posed[] = {Posed(Arm, arm)};
    scene.Build(Span<ControlRigPosedBone>(posed));
    CHECK(!posed[0].isRefused);
    CHECK(NearTransform(scene.places[Arm], arm, 1.0e-4));
    CHECK(NearTransform(scene.places[Hand], PlaceRigTransform(scene.Reference(Hand), arm), 1.0e-4));
    for (const uint32 bone : {Root, Spine, Hand, Leg}) {
        CHECK(NearTransform(scene.local[bone].ToTransform3d(), scene.Reference(bone)));
    }

    CHECK(scene.AreJoined());
}

// 부모와 자식을 함께 놓으면 자식은 부모가 옮겨 간 뒤에도 제 자리에 있다. 축마다 크기가 달라도
// 그렇다.
TEST(ControlRigMeshPose_EveryBoneReachesItsPlace) {
    PoseScene scene;
    REQUIRE(scene.ready);
    RandomStream random(7351);
    for (int round = 0; round < 200; ++round) {
        ControlRigPosedBone posed[BoneCount];
        for (uint32 bone = 0; bone < BoneCount; ++bone) {
            Transform3d place = RandomTransform(random);
            if (round >= 100) {
                place.scale = Vec3d(0.5 + random.NextDouble01(), 0.5 + random.NextDouble01(),
                                    -0.5 - random.NextDouble01());
            }

            posed[bone] = Posed(bone, place);
        }

        scene.Build(Span<ControlRigPosedBone>(posed));
        for (uint32 bone = 0; bone < BoneCount; ++bone) {
            CHECK(!posed[bone].isRefused);
            CHECK(NearTransform(scene.places[bone], posed[bone].place, 1.0e-3));
        }

        CHECK(scene.AreJoined());
    }
}

// 가중은 부모의 새 자리에서 기준 자세의 local과 섞는다.
TEST(ControlRigMeshPose_WeightBlendsWithTheReference) {
    PoseScene scene;
    REQUIRE(scene.ready);
    const Transform3d root = Turned(0.0, 90.0, 0.0, 100.0);
    const Transform3d leg = At(100.0, 0.0, 50.0);
    ControlRigPosedBone posed[] = {Posed(Root, root), Posed(Leg, leg, 0.25f)};
    scene.Build(Span<ControlRigPosedBone>(posed));
    const Transform3d whole = RemoveRigTransform(leg, root, Transform3d::Identity());
    const Vec3d from = scene.Reference(Leg).translation;
    const Vec3d blended = from + (whole.translation - from) * 0.25;
    CHECK((scene.local[Leg].ToTransform3d().translation - blended).IsNearlyZero(1.0e-4));
    CHECK(scene.AreJoined());
}

TEST(ControlRigMeshPose_UnusablePlacesKeepTheReference) {
    PoseScene scene;
    REQUIRE(scene.ready);
    const double endless = platform::PlatformMath::Infinity<double>();
    // 둘째는 double로는 되지만 float로는 넘친다.
    for (const double bad : {endless, endless - endless, 1.0e300}) {
        ControlRigPosedBone posed[] = {Posed(Spine, At(bad, 0.0, 0.0)),
                                       Posed(Arm, At(1.0, 2.0, 3.0))};
        scene.Build(Span<ControlRigPosedBone>(posed));
        CHECK((posed[0].isRefused && !posed[1].isRefused));
        CHECK(NearTransform(scene.local[Spine].ToTransform3d(), scene.Reference(Spine)));
        CHECK(NearTransform(scene.places[Arm], At(1.0, 2.0, 3.0), 1.0e-4));
    }

    // 다시 쓸 수 있게 되면 표시도 풀린다.
    ControlRigPosedBone posed[] = {Posed(Spine, At(1.0, 0.0, 0.0))};
    posed[0].isRefused = true;
    scene.Build(Span<ControlRigPosedBone>(posed));
    CHECK(!posed[0].isRefused);
}

// 크기가 0인 부모 아래에서는 되돌릴 수 없는 축에 기준 자세를 쓴다. 수가 아닌 것은 나오지 않는다.
TEST(ControlRigMeshPose_ZeroScaleParents) {
    PoseScene scene;
    REQUIRE(scene.ready);
    Transform3d flat = At(0.0, 0.0, 5.0);
    flat.scale = Vec3d(1.0, 0.0, 1.0);
    ControlRigPosedBone posed[] = {Posed(Spine, flat), Posed(Arm, At(7.0, 0.0, 9.0))};
    scene.Build(Span<ControlRigPosedBone>(posed));
    CHECK((!posed[0].isRefused && !posed[1].isRefused));
    for (const Transform3f& bone : scene.local) {
        CHECK(bone.IsValid());
    }

    CHECK((scene.places[Arm].translation - Vec3d(7.0, 0.0, 9.0)).IsNearlyZero(1.0e-4));
}

TEST(ControlRigMeshPose_BonesWithoutAValueFollowTheirAncestors) {
    PoseScene scene;
    REQUIRE(scene.ready);
    const Transform3d spine = Turned(10.0, 40.0, -20.0, 15.0);
    const Transform3f junk = At(900.0, 900.0, 900.0).RoundToTransform3f();
    Transform3f component[BoneCount] = {junk, junk, junk, junk, junk};
    component[Root] = At(1.0, 2.0, 3.0).RoundToTransform3f();
    component[Spine] = spine.RoundToTransform3f();
    const uint16 evaluated[] = {Root, Spine};
    Transform3d out[BoneCount];
    detail::ReadMeshPlaces(scene.bones, Span<const Transform3f>(component),
                           Span<const uint16>(evaluated), Span<Transform3d>(out));
    CHECK(NearTransform(out[Root], At(1.0, 2.0, 3.0), 1.0e-4));
    CHECK(NearTransform(out[Spine], spine, 1.0e-4));
    const Transform3d arm = PlaceRigTransform(scene.Reference(Arm), spine);
    CHECK(NearTransform(out[Arm], arm, 1.0e-4));
    CHECK(NearTransform(out[Hand], PlaceRigTransform(scene.Reference(Hand), arm), 1.0e-4));
    CHECK(NearTransform(out[Leg], PlaceRigTransform(scene.Reference(Leg), At(1.0, 2.0, 3.0)),
                        1.0e-4));
    // 비면 모두 값이 있다.
    detail::ReadMeshPlaces(scene.bones, Span<const Transform3f>(component), {},
                           Span<Transform3d>(out));
    CHECK(NearTransform(out[Hand], At(900.0, 900.0, 900.0), 1.0e-3));
}

} // namespace control_rig_mesh_pose_tests_file
} // namespace rocks::test
