#include "RigTestHierarchy.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <ControlRig/RigPoseTransfer.h>
#include <Core/Containers/Array.h>
#include <Platform/Memory.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
using namespace rocks::rig_test;

namespace rig_pose_transfer_tests_file {

namespace {

constexpr int32 NoParent = -1;

// 메시 하나와 rig 하나, 그 사이의 연결이다.
struct TransferScene : RigScene {
    TransferScene() noexcept
        : mesh(allocator), pose(allocator), before(allocator), present(allocator),
          counting(allocator), transfer(counting) {
    }

    // 기준 자세가 local인 메시의 본이다.
    int32 MeshBone(Name name, int32 parent, const Transform3d& local) noexcept {
        const auto index = static_cast<uint16>(mesh.Size());
        CHECK(mesh.TryPushBack(ControlRigBone{name, parent, local, false}));
        CHECK(pose.TryPushBack(local.RoundToTransform3f()));
        CHECK(present.TryPushBack(index));
        return index;
    }

    int32 MeshBone(StringView name, int32 parent, const Transform3d& local) noexcept {
        return MeshBone(Text(name), parent, local);
    }

    Result<void> TryBind(const RigPoseTransferOptions& options = {}) noexcept {
        if (!bones) {
            auto made = ControlRigBones::Create(mesh.View(), {}, allocator);
            CHECK(made);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            bones = made.Value();
        }

        return transfer.Bind(hierarchy, bones, options);
    }

    void Bind(const RigPoseTransferOptions& options = {}) noexcept {
        CHECK(TryBind(options));
    }

    void Read() noexcept {
        before.Clear();
        CHECK(before.TryAppend(pose.View()));
        transfer.Read(pose.View(), present.View(), hierarchy);
    }

    // 쓴 본의 수를 돌려준다. 쓰지 않은 본은 비트까지 그대로여야 한다.
    uint32 Write() noexcept {
        const Span<const uint16> written =
            transfer.Write(hierarchy, present.View(), pose.View(), isRejected);
        usize next = 0;
        for (uint32 bone = 0; bone < pose.Size(); ++bone) {
            if (next < written.Size() && written[next] == bone) {
                ++next;
            } else {
                CHECK(platform::MemoryEquals(&pose[bone], &before[bone], sizeof(Transform3f)));
            }
        }

        CHECK(next == written.Size());
        return static_cast<uint32>(written.Size());
    }

    // pose의 부모를 하나씩 곱한 component 기준의 자리다.
    Transform3d Place(int32 bone) const noexcept {
        const Transform3d local = pose[static_cast<usize>(bone)].ToTransform3d();
        const int32 parent = mesh[static_cast<usize>(bone)].parent;
        return parent < 0 ? local : Combine(local, Place(parent));
    }

    // 크기가 고른 자세만 쓰므로 그대로 곱해도 된다.
    static Transform3d Combine(const Transform3d& local, const Transform3d& parent) noexcept {
        return Transform3d(parent.rotation * local.rotation,
                           parent.translation +
                               parent.rotation.RotateVector(parent.scale * local.translation),
                           parent.scale * local.scale);
    }

    void Drop(int32 bone) noexcept {
        uint32 kept = 0;
        for (const uint16 each : present) {
            if (each != bone) {
                present[kept++] = each;
            }
        }

        CHECK(present.TryResize(kept));
    }

    Array<ControlRigBone> mesh;
    Array<Transform3f> pose;
    // Read에 준 pose다.
    Array<Transform3f> before;
    Array<uint16> present;
    SharedPtr<const ControlRigBones> bones;
    test::NFailAllocator counting;
    RigPoseTransfer transfer;
    bool isRejected = false;
};

// float를 거친 자세를 견준다.
bool IsNear(const Transform3d& left, const Transform3d& right, double tolerance = 1.0e-4) noexcept {
    return (left.translation - right.translation).GetAbs().MaxComponent() < tolerance &&
           (left.scale - right.scale).GetAbs().MaxComponent() < tolerance &&
           NearRotation(left.rotation, right.rotation, 1.0e-6);
}

Transform3d RandomLocal(RandomStream& random) noexcept {
    Transform3d local = RandomTransform(random);
    local.scale = Vec3d::Splat(0.8 + 0.45 * random.NextDouble01());
    return local;
}

bool OneIn(RandomStream& random, uint32 count) noexcept {
    return random.NextUInt32Below(count) == 0;
}

// 무작위 메시와, 그 본의 일부를 다른 차례와 다른 부모로 둔 rig다.
struct RandomTransferScene : TransferScene {
    explicit RandomTransferScene(uint32 seed) noexcept : random(seed), elements(allocator) {
        const uint32 count = 1 + random.NextUInt32Below(12);
        CHECK(elements.TryResize(count));
        for (uint32 bone = 0; bone < count; ++bone) {
            const int32 parent =
                static_cast<int32>(random.NextUInt32Below(bone + 1)) - (OneIn(random, 6) ? 1 : 0);
            (void)MeshBone(Numbered("m", bone), bone == 0 ? NoParent : Limited(parent, bone),
                           RandomLocal(random));
            elements[bone] = NoElement;
        }

        // 메시의 차례와 상관없이 더한다.
        for (uint32 step = 0; step < 2 * count; ++step) {
            const uint32 bone = random.NextUInt32Below(count);
            if (elements[bone] == NoElement) {
                elements[bone] = Bone(mesh[bone].name, ParentFor(bone), RandomLocal(random));
            }
        }
    }

    static int32 Limited(int32 parent, uint32 bone) noexcept {
        return parent >= static_cast<int32>(bone) ? static_cast<int32>(bone) - 1 : parent;
    }

    uint32 ParentFor(uint32 bone) noexcept {
        const int32 parent = mesh[bone].parent;
        const uint32 same = parent < 0 ? NoElement : elements[static_cast<usize>(parent)];
        if (!OneIn(random, 3)) {
            return same;
        }

        uint32 other = elements[random.NextUInt32Below(static_cast<uint32>(elements.Size()))];
        if (OneIn(random, 2)) {
            StringBuilder<32> text(allocator);
            CHECK(text.TryAppendFormat("between{}", bone));
            other = OneIn(random, 2) ? Pivot(text.View(), other, RandomLocal(random))
                                     : Control(text.View(), other, RigControlType::Transform,
                                               RandomLocal(random));
        }

        return other;
    }

    // 본마다 반쯤을 고른다. 하나도 없으면 없는 이름을 넣는다.
    void Choose(Array<Name>& list) noexcept {
        for (const ControlRigBone& bone : mesh) {
            if (OneIn(random, 2)) {
                CHECK(list.TryPushBack(bone.name));
            }
        }

        CHECK(list.TryPushBack(Text("nowhere")));
    }

    RandomStream random;
    // 메시의 본마다 rig의 요소다.
    Array<uint32> elements;
};

} // namespace

// 아무것도 하지 않는 rig는 받은 pose를 비트까지 그대로 둔다.
TEST(RigPoseTransfer_IdleRigsChangeNothing) {
    for (uint32 seed = 1; seed <= 300; ++seed) {
        RandomTransferScene scene(seed);
        scene.Bind();
        for (uint32 run = 0; run < 2; ++run) {
            scene.Read();
            CHECK(scene.Write() == 0 && !scene.isRejected);
            scene.pose[0].translation.x += 0.1f;
        }
    }
}

// 읽은 본은 메시와 같은 자리에 있고, 쓴 본은 rig와 같은 자리에 온다. 나머지는 부모를 따른다.
TEST(RigPoseTransfer_RandomRigsMatchPlainComposition) {
    uint32 moved = 0;
    for (uint32 seed = 1; seed <= 600; ++seed) {
        RandomTransferScene scene(seed);
        RandomStream& random = scene.random;
        const auto count = static_cast<int32>(scene.mesh.Size());
        Array<Name> inputs(scene.allocator);
        Array<Name> outputs(scene.allocator);
        RigPoseTransferOptions options;
        if (OneIn(random, 2)) {
            scene.Choose(inputs);
            scene.Choose(outputs);
            options.inputBones = inputs.View();
            options.outputBones = outputs.View();
        }

        const auto isIn = [](const Array<Name>& list, Name name) noexcept {
            for (const Name each : list) {
                if (each == name) {
                    return true;
                }
            }

            return list.IsEmpty();
        };
        scene.Bind(options);
        // LOD로 빠진 본의 자식도 함께 빠진다.
        Array<bool> isPresent(scene.allocator);
        for (int32 bone = 0; bone < count; ++bone) {
            const int32 parent = scene.mesh[static_cast<usize>(bone)].parent;
            const bool isKept =
                (parent < 0 || isPresent[static_cast<usize>(parent)]) && !OneIn(random, 8);
            CHECK(isPresent.TryPushBack(isKept));
            if (!isKept) {
                scene.Drop(bone);
            }
        }

        for (Transform3f& local : scene.pose) {
            local = RandomLocal(random).RoundToTransform3f();
        }

        scene.Read();
        for (int32 bone = 0; bone < count; ++bone) {
            const auto index = static_cast<usize>(bone);
            const uint32 element = scene.elements[index];
            if (element == NoElement) {
                continue;
            }

            if (isPresent[index] && isIn(inputs, scene.mesh[index].name)) {
                CHECK(IsNear(scene.Global(element), scene.Place(bone), 1.0e-2));
            } else {
                CHECK(
                    IsNear(scene.Local(element), scene.hierarchy.Transform(element, RigSpace::Local,
                                                                           RigPoseKind::Initial)));
            }
        }

        for (uint32 step = 0; step < random.NextUInt32Below(4); ++step) {
            const uint32 element = random.NextUInt32Below(scene.hierarchy.ElementCount() + 1);
            if (element < scene.hierarchy.ElementCount()) {
                CHECK(scene.hierarchy.SetTransform(element, RandomLocal(random), RigSpace::Local));
            }
        }

        moved += scene.Write();
        CHECK(!scene.isRejected);
        for (int32 bone = 0; bone < count; ++bone) {
            const auto index = static_cast<usize>(bone);
            const uint32 element = scene.elements[index];
            if (isPresent[index] && element != NoElement && isIn(outputs, scene.mesh[index].name)) {
                CHECK(IsNear(scene.Place(bone), scene.Global(element), 1.0e-2));
            } else {
                CHECK(platform::MemoryEquals(&scene.pose[index], &scene.before[index],
                                             sizeof(Transform3f)));
            }
        }
    }

    CHECK(moved > 600);
}

// 위팔만 움직여도 component 기준으로 옮기는 손은 제자리에 남는다.
TEST(RigPoseTransfer_ReparentedBonesStayWhenAncestorsMove) {
    TransferScene scene;
    const int32 root = scene.MeshBone("root", NoParent, At(0.0, 0.0, 0.0));
    const int32 upper = scene.MeshBone("upper", root, At(0.0, 0.0, 100.0));
    const int32 fore = scene.MeshBone("fore", upper, At(30.0, 0.0, 0.0));
    const int32 hand = scene.MeshBone("hand", fore, At(30.0, 0.0, 0.0));
    const uint32 rigRoot = scene.Bone("root", NoElement, At(0.0, 0.0, 0.0));
    const uint32 rigUpper = scene.Bone("upper", rigRoot, At(0.0, 0.0, 100.0));
    (void)scene.Bone("hand", rigRoot, At(60.0, 0.0, 100.0));
    scene.Bind();
    scene.Read();
    REQUIRE(scene.hierarchy.SetTransform(rigUpper, At(0.0, 7.0, 100.0), RigSpace::Local));
    CHECK(scene.Write() == 2);
    CHECK(IsNear(scene.Place(fore), At(30.0, 7.0, 100.0)));
    CHECK(IsNear(scene.Place(hand), At(60.0, 0.0, 100.0)));
}

// 왼발을 읽어 오른손만 쓴다.
TEST(RigPoseTransfer_ChosenBonesOnly) {
    TransferScene scene;
    const int32 root = scene.MeshBone("root", NoParent, At(0.0, 0.0, 0.0));
    const int32 foot = scene.MeshBone("foot_l", root, At(0.0, 0.0, 0.0));
    const int32 hand = scene.MeshBone("hand_r", root, At(0.0, 0.0, 0.0));
    const uint32 rigRoot = scene.Bone("root", NoElement, At(1.0, 0.0, 0.0));
    const uint32 rigFoot = scene.Bone("foot_l", rigRoot, At(0.0, 0.0, 0.0));
    const uint32 rigHand = scene.Bone("hand_r", rigRoot, At(0.0, 0.0, 0.0));
    const Name inputs[] = {scene.Text("foot_l"), scene.Text("nowhere")};
    const Name outputs[] = {scene.Text("hand_r")};
    RigPoseTransferOptions options;
    options.inputBones = inputs;
    options.outputBones = outputs;
    scene.Bind(options);
    scene.pose[static_cast<usize>(root)].translation = Vec3(5.0f, 0.0f, 0.0f);
    scene.pose[static_cast<usize>(foot)].translation = Vec3(0.0f, 3.0f, 0.0f);
    scene.Read();
    // 루트는 읽지 않으므로 발은 component의 자리로 들어간다.
    CHECK(IsNear(scene.Local(rigRoot), At(1.0, 0.0, 0.0)));
    CHECK(IsNear(scene.Global(rigFoot), At(5.0, 3.0, 0.0)));
    REQUIRE(scene.hierarchy.SetTransform(rigHand, scene.Global(rigFoot), RigSpace::Global));
    REQUIRE(scene.hierarchy.SetTransform(rigFoot, At(90.0, 0.0, 0.0), RigSpace::Global));
    CHECK(scene.Write() == 1);
    CHECK(IsNear(scene.Place(hand), At(5.0, 3.0, 0.0)));
}

// 넣지 않는 본은 고른 대로 처음 자세나 앞의 결과에서 시작한다. 고른 본이 LOD로 빠지면 언제나 처음
// 자세다.
TEST(RigPoseTransfer_MissingBonesDoNotAccumulate) {
    for (const bool resets : {true, false}) {
        TransferScene scene;
        const int32 root = scene.MeshBone("root", NoParent, At(0.0, 0.0, 0.0));
        const int32 twist = scene.MeshBone("twist", root, At(9.0, 0.0, 0.0));
        (void)scene.Bone("root", NoElement, At(0.0, 0.0, 0.0));
        const uint32 rigTwist = scene.Bone("twist", 0, At(1.0, 0.0, 0.0));
        const uint32 extra = scene.Bone("extra", 0, At(1.0, 0.0, 0.0));
        RigPoseTransferOptions options;
        options.resetsToInitial = resets;
        scene.Bind(options);
        scene.Drop(twist);
        for (uint32 run = 0; run < 3; ++run) {
            scene.Read();
            CHECK(IsNear(scene.Local(rigTwist), At(1.0, 0.0, 0.0)));
            CHECK(IsNear(scene.Local(extra), At(resets ? 1.0 : 1.0 + run, 0.0, 0.0)));
            for (const uint32 element : {rigTwist, extra}) {
                Transform3d local = scene.Local(element);
                local.translation.x += 1.0;
                REQUIRE(scene.hierarchy.SetTransform(element, local, RigSpace::Local));
            }

            CHECK(scene.Write() == 0);
        }

        // pose를 넣지 않으면 rig의 자세를 그대로 쓴다.
        options.transfersPose = false;
        options.resetsToInitial = true;
        scene.Bind(options);
        REQUIRE(scene.present.TryPushBack(static_cast<uint16>(twist)));
        scene.Read();
        CHECK(IsNear(scene.Local(rigTwist), At(1.0, 0.0, 0.0)));
        CHECK(scene.Write() == 2);
        CHECK(IsNear(scene.Place(twist), At(1.0, 0.0, 0.0)));
    }
}

// 크기가 0인 부모 아래와 float에 담지 못하는 값이다.
TEST(RigPoseTransfer_UnusableResultsKeepTheGivenPose) {
    TransferScene scene;
    const int32 root = scene.MeshBone("root", NoParent, At(0.0, 0.0, 0.0));
    const int32 flat = scene.MeshBone("flat", root, At(0.0, 0.0, 0.0));
    const int32 hand = scene.MeshBone("hand", flat, At(3.0, 4.0, 5.0));
    const uint32 rigRoot = scene.Bone("root", NoElement, At(0.0, 0.0, 0.0));
    const uint32 rigHand = scene.Bone("hand", rigRoot, At(0.0, 0.0, 0.0));
    scene.pose[static_cast<usize>(flat)].scale = Vec3(0.0f, 0.0f, 0.0f);
    scene.Bind();
    scene.Read();
    CHECK(scene.Write() == 0 && !scene.isRejected);
    REQUIRE(scene.hierarchy.SetTransform(rigHand, Turned(10.0, 20.0, 30.0, 8.0), RigSpace::Global));
    (void)scene.Write();
    CHECK(!scene.isRejected && scene.pose[static_cast<usize>(hand)].IsValid());

    scene.Read();
    REQUIRE(scene.hierarchy.SetTransform(rigHand, At(1.0e300, 0.0, 0.0), RigSpace::Global));
    CHECK(scene.Write() == 0 && scene.isRejected);
    // 다음에 쓸 수 있는 값이 나오면 다시 쓴다.
    scene.Read();
    CHECK(scene.Write() == 0 && !scene.isRejected);
    REQUIRE(scene.hierarchy.SetTransform(rigRoot, At(1.0e300, 0.0, 0.0), RigSpace::Local));
    CHECK(scene.Write() <= 1 && scene.isRejected);
}

// 본이 컨트롤을 따르면 읽는 차례는 컨트롤이 지금 따르는 부모에 달려 있다.
TEST(RigPoseTransfer_ReadsParentsFirstAfterASwitch) {
    TransferScene scene;
    const int32 root = scene.MeshBone("root", NoParent, At(0.0, 0.0, 0.0));
    const int32 tip = scene.MeshBone("tip", root, At(1.0, 0.0, 0.0));
    (void)scene.MeshBone("left", root, At(2.0, 0.0, 0.0));
    (void)scene.MeshBone("right", root, At(3.0, 0.0, 0.0));
    const uint32 rigRoot = scene.Bone("root", NoElement, At(0.0, 0.0, 0.0));
    const uint32 left = scene.Bone("left", rigRoot, At(2.0, 0.0, 0.0));
    const uint32 control = scene.Control("control", left, RigControlType::Transform);
    const uint32 rigTip = scene.Bone("tip", control, At(0.0, 0.0, 0.0));
    const uint32 right = scene.Bone("right", rigRoot, At(3.0, 0.0, 0.0));
    REQUIRE(scene.builder.AddParent(control, right, RigParentWeight(0.0)));
    scene.Bind();
    for (const uint32 parent : {left, right, left, right}) {
        REQUIRE(scene.hierarchy.SwitchParent(control, parent));
        for (Transform3f& local : scene.pose) {
            local.translation.y += 10.0f;
        }

        scene.Read();
        CHECK(IsNear(scene.Global(rigTip), scene.Place(tip)));
        CHECK(IsNear(scene.Global(left), At(2.0, scene.Global(right).translation.y, 0.0)));
        CHECK(scene.Write() == 0);
    }
}

// 이은 뒤에는 할당하지 않고, 잇다가 실패하면 다시 이을 수 있다.
TEST(RigPoseTransfer_AllocatesOnlyWhileBinding) {
    RandomTransferScene scene(11);
    REQUIRE(scene.TryBind());
    uint64 attempts = 0;
    for (uint64 attempt = 1;; ++attempt) {
        RigPoseTransfer fresh(scene.counting);
        scene.counting.FailOnAttempt(attempt);
        const auto bound = fresh.Bind(scene.hierarchy, scene.bones);
        scene.counting.DisableFailure();
        if (bound) {
            break;
        }

        ++attempts;
        CHECK(bound.Error() == ErrorCode::OutOfMemory);
        CHECK(fresh.Bind(scene.hierarchy, scene.bones));
    }

    CHECK(attempts >= 4);
    scene.counting.FailFromAttempt(1);
    for (uint32 run = 0; run < 3; ++run) {
        scene.Read();
        CHECK(scene.hierarchy.SetTransform(0, RandomLocal(scene.random), RigSpace::Local));
        (void)scene.Write();
    }

    CHECK(scene.counting.Attempts() == 0);
}

} // namespace rig_pose_transfer_tests_file
