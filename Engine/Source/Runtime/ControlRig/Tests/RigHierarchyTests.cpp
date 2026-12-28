#include "RigTestHierarchy.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
using namespace rocks::rig_test;
using rocks::test::NFailAllocator;

namespace rig_hierarchy_tests_file {

// root ─ upper ─ lower ─ hand, root ─ other
struct ArmScene : RigScene {
    uint32 root = Bone("root", NoElement, At(0.0, 0.0, 100.0));
    uint32 upper = Bone("upper", root, Turned(0.0, 90.0, 0.0, 10.0));
    uint32 lower = Bone("lower", upper, At(30.0, 0.0, 0.0));
    uint32 hand = Bone("hand", lower, At(25.0, 0.0, 0.0));
    uint32 other = Bone("other", root, At(-10.0, 0.0, 0.0));
};

// 부모를 따라 곱한 global이다. 계층의 기억에 기대지 않는다.
Transform3d WalkGlobal(const RigScene& scene, uint32 element) noexcept {
    Transform3d global = scene.Local(element);
    for (uint32 parent = scene.hierarchy.FirstParent(element); parent != NoElement;
         parent = scene.hierarchy.FirstParent(parent)) {
        global = Transform3d::MultiplyDiscardShear(global, scene.Local(parent));
    }

    return global;
}

} // namespace rig_hierarchy_tests_file

using namespace rig_hierarchy_tests_file;

TEST(RigHierarchy_FindsElementsByKindAndName) {
    ArmScene scene;
    const Name hand = scene.Text("hand");
    CHECK(scene.hierarchy.Find({RigElementKind::Bone, hand}) == scene.hand);
    CHECK(scene.hierarchy.Find({RigElementKind::Control, hand}) == NoElement);
    const uint32 control = scene.Control("hand", scene.hand, RigControlType::Transform);
    CHECK(scene.hierarchy.Find({RigElementKind::Control, hand}) == control);
    CHECK(scene.hierarchy.Find({RigElementKind::Bone, hand}) == scene.hand);
    CHECK(scene.hierarchy.Kind(control) == RigElementKind::Control);
    CHECK(scene.hierarchy.Key(control).name == hand);
    CHECK(scene.hierarchy.FirstParent(control) == scene.hand);
}

TEST(RigHierarchy_FollowingChildrenKeepTheirLocal) {
    ArmScene scene;
    const Transform3d hand = scene.Global(scene.hand);
    CHECK((hand.translation - Vec3d(10.0, 55.0, 100.0)).Length() < 1.0e-9);
    const Transform3d local = scene.Local(scene.hand);
    REQUIRE(scene.hierarchy.SetTransform(scene.upper, At(0.0, 0.0, 200.0), RigSpace::Global));
    CHECK(NearTransform(scene.Local(scene.hand), local));
    CHECK((scene.Global(scene.hand).translation - Vec3d(55.0, 0.0, 200.0)).Length() < 1.0e-9);
    CHECK(NearTransform(scene.Local(scene.upper), At(0.0, 0.0, 100.0)));
    CHECK(NearTransform(scene.Global(scene.other), At(-10.0, 0.0, 100.0)));
}

TEST(RigHierarchy_StayingChildrenKeepTheirGlobal) {
    ArmScene scene;
    const Transform3d lower = scene.Global(scene.lower);
    const Transform3d hand = scene.Global(scene.hand);
    const Transform3d handLocal = scene.Local(scene.hand);
    REQUIRE(scene.hierarchy.SetTransform(scene.upper, At(5.0, 6.0, 7.0), RigSpace::Local,
                                         RigPoseKind::Current, RigChildMotion::Stay));
    CHECK(NearTransform(scene.Global(scene.upper), At(5.0, 6.0, 107.0)));
    CHECK(NearTransform(scene.Global(scene.lower), lower));
    CHECK(NearTransform(scene.Global(scene.hand), hand));
    CHECK(NearTransform(scene.Local(scene.hand), handLocal));
    CHECK(NearTransform(WalkGlobal(scene, scene.hand), hand));
}

// global을 쓴 요소의 조상을 다시 옮기면 그 요소도 따라간다.
TEST(RigHierarchy_WrittenGlobalFollowsLaterMoves) {
    ArmScene scene;
    REQUIRE(scene.hierarchy.SetTransform(scene.hand, At(1.0, 2.0, 103.0), RigSpace::Global));
    REQUIRE(scene.hierarchy.SetTransform(scene.root, At(0.0, 0.0, 200.0), RigSpace::Local));
    CHECK(NearTransform(scene.Global(scene.hand), At(1.0, 2.0, 203.0)));
}

TEST(RigHierarchy_InitialAndCurrentAreSeparate) {
    ArmScene scene;
    REQUIRE(scene.hierarchy.SetTransform(scene.upper, At(1.0, 0.0, 0.0), RigSpace::Local));
    CHECK(
        NearTransform(scene.hierarchy.Transform(scene.upper, RigSpace::Local, RigPoseKind::Initial),
                      Turned(0.0, 90.0, 0.0, 10.0)));
    REQUIRE(scene.hierarchy.SetTransform(scene.root, At(0.0, 0.0, 7.0), RigSpace::Local,
                                         RigPoseKind::Initial));
    CHECK(NearTransform(scene.Global(scene.root), At(0.0, 0.0, 100.0)));
    scene.hierarchy.ResetToInitial();
    CHECK(NearTransform(scene.Global(scene.root), At(0.0, 0.0, 7.0)));
    CHECK(NearTransform(
        scene.Global(scene.hand),
        scene.hierarchy.Transform(scene.hand, RigSpace::Global, RigPoseKind::Initial)));
    REQUIRE(scene.hierarchy.SetTransform(scene.hand, At(3.0, 3.0, 3.0), RigSpace::Global));
    scene.hierarchy.StoreAsInitial();
    REQUIRE(scene.hierarchy.SetTransform(scene.hand, At(9.0, 9.0, 9.0), RigSpace::Global));
    scene.hierarchy.ResetToInitial();
    CHECK(NearTransform(scene.Global(scene.hand), At(3.0, 3.0, 3.0)));
}

// 본만 되돌리면 컨트롤은 값(local)을 지키고 본을 따라간다.
TEST(RigHierarchy_ResetsOneKind) {
    ArmScene scene;
    const uint32 control = scene.Control("grip", scene.hand, RigControlType::Transform);
    const Transform3d hand = scene.Global(scene.hand);
    REQUIRE(scene.hierarchy.SetTransform(scene.hand, At(0.0, 0.0, 0.0), RigSpace::Global));
    REQUIRE(scene.hierarchy.SetTransform(control, At(0.0, 4.0, 0.0), RigSpace::Local));
    scene.hierarchy.ResetToInitial(RigElementKind::Bone);
    CHECK(NearTransform(scene.Global(scene.hand), hand));
    CHECK(NearTransform(scene.Local(control), At(0.0, 4.0, 0.0)));
    CHECK(NearTransform(scene.Global(control),
                        Transform3d::MultiplyDiscardShear(At(0.0, 4.0, 0.0), hand)));
}

TEST(RigHierarchy_RejectsInvalidTransforms) {
    ArmScene scene;
    const Transform3d before = scene.Local(scene.hand);
    Transform3d bad = At(1.0, 2.0, 3.0);
    bad.translation.y = platform::PlatformMath::QuietNaN<double>();
    CHECK(!scene.hierarchy.SetTransform(scene.hand, bad, RigSpace::Local));
    bad = At(1.0, 2.0, 3.0);
    bad.scale.z = platform::PlatformMath::Infinity<double>();
    CHECK(!scene.hierarchy.SetTransform(scene.hand, bad, RigSpace::Global));
    bad = At(1.0, 2.0, 3.0);
    bad.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    CHECK(!scene.hierarchy.SetTransform(scene.hand, bad, RigSpace::Local));
    CHECK(NearTransform(scene.Local(scene.hand), before));
    auto curve = scene.builder.AddCurve(scene.Text("smile"));
    REQUIRE(curve);
    CHECK(!scene.hierarchy.SetTransform(curve.Value(), At(0.0, 0.0, 0.0), RigSpace::Local));

    // 길이가 1이 아닌 회전은 맞춰서 쓴다.
    Transform3d scaled = Turned(0.0, 90.0, 0.0);
    scaled.rotation = Quatd(0.0, 0.0, scaled.rotation.z * 3.0, scaled.rotation.w * 3.0);
    REQUIRE(scene.hierarchy.SetTransform(scene.hand, scaled, RigSpace::Local));
    CHECK(NearTransform(scene.Local(scene.hand), Turned(0.0, 90.0, 0.0)));
}

// 크기가 0인 축은 되구할 수 없다. 그 축의 local은 앞 값을 지킨다.
TEST(RigHierarchy_ZeroScaleParentKeepsTheLocalAxis) {
    ArmScene scene;
    REQUIRE(scene.hierarchy.SetTransform(scene.hand, At(1.0, 2.0, 3.0), RigSpace::Local));
    Transform3d flat = At(0.0, 0.0, 0.0);
    flat.scale = Vec3d(1.0, 0.0, 1.0);
    REQUIRE(scene.hierarchy.SetTransform(scene.lower, flat, RigSpace::Global));
    REQUIRE(scene.hierarchy.SetTransform(scene.hand, At(10.0, 20.0, 30.0), RigSpace::Global));
    const Transform3d local = scene.Local(scene.hand);
    CHECK((local.translation - Vec3d(10.0, 2.0, 30.0)).Length() < 1.0e-9);
    CHECK((local.scale - Vec3d::One()).Length() < 1.0e-9);
    CHECK(local.IsValid());
}

// 무작위로 쓰고, 읽지 않은 채 다음을 쓰기도 한다. 쓴 뒤의 규칙(자식이 지키는 것)을 단순하게 구한
// 답과 견준다.
TEST(RigHierarchy_RandomWritesMatchASimpleModel) {
    constexpr uint32 Count = 24;
    RandomStream random(5);
    for (int32 round = 0; round < 20; ++round) {
        RigScene scene;
        Transform3d locals[Count];
        uint32 parents[Count];
        for (uint32 element = 0; element < Count; ++element) {
            const Name name = scene.Numbered("e", element);
            parents[element] = element == 0 ? NoElement : random.NextUInt32Below(element);
            locals[element] = RandomTransform(random);
            (void)scene.Bone(name, parents[element], locals[element]);
        }

        const auto global = [&](uint32 element) noexcept {
            Transform3d result = locals[element];
            for (uint32 parent = parents[element]; parent != NoElement; parent = parents[parent]) {
                result = Transform3d::MultiplyDiscardShear(result, locals[parent]);
            }

            return result;
        };
        for (int32 step = 0; step < 60; ++step) {
            const uint32 element = random.NextUInt32Below(Count);
            const bool isGlobal = random.NextBool();
            const bool stays = random.NextBool();
            const Transform3d value = RandomTransform(random);
            Transform3d held[Count];
            for (uint32 child = 0; child < Count; ++child) {
                held[child] = global(child);
            }

            const uint32 parent = parents[element];
            locals[element] = isGlobal && parent != NoElement
                                  ? value.RelativeToDiscardShear(global(parent))
                                  : value;
            for (uint32 child = 0; stays && child < Count; ++child) {
                if (parents[child] == element) {
                    locals[child] = held[child].RelativeToDiscardShear(global(element));
                }
            }

            REQUIRE(scene.hierarchy.SetTransform(
                element, value, isGlobal ? RigSpace::Global : RigSpace::Local, RigPoseKind::Current,
                stays ? RigChildMotion::Stay : RigChildMotion::Follow));
            const uint32 seen = random.NextUInt32Below(Count);
            CHECK(NearTransform(scene.Global(seen), global(seen), 1.0e-4));
        }

        for (uint32 element = 0; element < Count; ++element) {
            CHECK(NearTransform(scene.Local(element), locals[element], 1.0e-3));
            CHECK(NearTransform(scene.Global(element), global(element), 1.0e-3));
        }
    }
}

// 컨트롤만 되돌리면 가중, 오프셋, 각도가 함께 돌아오고 본은 그대로다.
TEST(RigHierarchy_ResetsControls) {
    ArmScene scene;
    const uint32 wheel =
        scene.Control("wheel", scene.hand, RigControlType::Rotator, At(1.0, 0.0, 0.0));
    REQUIRE(scene.builder.AddParent(wheel, scene.other));
    REQUIRE(scene.hierarchy.SetControlValue(
        wheel, RigControlValue::FromRotator(Rotator<double>(0.0, 370.0, 0.0)),
        RigPoseKind::Initial));
    const auto change = [&]() noexcept {
        CHECK(scene.hierarchy.SwitchParent(wheel, scene.other));
        CHECK(scene.hierarchy.SetControlOffset(wheel, At(0.0, 7.0, 0.0)));
        CHECK(scene.hierarchy.SetControlValue(
            wheel, RigControlValue::FromRotator(Rotator<double>(0.0, 730.0, 0.0))));
        CHECK(scene.hierarchy.SetTransform(scene.hand, At(3.0, 0.0, 0.0), RigSpace::Local));
    };
    const auto isReset = [&]() noexcept {
        return scene.hierarchy.FirstParent(wheel) == scene.hand &&
               NearTransform(scene.hierarchy.ControlOffset(wheel), At(1.0, 0.0, 0.0)) &&
               scene.hierarchy.ControlValue(wheel).AsRotator().yaw == 370.0;
    };
    change();
    CHECK(scene.hierarchy.ResetToInitial(RigElementKind::Control));
    CHECK(isReset());
    CHECK(NearTransform(scene.Local(scene.hand), At(3.0, 0.0, 0.0)));
    change();
    scene.hierarchy.ResetToInitial();
    CHECK(isReset() && NearTransform(scene.Local(scene.hand), At(25.0, 0.0, 0.0)));

    // 지금 것을 Initial로 삼으면 셋 다 따라간다.
    change();
    scene.hierarchy.StoreAsInitial();
    CHECK(scene.hierarchy.FirstParent(wheel, RigPoseKind::Initial) == scene.other);
    CHECK(NearTransform(scene.hierarchy.ControlOffset(wheel, RigSpace::Local, RigPoseKind::Initial),
                        At(0.0, 7.0, 0.0)));
    CHECK(scene.hierarchy.ControlValue(wheel, RigPoseKind::Initial).AsRotator().yaw == 730.0);
}

// 한 종류만 되돌리면 다른 종류와 서로를 따르게 될 수 있다. 그때 가중은 지금 것이 남는다.
TEST(RigHierarchy_ResetNeverMakesACycle) {
    RigScene scene;
    const uint32 pivot = scene.Pivot("pivot", NoElement, At(1.0, 0.0, 0.0));
    const uint32 control = scene.Control("control", NoElement, RigControlType::Transform);
    REQUIRE(scene.builder.AddParent(pivot, control, RigParentWeight(1.0)) &&
            scene.builder.AddParent(control, pivot));
    REQUIRE(scene.hierarchy.SwitchParent(pivot, NoElement) &&
            scene.hierarchy.SwitchParent(control, pivot));
    CHECK(!scene.hierarchy.ResetToInitial(RigElementKind::Pivot));
    CHECK(scene.hierarchy.FirstParent(pivot) == NoElement);
    CHECK(scene.hierarchy.FirstParent(pivot, RigPoseKind::Initial) == control);
    CHECK(scene.hierarchy.FirstParent(control) == pivot);
    CHECK(NearTransform(scene.Global(pivot), At(1.0, 0.0, 0.0)));

    // 같은 종류끼리 뒤집힌 것은 함께 되돌아온다.
    RigScene pair;
    const uint32 hand = pair.Pivot("hand", NoElement, At(1.0, 0.0, 0.0));
    const uint32 sword = pair.Pivot("sword", hand, At(5.0, 0.0, 0.0));
    REQUIRE(pair.builder.AddParent(hand, sword));
    REQUIRE(pair.hierarchy.SwitchParent(sword, NoElement) &&
            pair.hierarchy.SwitchParent(hand, sword));
    CHECK(pair.hierarchy.ResetToInitial(RigElementKind::Pivot));
    CHECK(pair.hierarchy.FirstParent(sword) == hand &&
          pair.hierarchy.FirstParent(hand) == NoElement);
    CHECK(NearTransform(pair.Global(sword), At(6.0, 0.0, 0.0)));
}

// 크기가 0인 축과 음수인 축이 함께 있어도 0이 아닌 축은 정확히 되구한다.
TEST(RigHierarchy_ZeroAndNegativeScale) {
    RigScene scene;
    Transform3d flat = Turned(0.0, 90.0, 0.0, 100.0);
    flat.scale = Vec3d(-2.0, 0.0, 1.0);
    const uint32 root = scene.Bone("root", NoElement, flat);
    const uint32 child = scene.Bone("child", root, At(1.0, 2.0, 3.0));
    Transform3d target = Turned(0.0, 30.0, 0.0, 110.0);
    target.scale = Vec3d(-1.0, 1.0, 1.0);
    REQUIRE(scene.hierarchy.SetTransform(child, target, RigSpace::Global));
    const Transform3d local = scene.Local(child);
    // 부모의 앞은 +Y, 오른쪽은 −X다. 오른쪽은 납작해서 앞 값이 남는다.
    CHECK((local.translation - Vec3d(0.0, 2.0, 0.0)).Length() < 1.0e-9);
    CHECK((local.scale - Vec3d(0.5, 1.0, 1.0)).Length() < 1.0e-9);
    REQUIRE(scene.hierarchy.SetTransform(root, flat, RigSpace::Local, RigPoseKind::Initial) &&
            scene.hierarchy.SetTransform(child, local, RigSpace::Local, RigPoseKind::Initial));
    CHECK(NearRotation(
        scene.hierarchy.Transform(child, RigSpace::Global, RigPoseKind::Initial).rotation,
        target.rotation));

    // 제자리에 남는 자식과 부모를 바꾸는 자식도 앞 값을 지킨다.
    flat.scale = Vec3d(1.0, 0.0, 1.0);
    REQUIRE(scene.hierarchy.SetTransform(child, At(1.0, 2.0, 3.0), RigSpace::Local) &&
            scene.hierarchy.SetTransform(root, flat, RigSpace::Local, RigPoseKind::Current,
                                         RigChildMotion::Stay));
    CHECK(math::Abs(scene.Local(child).translation.y - 2.0) < 1.0e-9);
    const uint32 pivot = scene.Pivot("pivot", NoElement, At(4.0, 5.0, 6.0));
    REQUIRE(scene.hierarchy.SwitchParent(pivot, root));
    CHECK(math::Abs(scene.Local(pivot).translation.y - 5.0) < 1.0e-9);

    // 납작한 오프셋도 같다.
    const uint32 control = scene.Control("control", NoElement, RigControlType::Transform);
    REQUIRE(scene.hierarchy.SetTransform(control, At(1.0, 2.0, 3.0), RigSpace::Local) &&
            scene.hierarchy.SetControlOffset(control, flat));
    REQUIRE(scene.hierarchy.SetTransform(control, At(100.0, 8.0, 9.0), RigSpace::Global));
    CHECK((scene.Local(control).translation - Vec3d(8.0, 2.0, 9.0)).Length() < 1.0e-9);
}

// 번호를 기억한 쪽은 옮겨 온 계층에서도 다시 찾아야 한다.
TEST(RigHierarchy_MoveChangesTheVersion) {
    RigScene first;
    (void)first.Bone("a", NoElement, At(0.0, 0.0, 0.0));
    REQUIRE(first.hierarchy.AddTag(0, first.Text("tag")) &&
            first.hierarchy.RemoveTag(0, first.Text("tag")));
    RigHierarchy target(first.allocator);
    RigHierarchyBuilder builder(target);
    REQUIRE(builder.AddBone(first.Text("b"), NoElement, At(0.0, 0.0, 0.0)));
    const uint32 before = target.TopologyVersion();
    const uint32 moved = first.hierarchy.TopologyVersion();
    CHECK(before == moved);
    target = Move(first.hierarchy);
    CHECK(target.TopologyVersion() != before && target.TopologyVersion() != moved);
    CHECK(target.Find({RigElementKind::Bone, first.Text("a")}) == 0);
    CHECK(first.hierarchy.TopologyVersion() != moved && first.hierarchy.ElementCount() == 0);

    // 옮겨 간 객체를 다시 쓸 수 있다.
    (void)first.Bone("c", NoElement, At(0.0, 0.0, 0.0));
    CHECK(first.hierarchy.AddTag(0, first.Text("tag")) &&
          first.hierarchy.HasTag(0, first.Text("tag")));
    RigHierarchy made(Move(target));
    CHECK(made.ElementCount() == 1 && target.ElementCount() == 0);
}

// 아주 긴 사슬도 스택을 쓰지 않는다.
TEST(RigHierarchy_LongChain) {
    constexpr uint32 Length = 20000;
    RigScene scene;
    uint32 parent = NoElement;
    for (uint32 element = 0; element < Length; ++element) {
        const Name name = scene.Numbered("c", element);
        parent = scene.Bone(name, parent, At(1.0, 0.0, 0.0));
    }

    CHECK(math::Abs(scene.Global(parent).translation.x - Length) < 1.0e-6);
    REQUIRE(scene.hierarchy.SetTransform(0, At(0.0, 5.0, 0.0), RigSpace::Local));
    CHECK((scene.Global(parent).translation - Vec3d(Length - 1.0, 5.0, 0.0)).Length() < 1.0e-6);
    CHECK(scene.hierarchy.DependsOn(parent, 0) && !scene.hierarchy.DependsOn(0, parent));
}

TEST(RigHierarchy_Curves) {
    RigScene scene;
    auto added = scene.builder.AddCurve(scene.Text("smile"));
    REQUIRE(added);
    const uint32 curve = added.Value();
    CHECK(!scene.hierarchy.HasCurveValue(curve) && scene.hierarchy.CurveValue(curve) == 0.0);
    CHECK(scene.hierarchy.SetCurveValue(curve, 0.75));
    CHECK(scene.hierarchy.HasCurveValue(curve) && scene.hierarchy.CurveValue(curve) == 0.75);
    CHECK(!scene.hierarchy.SetCurveValue(curve, platform::PlatformMath::QuietNaN<double>()));
    CHECK(scene.hierarchy.CurveValue(curve) == 0.75);
    scene.hierarchy.ClearCurveValue(curve);
    CHECK(!scene.hierarchy.HasCurveValue(curve) && scene.hierarchy.CurveValue(curve) == 0.0);
    CHECK(scene.hierarchy.SetCurveValue(curve, 1.0));
    scene.hierarchy.ResetToInitial();
    CHECK(!scene.hierarchy.HasCurveValue(curve));
    CHECK(scene.builder.AddBone(scene.Text("bone"), curve, At(0.0, 0.0, 0.0)).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(RigHierarchy_Tags) {
    ArmScene scene;
    const Name left = scene.Text("left");
    const Name limb = scene.Text("limb");
    REQUIRE(scene.hierarchy.AddTag(scene.hand, left) && scene.hierarchy.AddTag(scene.hand, limb) &&
            scene.hierarchy.AddTag(scene.hand, left) && scene.hierarchy.AddTag(scene.upper, limb));
    CHECK(scene.hierarchy.HasTag(scene.hand, left) && scene.hierarchy.HasTag(scene.hand, limb));
    CHECK(!scene.hierarchy.HasTag(scene.upper, left) && scene.hierarchy.HasTag(scene.upper, limb));
    CHECK(scene.hierarchy.AddTag(scene.hand, Name()).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.hierarchy.RemoveTag(scene.hand, left));
    CHECK(!scene.hierarchy.RemoveTag(scene.hand, left));
    CHECK(!scene.hierarchy.HasTag(scene.hand, left) && scene.hierarchy.HasTag(scene.hand, limb));
    // 지운 자리를 다시 쓴다.
    REQUIRE(scene.hierarchy.AddTag(scene.root, left));
    CHECK(scene.hierarchy.HasTag(scene.root, left) && scene.hierarchy.HasTag(scene.hand, limb));
    // 앞의 요소를 빼도 태그는 요소를 따라간다.
    scene.builder.Remove(scene.root);
    CHECK(scene.hierarchy.HasTag(scene.hand - 1, limb) &&
          scene.hierarchy.HasTag(scene.upper - 1, limb));
}

TEST(RigHierarchy_CopyIsIndependent) {
    ArmScene scene;
    const uint32 control = scene.Control("grip", scene.hand, RigControlType::Rotator);
    REQUIRE(scene.hierarchy.SetControlValue(
        control, RigControlValue::FromRotator(Rotator<double>(0.0, 400.0, 0.0))));
    REQUIRE(scene.hierarchy.AddTag(scene.hand, scene.Text("limb")));
    REQUIRE(scene.hierarchy.SetTransform(scene.hand, At(1.0, 2.0, 3.0), RigSpace::Global));

    NFailAllocator limited(scene.allocator);
    RigHierarchy copy(limited);
    REQUIRE(copy.CopyFrom(scene.hierarchy));
    CHECK(copy.ElementCount() == scene.hierarchy.ElementCount());
    CHECK(copy.Find(scene.hierarchy.Key(control)) == control);
    CHECK(copy.HasTag(scene.hand, scene.Text("limb")));
    CHECK(copy.ControlValue(control).AsRotator().yaw == 400.0);
    CHECK(NearTransform(copy.Transform(scene.hand, RigSpace::Global), At(1.0, 2.0, 3.0)));

    REQUIRE(copy.SetTransform(scene.root, At(0.0, 0.0, 0.0), RigSpace::Local));
    CHECK(NearTransform(scene.Global(scene.root), At(0.0, 0.0, 100.0)));

    // 같은 크기를 다시 옮길 때와 그 뒤의 읽고 쓰기는 할당하지 않는다.
    const uint32 version = copy.TopologyVersion();
    limited.FailFromAttempt(1);
    REQUIRE(copy.CopyFrom(scene.hierarchy));
    CHECK(copy.TopologyVersion() != version);
    CHECK(NearTransform(copy.Transform(scene.hand, RigSpace::Global), At(1.0, 2.0, 3.0)));
    REQUIRE(copy.SetTransform(scene.root, At(0.0, 0.0, 0.0), RigSpace::Local));
    CHECK(NearTransform(copy.Transform(scene.hand, RigSpace::Global), At(1.0, 2.0, -97.0)));
    REQUIRE(copy.SwitchParent(control, scene.hand));
    CHECK(copy.DependsOn(control, scene.root));
    limited.DisableFailure();
}

TEST(RigHierarchy_FailedCopyKeepsTheOldContent) {
    ArmScene scene;
    (void)scene.Control("grip", scene.hand, RigControlType::Float);
    REQUIRE(scene.builder.AddCurve(scene.Text("smile")));
    REQUIRE(scene.hierarchy.AddTag(scene.hand, scene.Text("limb")));
    bool succeeded = false;
    for (uint64 attempt = 1; attempt < 32 && !succeeded; ++attempt) {
        NFailAllocator limited(scene.allocator);
        RigHierarchy copy(limited);
        RigHierarchyBuilder builder(copy);
        REQUIRE(builder.AddBone(scene.Text("old"), NoElement, At(1.0, 0.0, 0.0)));
        limited.FailOnAttempt(attempt);
        const auto copied = copy.CopyFrom(scene.hierarchy);
        limited.DisableFailure();
        succeeded = copied.IsOk();
        if (!succeeded) {
            CHECK(copied.Error() == ErrorCode::OutOfMemory && copy.ElementCount() == 1);
            CHECK(copy.Find({RigElementKind::Bone, scene.Text("old")}) == 0);
            CHECK(NearTransform(copy.Transform(0, RigSpace::Global), At(1.0, 0.0, 0.0)));
        }
    }

    CHECK(succeeded);
}
