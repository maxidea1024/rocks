#include <Animation/Skeleton.h>
#include <Base/InitializerList.h>
#include <ControlRig/Tests/ControlRigTestAsset.h>
#include <ControlRigTools/ControlRigBoneImport.h>
#include <Object/ValueSame.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <ControlRig/ControlRigElement.generated.h>

// 스켈레톤에서 본과 커브를 가져오는 일의 시험이다(Docs/Design/ControlRig 8.9절).
namespace control_rig_bone_import_tests {

using namespace rocks;
using namespace rocks::rig_test;

constexpr RigElementKind Bone = RigElementKind::Bone;
constexpr RigElementKind Pivot = RigElementKind::Pivot;
constexpr RigElementKind Control = RigElementKind::Control;

struct ImportScene : RigAssetScene {
    ImportScene() noexcept : skeleton(allocator) {
    }

    void SkeletonBone(StringView name, int32 parent, const Transform3d& local) noexcept {
        BoneInfo bone(allocator);
        bone.name = Text(name);
        bone.parentIndex = parent;
        CHECK(skeleton.bones.bones.TryPushBack(Move(bone)));
        CHECK(skeleton.bones.referencePose.TryPushBack(local.ToTransform()));
        CHECK(skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation));
    }

    void ClearSkeleton() noexcept {
        skeleton.bones.bones.Clear();
        skeleton.bones.referencePose.Clear();
        skeleton.retargetModes.Clear();
        skeleton.virtualBones.Clear();
    }

    // root - spine - hand. spine은 Z로 90도 돌아 있다.
    void Arm() noexcept {
        SkeletonBone("root", NoParentBone, At(1.0, 0.0, 0.0));
        SkeletonBone("spine", 0, Turned(0.0, 90.0, 0.0, 10.0));
        SkeletonBone("hand", 1, At(5.0, 0.0, 0.0));
    }

    // spine이 없는 같은 스켈레톤이다.
    void ArmWithoutSpine() noexcept {
        ClearSkeleton();
        SkeletonBone("root", NoParentBone, At(1.0, 0.0, 0.0));
        SkeletonBone("hand", 0, At(5.0, 0.0, 0.0));
    }

    void SkeletonVirtualBone(StringView name, StringView source, StringView target) noexcept {
        VirtualBone bone;
        bone.name = Text(name);
        bone.sourceBone = Text(source);
        bone.targetBone = Text(target);
        CHECK(skeleton.virtualBones.TryPushBack(bone));
    }

    void SkeletonCurve(StringView name) noexcept {
        SkeletonCurveInfo curve(allocator);
        curve.name = Text(name);
        CHECK(skeleton.curves.TryPushBack(Move(curve)));
    }

    ErrorCode Import() noexcept {
        return ImportRigBones(skeleton, names, rig).Error();
    }

    const ControlRigElement& Element(RigElementKind kind, StringView name) noexcept {
        for (const ControlRigElement& element : rig.elements) {
            if (element.kind == kind && element.name == Text(name)) {
                return element;
            }
        }

        platform::Fatal("Control rig test element is missing");
    }

    // 요소의 이름이 차례대로 expected인지다.
    bool NamesAre(std::initializer_list<StringView> expected) noexcept {
        if (rig.elements.Size() != expected.size()) {
            return false;
        }

        usize index = 0;
        for (const StringView name : expected) {
            if (rig.elements[index++].name != Text(name)) {
                return false;
            }
        }

        return true;
    }

    bool HasParents(RigElementKind kind, StringView name,
                    std::initializer_list<StringView> expected) noexcept {
        const Array<ControlRigParent>& parents = Element(kind, name).parents;
        if (parents.Size() != expected.size()) {
            return false;
        }

        usize index = 0;
        for (const StringView parent : expected) {
            if (parents[index++].name != Text(parent)) {
                return false;
            }
        }

        return true;
    }

    // 만든 계층에서 요소의 처음 자리다. 컨트롤은 값이 0일 때의 자리다.
    Transform3d Place(RigElementKind kind, StringView name) noexcept {
        CHECK(Build() == ErrorCode::None);
        const uint32 element = built.Find({kind, Text(name)});
        CHECK(element != NoElement);
        return kind == RigElementKind::Control
                   ? built.ControlOffset(element, RigSpace::Global, RigPoseKind::Initial)
                   : built.Transform(element, RigSpace::Global, RigPoseKind::Initial);
    }

    Skeleton skeleton;
};

TEST(ControlRigImport_FillsAnEmptyRig) {
    ImportScene scene;
    scene.Arm();
    scene.SkeletonVirtualBone("VB reach", "root", "hand");
    scene.SkeletonVirtualBone("VB hold", "VB reach", "spine");
    REQUIRE(scene.Import() == ErrorCode::None);
    CHECK(scene.NamesAre({"root", "spine", "hand", "VB reach", "VB hold"}));
    CHECK(scene.HasParents(Bone, "root", {}));
    CHECK(scene.HasParents(Bone, "spine", {"root"}));
    CHECK(scene.HasParents(Bone, "hand", {"spine"}));
    CHECK(scene.HasParents(Bone, "VB reach", {"root"}));
    CHECK(scene.HasParents(Bone, "VB hold", {"VB reach"}));
    for (const ControlRigElement& element : scene.rig.elements) {
        CHECK(element.kind == Bone && element.isFromSkeleton);
    }

    CHECK(NearTransform(scene.Element(Bone, "spine").transform, Turned(0.0, 90.0, 0.0, 10.0)));
    // 가상 본은 대상 본의 자리에 있다.
    CHECK(NearTransform(scene.Place(Bone, "VB reach"), scene.Place(Bone, "hand")));
    CHECK(NearTransform(scene.Place(Bone, "VB hold"), scene.Place(Bone, "spine")));
    const Vec3d hand = scene.Place(Bone, "hand").translation;
    CHECK((hand - Vec3d(11.0, 5.0, 0.0)).GetAbs().MaxComponent() < 1.0e-5);
}

TEST(ControlRigImport_FollowsTheSkeletonAgain) {
    ImportScene scene;
    scene.Arm();
    REQUIRE(scene.Import() == ErrorCode::None);
    const uint32 grip = scene.AddElement(Pivot, "grip", At(0.0, 0.0, 2.0));
    scene.AddParent(grip, Bone, "hand");
    CHECK(scene.rig.elements[2].tags.TryPushBack(scene.Text("Tip")));
    ControlRigMetadata metadata(scene.allocator);
    metadata.name = scene.Text("length");
    metadata.type = RigValueType::Float;
    CHECK(metadata.value.numbers.TryPushBack(4.0));
    CHECK(scene.rig.elements[2].metadata.TryPushBack(Move(metadata)));

    // 본이 하나 늘고 차례와 자리가 바뀌었다.
    scene.ClearSkeleton();
    scene.SkeletonBone("root", NoParentBone, At(2.0, 0.0, 0.0));
    scene.SkeletonBone("hand", 0, At(7.0, 0.0, 0.0));
    scene.SkeletonBone("spine", 0, At(3.0, 0.0, 0.0));
    scene.SkeletonBone("thumb", 1, At(1.0, 0.0, 0.0));
    REQUIRE(scene.Import() == ErrorCode::None);
    CHECK(scene.NamesAre({"root", "hand", "spine", "thumb", "grip"}));
    CHECK(scene.HasParents(Bone, "hand", {"root"}));
    CHECK(scene.HasParents(Pivot, "grip", {"hand"}));
    const ControlRigElement& hand = scene.Element(Bone, "hand");
    REQUIRE(hand.tags.Size() == 1 && hand.metadata.Size() == 1);
    CHECK(hand.tags[0] == scene.Text("Tip"));
    CHECK(hand.metadata[0].value.numbers[0] == 4.0);
    CHECK(NearTransform(hand.transform, At(7.0, 0.0, 0.0)));
    // 부모가 남은 요소는 적힌 변환 그대로다. 움직인 본을 따라간다.
    CHECK(NearTransform(scene.Place(Pivot, "grip"), At(9.0, 0.0, 2.0)));

    // 다시 불러도 같다.
    Array<ControlRigElement> before(scene.allocator);
    for (const ControlRigElement& element : scene.rig.elements) {
        ControlRigElement copy(scene.allocator);
        copy.kind = element.kind;
        copy.name = element.name;
        copy.transform = element.transform;
        copy.isFromSkeleton = element.isFromSkeleton;
        CHECK(copy.parents.TryAppend(element.parents.View()));
        CHECK(copy.tags.TryAppend(element.tags.View()));
        CHECK(before.TryPushBack(Move(copy)));
    }

    REQUIRE(scene.Import() == ErrorCode::None);
    scene.rig.elements[1].metadata.Clear();
    CHECK(rocks::detail::ValueSame<Array<ControlRigElement>>::Same(before, scene.rig.elements));
}

// 빠진 본을 따르던 요소는 위의 남은 요소를 따르고 자리를 지킨다.
TEST(ControlRigImport_KeepsPlacesWhenABoneIsGone) {
    ImportScene scene;
    scene.Arm();
    REQUIRE(scene.Import() == ErrorCode::None);
    const uint32 twist = scene.AddElement(Bone, "twist", Turned(0.0, 0.0, 30.0, 2.0));
    scene.AddParent(twist, Bone, "spine");
    const uint32 grip = scene.AddElement(Pivot, "grip", Turned(20.0, 0.0, 0.0, 3.0));
    scene.AddParent(grip, Bone, "hand", Vec3d::Splat(0.5));
    scene.AddParent(grip, Bone, "spine", Vec3d(0.25, 0.5, 1.0));
    scene.AddParent(grip, Bone, "root", Vec3d(0.25, 0.0, 1.0));
    const uint32 reach = scene.AddControl("reach", RigControlType::Transform, 1.0, 2.0, 3.0, 0.0,
                                          0.0, 0.0, 1.0, 1.0, 1.0);
    scene.rig.elements[reach].transform = Turned(0.0, 0.0, 45.0, 4.0);
    scene.AddParent(reach, Bone, "spine");
    const uint32 dial = scene.AddControl("dial", RigControlType::Float, 2.0);
    scene.rig.controls[1].role = RigControlRole::Channel;
    scene.rig.elements[dial].transform = At(6.0, 0.0, 0.0);
    scene.AddParent(dial, Bone, "spine");
    const uint32 tip = scene.AddElement(Pivot, "tip", At(1.0, 0.0, 0.0));
    scene.AddParent(tip, Pivot, "grip");
    const Transform3d places[] = {scene.Place(Bone, "twist"), scene.Place(Pivot, "grip"),
                                  scene.Place(Control, "reach"), scene.Place(Pivot, "tip")};
    REQUIRE(scene.Build() == ErrorCode::None);

    // 남은 본의 자리는 앞과 같게 둔다.
    const Transform3d handLocal =
        scene.Place(Bone, "hand").RelativeToDiscardShear(scene.Place(Bone, "root"));
    scene.ClearSkeleton();
    scene.SkeletonBone("root", NoParentBone, At(1.0, 0.0, 0.0));
    scene.SkeletonBone("hand", 0, handLocal);
    REQUIRE(scene.Import() == ErrorCode::None);
    CHECK(scene.NamesAre({"root", "hand", "twist", "grip", "reach", "dial", "tip"}));
    CHECK(scene.HasParents(Bone, "twist", {"root"}));
    CHECK(scene.HasParents(Control, "reach", {"root"}));
    CHECK(scene.HasParents(Control, "dial", {"root"}));
    CHECK(scene.HasParents(Pivot, "tip", {"grip"}));
    // 이미 따르던 것과 합치면 가중치를 더한다.
    REQUIRE(scene.HasParents(Pivot, "grip", {"hand", "root"}));
    CHECK(scene.Element(Pivot, "grip").parents[0].weight == Vec3d::Splat(0.5));
    CHECK(scene.Element(Pivot, "grip").parents[1].weight == Vec3d(0.5, 0.5, 2.0));
    CHECK(NearTransform(scene.Place(Bone, "twist"), places[0], 1.0e-5));
    CHECK(NearTransform(scene.Place(Pivot, "grip"), places[1], 1.0e-5));
    CHECK(NearTransform(scene.Place(Control, "reach"), places[2], 1.0e-5));
    CHECK(NearTransform(scene.Place(Pivot, "tip"), places[3], 1.0e-5));
    // 채널은 자리가 아니라 값이라 변환이 그대로다.
    CHECK(NearTransform(scene.Element(Control, "dial").transform, At(6.0, 0.0, 0.0)));

    // 뿌리까지 빠지면 rig의 원점을 따른다.
    const Transform3d twistPlace = scene.Place(Bone, "twist");
    scene.ClearSkeleton();
    scene.SkeletonBone("pelvis", NoParentBone, At(0.0, 0.0, 0.0));
    REQUIRE(scene.Import() == ErrorCode::None);
    CHECK(scene.NamesAre({"pelvis", "twist", "grip", "reach", "dial", "tip"}));
    CHECK(scene.HasParents(Bone, "twist", {}) && scene.HasParents(Pivot, "grip", {}));
    CHECK(NearTransform(scene.Place(Bone, "twist"), twistPlace, 1.0e-5));
    CHECK(NearTransform(scene.Place(Pivot, "tip"), places[3], 1.0e-5));
}

// rig가 더한 본은 스켈레톤에 같은 이름이 생겼다가 없어져도 남는다.
TEST(ControlRigImport_KeepsBonesOfTheRig) {
    ImportScene scene;
    (void)scene.AddElement(Bone, "extra", At(3.0, 0.0, 0.0));
    const uint32 own = scene.AddElement(Bone, "spine", At(4.0, 0.0, 0.0));
    scene.AddParent(own, Bone, "extra");
    scene.Arm();
    REQUIRE(scene.Import() == ErrorCode::None);
    CHECK(scene.NamesAre({"root", "spine", "hand", "extra"}));
    CHECK(!scene.Element(Bone, "spine").isFromSkeleton);
    CHECK(!scene.Element(Bone, "extra").isFromSkeleton);
    CHECK(scene.HasParents(Bone, "spine", {"root"}));
    CHECK(NearTransform(scene.Element(Bone, "spine").transform, Turned(0.0, 90.0, 0.0, 10.0)));

    scene.ArmWithoutSpine();
    REQUIRE(scene.Import() == ErrorCode::None);
    CHECK(scene.NamesAre({"root", "hand", "spine", "extra"}));
    CHECK(scene.HasParents(Bone, "spine", {"root"}));
}

// 이름이 같아도 본이 아닌 요소는 상관없다.
TEST(ControlRigImport_LeavesOtherKindsAlone) {
    ImportScene scene;
    (void)scene.AddControl("hand", RigControlType::Float, 1.0);
    const uint32 grip = scene.AddElement(Pivot, "spine");
    scene.AddParent(grip, Control, "hand");
    scene.Arm();
    REQUIRE(scene.Import() == ErrorCode::None);
    CHECK(scene.NamesAre({"root", "spine", "hand", "hand", "spine"}));
    CHECK(scene.HasParents(Pivot, "spine", {"hand"}));
    CHECK(scene.Build() == ErrorCode::None);
    scene.ArmWithoutSpine();
    REQUIRE(scene.Import() == ErrorCode::None);
    CHECK(scene.HasParents(Pivot, "spine", {"hand"}));
    CHECK(scene.Build() == ErrorCode::None);
}

TEST(ControlRigImport_Failures) {
    ImportScene scene;
    scene.Arm();
    REQUIRE(scene.Import() == ErrorCode::None);

    // 스켈레톤이 잘못되었다.
    scene.skeleton.retargetModes.Clear();
    CHECK(scene.Import() == ErrorCode::InvalidArgument);
    CHECK(scene.NamesAre({"root", "spine", "hand"}));
    scene.ArmWithoutSpine();

    // 계층이 잘못된 rig에도 부모를 바꿀 일이 없으면 가져온다.
    const uint32 lost = scene.AddElement(Pivot, "lost");
    scene.AddParent(lost, Bone, "nowhere");
    CHECK(scene.Import() == ErrorCode::None);
    CHECK(scene.NamesAre({"root", "hand", "lost"}));
    scene.AddParent(scene.AddElement(Pivot, "grip"), Bone, "hand");
    scene.ClearSkeleton();
    scene.SkeletonBone("root", NoParentBone, At(1.0, 0.0, 0.0));
    CHECK(scene.Import() == ErrorCode::InvalidArgument);
    CHECK(scene.NamesAre({"root", "hand", "lost", "grip"}));

    // 요소가 너무 많다.
    ImportScene full;
    const Name curve = full.Text("curve");
    CHECK(full.rig.elements.TryReserve(RigHierarchy::MaxElements));
    for (uint32 index = 0; index < RigHierarchy::MaxElements - 2; ++index) {
        ControlRigElement element(full.allocator);
        element.kind = RigElementKind::Curve;
        element.name = curve;
        CHECK(full.rig.elements.TryPushBack(Move(element)));
    }

    full.Arm();
    CHECK(full.Import() == ErrorCode::CapacityExceeded);
    CHECK(full.rig.elements.Size() == RigHierarchy::MaxElements - 2);
    full.SkeletonCurve("a");
    full.SkeletonCurve("b");
    full.SkeletonCurve("c");

    CHECK(ImportRigCurves(full.skeleton, full.rig).Error() == ErrorCode::CapacityExceeded);
    CHECK(full.rig.elements.Size() == RigHierarchy::MaxElements - 2);
}

// 어느 할당이 실패해도 rig는 그대로다.
TEST(ControlRigImport_AllocationFailuresKeepTheRig) {
    for (uint64 attempt = 1;; ++attempt) {
        ImportScene scene;
        test::NFailAllocator failing(scene.allocator);
        ControlRig rig(failing);
        scene.Arm();
        scene.SkeletonVirtualBone("VB reach", "root", "hand");
        scene.SkeletonCurve("smile");
        REQUIRE(ImportRigBones(scene.skeleton, scene.names, rig));
        ControlRigElement grip(failing);
        grip.kind = Pivot;
        grip.name = scene.Text("grip");
        ControlRigParent parent;
        parent.name = scene.Text("spine");
        CHECK(grip.parents.TryPushBack(parent));
        CHECK(rig.elements.TryPushBack(Move(grip)));
        scene.ArmWithoutSpine();
        failing.FailOnAttempt(attempt);
        const Result<void> imported = ImportRigBones(scene.skeleton, scene.names, rig);
        const Result<void> curves =
            imported ? ImportRigCurves(scene.skeleton, rig) : Result<void>::Success();
        failing.DisableFailure();
        if (imported && curves) {
            CHECK(rig.elements.Size() == 4 && attempt > 10);
            break;
        }

        if (!imported) {
            CHECK(imported.Error() == ErrorCode::OutOfMemory);
            CHECK(rig.elements.Size() == 5 && rig.elements[1].name == scene.Text("spine"));
            CHECK(rig.elements[4].parents.Size() == 1 &&
                  rig.elements[4].parents[0].name == scene.Text("spine"));
        } else {
            CHECK(curves.Error() == ErrorCode::OutOfMemory && rig.elements.Size() == 3);
        }
    }
}

TEST(ControlRigImport_AddsMissingCurves) {
    ImportScene scene;
    (void)scene.AddElement(RigElementKind::Curve, "smile");
    (void)scene.AddElement(Bone, "blink");
    scene.SkeletonCurve("smile");
    scene.SkeletonCurve("blink");
    scene.SkeletonCurve("frown");
    REQUIRE(ImportRigCurves(scene.skeleton, scene.rig));
    CHECK(scene.NamesAre({"smile", "blink", "blink", "frown"}));
    CHECK(scene.rig.elements[2].kind == RigElementKind::Curve);
    CHECK(scene.Build() == ErrorCode::None);
    // 스켈레톤에서 없어진 커브는 남는다.
    scene.skeleton.curves.Clear();
    REQUIRE(ImportRigCurves(scene.skeleton, scene.rig));
    CHECK(scene.rig.elements.Size() == 4);
}

} // namespace control_rig_bone_import_tests
