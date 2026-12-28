#include "RigTestHierarchy.h"

using namespace rocks;
using namespace rocks::rig_test;

namespace rig_parent_weight_tests_file {

struct BlendScene : RigScene {
    uint32 a = Bone("a", NoElement, At(10.0, 0.0, 0.0));
    uint32 b = Bone("b", NoElement, Turned(0.0, 90.0, 0.0, 0.0));
    uint32 c = Bone("c", NoElement, At(0.0, 0.0, 30.0));
    uint32 pivot = Pivot("pivot", a, At(2.0, 0.0, 0.0));

    BlendScene() noexcept {
        CHECK(builder.AddParent(pivot, b));
        CHECK(builder.AddParent(pivot, c));
    }

    void Weigh(const RigParentWeight& first, const RigParentWeight& second,
               const RigParentWeight& third) noexcept {
        CHECK(hierarchy.SetParentWeight(pivot, a, first, RigParentChange::KeepLocal));
        CHECK(hierarchy.SetParentWeight(pivot, b, second, RigParentChange::KeepLocal));
        CHECK(hierarchy.SetParentWeight(pivot, c, third, RigParentChange::KeepLocal));
    }
};

} // namespace rig_parent_weight_tests_file

using namespace rig_parent_weight_tests_file;

TEST(RigParentWeight_NoParentUsesTheLocal) {
    BlendScene scene;
    scene.Weigh(RigParentWeight(0.0), RigParentWeight(-1.0), RigParentWeight(1.0e-12));
    CHECK(NearTransform(scene.Global(scene.pivot), At(2.0, 0.0, 0.0)));
    CHECK(scene.hierarchy.FirstParent(scene.pivot) == NoElement);
}

// a를 따르면 (12, 0, 0), b를 따르면 (0, 2, 0)에 yaw 90°다.
TEST(RigParentWeight_TwoParents) {
    BlendScene scene;
    scene.Weigh(RigParentWeight(3.0), RigParentWeight(1.0), RigParentWeight(0.0));
    const Transform3d global = scene.Global(scene.pivot);
    CHECK((global.translation - Vec3d(9.0, 0.5, 0.0)).Length() < 1.0e-9);
    CHECK(NearRotation(global.rotation, Rotator<double>(0.0, 22.5, 0.0).ToQuaternion()));
    CHECK((global.scale - Vec3d::One()).Length() < 1.0e-9);
}

TEST(RigParentWeight_ThreeParents) {
    BlendScene scene;
    REQUIRE(scene.hierarchy.SetTransform(scene.c, Turned(0.0, -90.0, 0.0), RigSpace::Local));
    scene.Weigh(RigParentWeight(1.0), RigParentWeight(1.0), RigParentWeight(1.0));
    const Transform3d global = scene.Global(scene.pivot);
    // (12, 0, 0), (0, 2, 0), (0, −2, 0)의 평균이고 ±90°는 서로 지운다.
    CHECK((global.translation - Vec3d(4.0, 0.0, 0.0)).Length() < 1.0e-9);
    CHECK(NearRotation(global.rotation, Quatd::Identity()));
}

// 부호가 반대인 같은 회전을 섞어도 서로 지우지 않는다.
TEST(RigParentWeight_OppositeSignsAreTheSameRotation) {
    BlendScene scene;
    const Quatd turn = Rotator<double>(0.0, 60.0, 0.0).ToQuaternion();
    const Transform3d positive(turn, Vec3d::Zero(), Vec3d::One());
    const Transform3d negative(Quatd(-turn.x, -turn.y, -turn.z, -turn.w), Vec3d::Zero(),
                               Vec3d::One());
    REQUIRE(scene.hierarchy.SetTransform(scene.a, positive, RigSpace::Local) &&
            scene.hierarchy.SetTransform(scene.b, negative, RigSpace::Local) &&
            scene.hierarchy.SetTransform(scene.c, positive, RigSpace::Local));
    scene.Weigh(RigParentWeight(1.0), RigParentWeight(1.0), RigParentWeight(1.0));
    CHECK(NearRotation(scene.Global(scene.pivot).rotation, turn));
    scene.Weigh(RigParentWeight(1.0), RigParentWeight(1.0), RigParentWeight(0.0));
    CHECK(NearRotation(scene.Global(scene.pivot).rotation, turn));
}

// 이동은 a를, 회전은 b를, 크기는 아무도 따르지 않는다.
TEST(RigParentWeight_ComponentsAreSeparate) {
    BlendScene scene;
    Transform3d big = At(10.0, 0.0, 0.0);
    big.scale = Vec3d::Splat(4.0);
    REQUIRE(scene.hierarchy.SetTransform(scene.a, big, RigSpace::Local));
    scene.Weigh(RigParentWeight(1.0, 0.0, 0.0), RigParentWeight(0.0, 1.0, 0.0),
                RigParentWeight(0.0));
    const Transform3d global = scene.Global(scene.pivot);
    CHECK((global.translation - Vec3d(18.0, 0.0, 0.0)).Length() < 1.0e-9);
    CHECK(NearRotation(global.rotation, Rotator<double>(0.0, 90.0, 0.0).ToQuaternion()));
    CHECK((global.scale - Vec3d::One()).Length() < 1.0e-9);
    CHECK(scene.hierarchy.FirstParent(scene.pivot) == scene.a);
}

// 어떤 가중에서도 쓴 global이 그대로 읽히고, 그때의 local로 다시 구해도 같다.
TEST(RigParentWeight_WrittenGlobalRoundTrips) {
    RandomStream random(21);
    const auto weight = [&random]() noexcept {
        const double value = random.NextDouble01();
        return value < 0.3 ? 0.0 : value;
    };
    for (int32 round = 0; round < 300; ++round) {
        BlendScene scene;
        REQUIRE(scene.hierarchy.SetTransform(scene.a, RandomTransform(random), RigSpace::Local) &&
                scene.hierarchy.SetTransform(scene.b, RandomTransform(random), RigSpace::Local) &&
                scene.hierarchy.SetTransform(scene.c, RandomTransform(random), RigSpace::Local));
        scene.Weigh(RigParentWeight(weight(), weight(), weight()),
                    RigParentWeight(weight(), weight(), weight()),
                    RigParentWeight(weight(), weight(), weight()));
        const Transform3d target = RandomTransform(random);
        REQUIRE(scene.hierarchy.SetTransform(scene.pivot, target, RigSpace::Global));
        CHECK(NearTransform(scene.Global(scene.pivot), target));
        const Transform3d local = scene.Local(scene.pivot);
        REQUIRE(scene.hierarchy.SetTransform(scene.pivot, At(0.0, 0.0, 0.0), RigSpace::Local) &&
                scene.hierarchy.SetTransform(scene.pivot, local, RigSpace::Local));
        CHECK(NearTransform(scene.Global(scene.pivot), target, 1.0e-4));
    }
}

// 마주 보는 두 부모를 반씩 섞으면 자리를 되구할 수 없다. 앞 이동을 지키고 유한하다.
TEST(RigParentWeight_CollapsedBlendKeepsTheLocal) {
    BlendScene scene;
    REQUIRE(scene.hierarchy.SetTransform(scene.a, At(0.0, 0.0, 0.0), RigSpace::Local) &&
            scene.hierarchy.SetTransform(scene.b, Turned(0.0, 180.0, 0.0), RigSpace::Local));
    scene.Weigh(RigParentWeight(1.0), RigParentWeight(1.0), RigParentWeight(0.0));
    REQUIRE(scene.hierarchy.SetTransform(scene.pivot, At(7.0, 8.0, 9.0), RigSpace::Global));
    const Transform3d local = scene.Local(scene.pivot);
    CHECK(local.IsValid() && (local.translation - Vec3d(2.0, 0.0, 0.0)).Length() < 1.0e-9);
}

// 한 축의 크기가 0인 두 부모를 섞어도 유한하다.
TEST(RigParentWeight_FlatParentsStayFinite) {
    BlendScene scene;
    Transform3d flat = At(3.0, 0.0, 0.0);
    flat.scale = Vec3d(1.0, 0.0, 1.0);
    REQUIRE(scene.hierarchy.SetTransform(scene.a, flat, RigSpace::Local) &&
            scene.hierarchy.SetTransform(scene.b, flat, RigSpace::Local));
    scene.Weigh(RigParentWeight(1.0), RigParentWeight(1.0), RigParentWeight(0.0));
    REQUIRE(scene.hierarchy.SetTransform(scene.pivot, At(7.0, 8.0, 9.0), RigSpace::Global));
    const Transform3d local = scene.Local(scene.pivot);
    CHECK(local.IsValid());
    CHECK((local.translation - Vec3d(2.0, 0.0, 0.0)).Length() < 1.0e-9);
    CHECK((local.scale - Vec3d::One()).Length() < 1.0e-9);
    CHECK(NearTransform(scene.Global(scene.pivot), At(7.0, 8.0, 9.0)));
}

TEST(RigParentWeight_SwitchKeepsWhatWasAsked) {
    BlendScene scene;
    const uint32 child = scene.Bone("child", scene.pivot, At(0.0, 3.0, 0.0));
    const Transform3d global = scene.Global(scene.pivot);
    const Transform3d childGlobal = scene.Global(child);
    REQUIRE(scene.hierarchy.SwitchParent(scene.pivot, scene.b));
    CHECK(NearTransform(scene.Global(scene.pivot), global) &&
          NearTransform(scene.Global(child), childGlobal));
    CHECK(scene.hierarchy.FirstParent(scene.pivot) == scene.b);
    REQUIRE(scene.hierarchy.SetTransform(scene.b, At(1.0, 0.0, 0.0), RigSpace::Local));
    CHECK(!NearTransform(scene.Global(scene.pivot), global));

    const Transform3d local = scene.Local(scene.pivot);
    REQUIRE(scene.hierarchy.SwitchParent(scene.pivot, scene.c, RigParentChange::KeepLocal));
    CHECK(NearTransform(scene.Local(scene.pivot), local));
    CHECK(NearTransform(scene.Global(child), Transform3d::MultiplyDiscardShear(
                                                 At(0.0, 3.0, 0.0), scene.Global(scene.pivot))));
    REQUIRE(scene.hierarchy.SwitchParent(scene.pivot, NoElement, RigParentChange::KeepLocal));
    CHECK(NearTransform(scene.Global(scene.pivot), local));
}

// 목록에 없던 부모는 더한다. 번호와 구조의 번호는 그대로다.
TEST(RigParentWeight_SwitchAddsAParent) {
    BlendScene scene;
    const uint32 other = scene.Bone("other", NoElement, At(0.0, 0.0, 5.0));
    const uint32 version = scene.hierarchy.TopologyVersion();
    REQUIRE(scene.hierarchy.SwitchParent(scene.pivot, other, RigParentChange::KeepLocal));
    CHECK(scene.hierarchy.ParentCount(scene.pivot) == 4 &&
          scene.hierarchy.TopologyVersion() == version);
    CHECK(NearTransform(scene.Global(scene.pivot), At(2.0, 0.0, 5.0)));
    scene.hierarchy.ResetToInitial();
    CHECK(NearTransform(scene.Global(scene.pivot), At(12.0, 0.0, 0.0)));
    Array<uint32> children(scene.allocator);
    REQUIRE(scene.hierarchy.GatherChildren(other, children));
    CHECK(children.IsEmpty());
    REQUIRE(scene.hierarchy.GatherChildren(scene.a, children));
    CHECK(children.Size() == 1 && children[0] == scene.pivot);
}

TEST(RigParentWeight_RejectsWrongElements) {
    BlendScene scene;
    CHECK(scene.hierarchy.SwitchParent(scene.b, scene.a).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.hierarchy.SwitchParent(scene.pivot, scene.pivot).Error() ==
          ErrorCode::CycleDetected);
    auto curve = scene.builder.AddCurve(scene.Text("smile"));
    REQUIRE(curve);
    CHECK(scene.hierarchy.SwitchParent(scene.pivot, curve.Value()).Error() ==
          ErrorCode::InvalidArgument);
    const uint32 other = scene.Bone("other", NoElement, At(0.0, 0.0, 0.0));
    CHECK(scene.hierarchy.SetParentWeight(scene.pivot, other, RigParentWeight(1.0)).Error() ==
          ErrorCode::InvalidArgument);
    RigControlSettings channel;
    channel.type = RigControlType::Float;
    channel.role = RigControlRole::Channel;
    auto added = scene.builder.AddControl(scene.Text("open"), scene.a, channel);
    REQUIRE(added);
    CHECK(scene.hierarchy.SwitchParent(added.Value(), scene.b).Error() ==
          ErrorCode::InvalidArgument);
}
